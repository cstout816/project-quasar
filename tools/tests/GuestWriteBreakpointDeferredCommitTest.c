/*
 * Small regression target for GuestWriteBreakpoint.c.
 *
 * It reserves a page without committing it, prints its address, waits long
 * enough for the external watcher to attach, then commits the page and writes
 * one aligned DWORD. The watcher should arm successfully before the page is
 * readable and report the later write.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

int wmain(int argc, wchar_t **argv)
{
    DWORD delay_ms = 5000;
    void *page;
    volatile uint32_t *watched;

    if (argc > 1) {
        unsigned long parsed = wcstoul(argv[1], NULL, 10);
        if (parsed >= 1000 && parsed <= 30000)
            delay_ms = (DWORD)parsed;
    }

    page = VirtualAlloc(NULL, 4096, MEM_RESERVE, PAGE_NOACCESS);
    if (!page) {
        fwprintf(stderr, L"RESERVE-FAILED error=%lu\n", GetLastError());
        return 2;
    }
    watched = (volatile uint32_t *)page;
    wprintf(L"READY pid=%lu address=%p delay_ms=%lu\n",
            GetCurrentProcessId(), page, delay_ms);
    fflush(stdout);

    Sleep(delay_ms);
    if (!VirtualAlloc(page, 4096, MEM_COMMIT, PAGE_READWRITE)) {
        fwprintf(stderr, L"COMMIT-FAILED error=%lu\n", GetLastError());
        VirtualFree(page, 0, MEM_RELEASE);
        return 3;
    }
    *watched = 0xA55AA55Au;
    wprintf(L"WRITE-DONE value=%08lX\n", (unsigned long)*watched);
    fflush(stdout);
    Sleep(1000);
    VirtualFree(page, 0, MEM_RELEASE);
    return 0;
}
