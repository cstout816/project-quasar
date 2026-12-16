#include "nv2a/nv2a_core.c"

static NV2AState gpu;
static HANDLE published, early_wake;
static Nv2aNotifyTiming timing;

/* This fixture only exercises software notifications and register writes. */
int pgraph_d3d11_method(int subchannel, uint32_t method, uint32_t param)
{
    (void)subchannel;
    (void)method;
    (void)param;
    abort();
}

static void irq(int asserted)
{
    if (asserted)
        SetEvent(published);
}

static void wake(void)
{
    SetEvent(early_wake);
}

static DWORD WINAPI submit(void *unused)
{
    (void)unused;
    nv2a_pgraph_notify(0, 0x100, 1, &timing);
    return 0;
}

static int exercise(int fifo_open)
{
    memset(&timing, 0, sizeof timing);
    pgraph_write(&gpu, NV_PGRAPH_FIFO, fifo_open ? NV_PGRAPH_FIFO_ACCESS : 0, 4);
    HANDLE thread = CreateThread(NULL, 0, submit, NULL, 0, NULL);
    if (!thread || WaitForSingleObject(published, 2000) != WAIT_OBJECT_0)
        return 0;
    if (WaitForSingleObject(early_wake, fifo_open ? 2000 : 0)
        != (fifo_open ? WAIT_OBJECT_0 : WAIT_TIMEOUT))
        return 0;
    pgraph_write(&gpu, NV_PGRAPH_INTR, ~NV_PGRAPH_INTR_ERROR, 4);
    if (WaitForSingleObject(thread, 15) != WAIT_TIMEOUT)
        return 0;
    int64_t queued = fifo_open ? nv2a_notify_dpc_queue_stamp() : 0;
    Nv2aNotifyDpcScope dpc = nv2a_notify_dpc_enter(queued);
    int64_t previous = fifo_open ? nv2a_notify_handler_enter() : 0;
    uintptr_t old_pc = nv2a_notify_ack_pc(fifo_open ? 0x1234 : 0);
    pgraph_write(&gpu, NV_PGRAPH_INTR, NV_PGRAPH_INTR_ERROR, 4);
    nv2a_notify_ack_pc(old_pc);
    nv2a_notify_dpc_leave(dpc);
    if (fifo_open)
        nv2a_notify_handler_leave(previous);
    if (!fifo_open) {
        if (WaitForSingleObject(thread, 15) != WAIT_TIMEOUT)
            return 0;
        pgraph_write(&gpu, NV_PGRAPH_FIFO, NV_PGRAPH_FIFO_ACCESS, 4);
    }
    if (WaitForSingleObject(thread, 2000) != WAIT_OBJECT_0)
        return 0;
    CloseHandle(thread);
    printf("FIFO initially open=%d, matched=%llu, wait ticks=%llu\n",
           fifo_open, (unsigned long long)timing.matched_ack,
           (unsigned long long)timing.wait);
    return timing.matched_ack == 1 && timing.until_ack > 0
        && timing.ack_tid == GetCurrentThreadId()
        && timing.ack_pc == (fifo_open ? 0x1234u : 0u)
        && timing.matched_dpc == (uint64_t)fifo_open
        && (!fifo_open || timing.until_dpc_queue + timing.dpc_queue_wait
                          + timing.dpc_until_ack == timing.until_ack)
        && timing.matched_handler == (uint64_t)fifo_open
        && (!fifo_open || timing.until_handler + timing.handler_until_ack == timing.until_ack)
        && (fifo_open || timing.ack_until_ready > 0)
        && timing.until_ack + timing.ack_until_ready + timing.ready_until_relock == timing.wait;
}

int main(void)
{
    g_nv2a = &gpu;
    qemu_mutex_init(&gpu.pgraph.lock);
    qemu_cond_init(&gpu.pgraph.interrupt_cond);
    published = CreateEventW(NULL, FALSE, FALSE, NULL);
    early_wake = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (!published || !early_wake)
        return 1;
    gpu.pmc.enabled_interrupts = NV_PMC_INTR_EN_0_HARDWARE;
    pgraph_write(&gpu, NV_PGRAPH_INTR_EN, NV_PGRAPH_INTR_ERROR, 4);
    nv2a_set_irq_line_callback(irq);
    nv2a_set_notify_wakeup(wake);
    if (!exercise(1))
        return 1;
    nv2a_set_notify_wakeup(NULL);
    if (!exercise(0))
        return 1;
    nv2a_set_irq_line_callback(NULL);
    CloseHandle(early_wake);
    CloseHandle(published);
    return 0;
}
