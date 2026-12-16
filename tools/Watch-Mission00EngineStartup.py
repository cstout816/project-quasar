"""Drive and observe Mission 00 on a guarded, hash-verified build."""

import argparse
import ctypes as ct
import hashlib
import json
import math
import re
import runpy
import statistics
import struct
import time
from ctypes import wintypes as wt
from pathlib import Path

route = runpy.run_path(str(Path(__file__).with_name("Watch-Mission00PilotRoute.py")))["route"]

C95_EXE_SHA256 = "4fe73cb6ad9f61eeafd84c4d3c2098fe8e2a575c3766f44ed3ffc69d29057708"
C95_MAP_SHA256 = "aee77d64fb8c1d856d9dfdac573a879ff24723cc2cd0ae705f37f994e6c438d5"
OBSERVED_SYMBOLS = {
    "g_xbox_mem_offset": "xbox_kernel:xbox_memory_layout.obj",
    "s_fb_width": "xbox_video:fb_present.obj",
    "s_fb_height": "xbox_video:fb_present.obj",
    "s_present_idx": "xbox_video:fb_present.obj",
    "s_present": "xbox_video:fb_present.obj",
    "s_present_generation": "xbox_video:fb_present.obj",
}
ACK_SAMPLE_SYMBOLS = {
    "g_nv2a_ack_thread": "xbox_kernel:xbox_memory_layout.obj",
    "g_nv2a_memory": "xbox_kernel:xbox_memory_layout.obj",
    "s_tot_words": "xbox_kernel:nv2a_pb_scan.obj",
}


def observer_offsets(image, image_hash, map_hash, sample_ack_thread=False):
    symbols = OBSERVED_SYMBOLS | ACK_SAMPLE_SYMBOLS if sample_ack_thread else OBSERVED_SYMBOLS
    with image.open("rb") as executable:
        if hashlib.file_digest(executable, "sha256").hexdigest() != image_hash.lower():
            raise RuntimeError("Observer executable does not match the verified SHA-256")
    map_bytes = image.with_suffix(".map").read_bytes()
    if hashlib.sha256(map_bytes).hexdigest() != map_hash.lower():
        raise RuntimeError("Observer MAP does not match the verified SHA-256")
    content = map_bytes.decode("ascii", errors="replace")
    preferred = re.search(r"^\s*Preferred load address is ([0-9a-fA-F]+)\s*$", content, re.M)
    if not preferred:
        raise RuntimeError("MAP has no preferred image base")
    image_base = int(preferred[1], 16)
    offsets = {}
    for row in content.splitlines():
        parts = row.split()
        if len(parts) != 4 or symbols.get(parts[1]) != parts[3]:
            continue
        if not re.fullmatch(r"[0-9a-fA-F]{4}:[0-9a-fA-F]{8}", parts[0]):
            continue
        name = parts[1]
        offset = int(parts[2], 16) - image_base
        if name in offsets or offset <= 0:
            raise RuntimeError(f"Invalid or ambiguous observer symbol {name}")
        offsets[name] = offset
    missing = symbols.keys() - offsets.keys()
    if missing:
        raise RuntimeError(f"Missing observer MAP symbols: {', '.join(sorted(missing))}")
    return offsets


def decode_lamps(hatch, ignition_and_start):
    return [hatch >> 4, ignition_and_start & 0xF, ignition_and_start >> 4]


def cold_cockpit_visible(frame):
    if len(frame) != 921654 or frame[:2] != b"BM":
        return False
    offset, width, height = struct.unpack_from("<I4xii", frame, 10)
    if width != 640 or abs(height) != 480 or len(frame) - offset != 1920 * 480:
        return False

    def pixel(x, y):
        row = 479 - y if height > 0 else y
        i = offset + 1920 * row + 3 * x
        return frame[i + 2], frame[i + 1], frame[i]

    # Four amber indicators framed by unlit instrument-panel pixels. Match
    # the stationary instruments, leaving the moving exterior out of the gate.
    for x in (150, 166, 183, 198):
        red, green, blue = pixel(x, 380)
        if red < 190 or green < 165 or blue >= green - 25 or max(pixel(x, 375)) > 30:
            return False
    return max(pixel(214, 380)) <= 30 and max(pixel(443, 370)) <= 30


def decode_driving_input(snapshot):
    aim, = struct.unpack_from("<H", snapshot, 10)
    turn, = struct.unpack_from("<h", snapshot, 14)
    brake, throttle = struct.unpack_from("<HH", snapshot, 22)
    return dict(aim=aim, turn=turn, brake=brake, throttle=throttle)


def duplicate_query_thread(kernel, process, pid, remote_handle):
    kernel.GetCurrentProcess.restype = wt.HANDLE
    kernel.DuplicateHandle.argtypes = (
        wt.HANDLE, wt.HANDLE, wt.HANDLE, ct.POINTER(wt.HANDLE), wt.DWORD, wt.BOOL, wt.DWORD,
    )
    kernel.GetProcessIdOfThread.argtypes = (wt.HANDLE,)
    kernel.GetProcessIdOfThread.restype = wt.DWORD
    thread = wt.HANDLE()
    # THREAD_QUERY_LIMITED_INFORMATION. The observer has no suspend or terminate access.
    if not kernel.DuplicateHandle(process, remote_handle, kernel.GetCurrentProcess(),
                                  ct.byref(thread), 0x0800, False, 0):
        raise ct.WinError(ct.get_last_error())
    if kernel.GetProcessIdOfThread(thread) != pid:
        kernel.CloseHandle(thread)
        raise RuntimeError("The NV2A thread handle belongs to another process or is invalid")
    return thread


def ack_thread_cpu(kernel, thread):
    creation, exit_time, system, user = (wt.FILETIME() for _ in range(4))
    if not kernel.GetThreadTimes(thread, ct.byref(creation), ct.byref(exit_time),
                                 ct.byref(system), ct.byref(user)):
        raise ct.WinError(ct.get_last_error())
    return [(result.dwHighDateTime << 32) | result.dwLowDateTime for result in (system, user)]


def startup(pid, output, image, base, drive=False, departure=False, contact=False, forward_segments=3,
            image_hash=C95_EXE_SHA256, map_hash=C95_MAP_SHA256, approach_gear=1,
            profile_nv2a=False, followup_sample_seconds=0, measure_motion=False,
            trace_method_frame=False, sample_ack_thread=False, nav_ms=350):
    output = output.resolve()
    offsets = observer_offsets(image, image_hash, map_hash, sample_ack_thread)
    profile_marker = output / "begin-nv2a-stage-profile.flag"
    method_marker = output / "capture-nv2a-method-frame.flag"
    if profile_nv2a or trace_method_frame:
        recorded = (output / "environment.txt").read_text(encoding="utf-8-sig").splitlines()
        if profile_nv2a and f"RECOMP_PB_STAGE_PROFILE={profile_marker}" not in recorded:
            raise RuntimeError("The guarded runtime profile does not arm this marker")
        if trace_method_frame and (
            f"RECOMP_FRAME_TRACE={method_marker}" not in recorded
            or "RECOMP_FRAME_TRACE_METHODS=1" not in recorded
        ):
            raise RuntimeError("The guarded runtime profile does not enable a method frame")
    kernel = ct.WinDLL("kernel32", use_last_error=True)
    user = ct.WinDLL("user32", use_last_error=True)
    kernel.OpenProcess.argtypes = (wt.DWORD, wt.BOOL, wt.DWORD)
    kernel.OpenProcess.restype = wt.HANDLE
    kernel.ReadProcessMemory.argtypes = (
        wt.HANDLE, ct.c_void_p, ct.c_void_p, ct.c_size_t, ct.POINTER(ct.c_size_t)
    )
    kernel.CloseHandle.argtypes = (wt.HANDLE,)
    kernel.GetTickCount64.restype = ct.c_ulonglong
    user.FindWindowW.argtypes = (wt.LPCWSTR, wt.LPCWSTR)
    user.FindWindowW.restype = wt.HWND
    user.GetWindowThreadProcessId.argtypes = (wt.HWND, ct.POINTER(wt.DWORD))
    user.PostMessageW.argtypes = (wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM)
    started = time.monotonic()
    route(pid, output, image, 190, 1700, nav_ms)
    handle = kernel.OpenProcess(0x1050 if sample_ack_thread else 0x1010, False, pid)
    if not handle:
        raise ct.WinError(ct.get_last_error())

    def read_bytes(address, size):
        buf = ct.create_string_buffer(size)
        copied = ct.c_size_t()
        if not kernel.ReadProcessMemory(handle, address, buf, len(buf), ct.byref(copied)) or copied.value != len(buf):
            raise ct.WinError(ct.get_last_error())
        return buf.raw

    def read(address, layout):
        return struct.unpack(layout, read_bytes(address, struct.calcsize(layout)))

    def log(event, **fields):
        row = json.dumps({"event": event, **fields})
        with (output / "engine-observations.jsonl").open("a", encoding="utf-8") as file:
            file.write(row + "\n")
        print(row, flush=True)

    def preserve(name):
        width, = read(base + offsets["s_fb_width"], "<I")
        height, = read(base + offsets["s_fb_height"], "<I")
        if (width, height) != (640, 480):
            raise RuntimeError("Expected 640×480 framebuffer")
        for _ in range(6):
            generation = read(frame_counter, "<I")
            slot, = read(base + offsets["s_present_idx"], "<i")
            if slot not in (0, 1):
                raise RuntimeError("No complete framebuffer was published")
            pointer, = read(base + offsets["s_present"] + slot * 8, "<Q")
            rgba = read_bytes(pointer, width * height * 4)
            if (generation != read(frame_counter, "<I")
                    or (slot,) != read(base + offsets["s_present_idx"], "<i")):
                continue
            rgb = bytearray(width * height * 3)
            for component in range(3):
                rgb[component::3] = rgba[component::4]
            header = struct.pack("<2sIHHIIiiHHIIIIII", b"BM", 54 + len(rgb), 0, 0, 54,
                                 40, width, -height, 1, 24, 0, len(rgb), 0, 0, 0, 0)
            with (output / f"{name}.bmp").open("xb") as file:
                file.write(header)
                file.write(rgb)
            log("retained-frame", name=name, generation=generation[0])
            return
        raise RuntimeError("Framebuffer changed during every bounded capture attempt")

    def press(action):
        with (output / "pad-live.txt").open("a", encoding="ascii", newline="") as file:
            file.write(action + "\r\n")
        log("mapped-input", action=action)

    ack_thread = None
    try:
        guest, = read(base + offsets["g_xbox_mem_offset"], "<Q")
        frame_counter = base + offsets["s_present_generation"]

        def state():
            lamps = decode_lamps(*read(guest + 0x4AF842, "<2B"))
            phase, = read(guest + 0x55D8A8, "<B")
            mode, = read(guest + 0x351C34, "<I")
            fade, = read(guest + 0x357670, "<f")
            bars = read(guest + 0x55D8DC, "<5f")
            mark, = read(guest + 0x55D984, "<f")
            panel, = read(guest + 0x4AFE68, "<B")
            fifth_switch, = read(guest + 0x4AFE70, "<B")
            checklist_state, = read(guest + 0x538A60, "<I")
            checklist_dispatch, = read(guest + 0x537BEF, "<B")
            checklist_selector, *checklist_rows = read(guest + 0x51DFF4, "<6B")
            generation, = read(frame_counter, "<I")
            return dict(generation=generation, phase=phase, mode=mode, fade=fade,
                        lamps=lamps, bars=bars, mark=mark, panel=panel, fifth_switch=fifth_switch,
                        checklist_state=checklist_state, checklist_dispatch=checklist_dispatch,
                        checklist_selector=checklist_selector, checklist_rows=checklist_rows)

        def checklist_sample():
            # These are the fields read by guest 0x0008E700 and its caller
            # 0x0008F150. They are observable without changing guest execution.
            generation, = read(frame_counter, "<I")
            dispatch_state, active = read(guest + 0x538A60, "<II")
            elapsed, = read(guest + 0x538A78, "<I")
            dispatch_enabled, enabled = read(guest + 0x537BEF, "<BB")
            selector, = read(guest + 0x51DFF4, "<B")
            countdown, completion = read(guest + 0x51E028, "<BB")
            handler, = read(guest + 0x894F0, "<I")
            objects, = read(guest + 0x351F68, "<I")
            index, = read(guest + 0x355758, "<H")
            sample = dict(generation=generation, active=active, updates=elapsed,
                          engine_enabled=enabled, object_table=objects, index=index,
                          dispatch_state=dispatch_state, dispatch_enabled=dispatch_enabled,
                          selector=selector, countdown=countdown, completion=completion,
                          selector_3_target=handler)
            selected = objects + index * 0x5C
            if 0x10000 <= objects and selected + 0xB8 <= 0x80000000:
                fields = read_bytes(guest + selected + 0x94, 0x24)
                sample.update(object_kind=fields[0],
                              limit=struct.unpack_from("<i", fields, 4)[0],
                              progress=struct.unpack_from("<f", fields, 12)[0],
                              step=struct.unpack_from("<f", fields, 32)[0])
            if (generation,) == read(frame_counter, "<I"):
                log("checklist-predicate", **sample)

        def wait_for(name, predicate, seconds):
            limit = min(started + 868, time.monotonic() + seconds)
            while time.monotonic() < limit:
                value = state()
                if predicate(value):
                    log(name, **value)
                    return value
                time.sleep(0.12)
            log("stage-timeout", stage=name, **state())
            raise TimeoutError(name)

        def ready_to_close_hatch(values):
            if (values["phase"] != 0 or values["fade"] != 0 or values["lamps"][0] not in (5, 11)
                    or values["lamps"][1:] != [0, 0]):
                return False
            try:
                return cold_cockpit_visible((output / "frame.bmp").read_bytes())
            except OSError:
                return False

        wait_for("cold-cockpit", ready_to_close_hatch, 420)
        preserve("cold-cockpit")
        press("y:12000")
        wait_for("ignition-lamp", lambda s: s["lamps"][1] == 2, 105)
        preserve("ignition-lamp")
        press("black:9000")
        earliest_release = time.monotonic() + 9
        # The idle lamp blinks through zero, so an isolated zero is not an
        # acceptance signal. c59 observed the fully lit lamp during Ignition
        # and only then its release sequence back to a settled zero.
        wait_for("ignition-fully-lit", lambda s: s["lamps"][1] == 15, 45)
        zero_since = None

        def ignition_settled(values):
            nonlocal zero_since
            if time.monotonic() < earliest_release or values["lamps"][1]:
                zero_since = None
                return False
            if zero_since is None:
                zero_since = values["generation"]
            return values["generation"] - zero_since >= 12

        wait_for("ignition-settled", ignition_settled, 65)
        checklist_sample()
        # Selector 3 is the original switch consumer at 0x00088F70. A
        # settled Ignition lamp alone does not establish that it is armed.
        wait_for("switch-list-accepting", lambda s: s["checklist_state"] == 5
                 and s["checklist_dispatch"] != 0 and s["checklist_selector"] == 3, 105)

        hwnd = user.FindWindowW("XboxRecompFramebuffer", None)
        window_pid = wt.DWORD()
        if not hwnd or not user.GetWindowThreadProcessId(hwnd, ct.byref(window_pid)) or window_pid.value != pid:
            raise RuntimeError("Framebuffer window does not belong to this diagnostic")
        for index, key in enumerate("67890"):
            if not user.PostMessageW(hwnd, 0x0100, ord(key), 1):
                raise ct.WinError(ct.get_last_error())
            try:
                time.sleep(0.65)
            finally:
                user.PostMessageW(hwnd, 0x0101, ord(key), 0xC0000001)
            time.sleep(0.95)
            log("mapped-switch", key=key)
            expected = (1 << min(index + 1, 4)) - 1
            wait_for("switch-confirmed", lambda s: (s["panel"] & expected) == expected
                     and (index < 4 or s["fifth_switch"] == 0xFF), 10)
        next_sample = 0.0

        # Start only counts while every stability bar is at or above the mark.
        # g034 pressed with one bar 0.002 above it, the bar dipped, and the
        # gate was lost; press with a margin and retry if the HUD stays away.
        start_margin = 0.02

        def stability_ready(values):
            nonlocal next_sample
            sampled_at = time.monotonic()
            if sampled_at >= next_sample:
                checklist_sample()
                next_sample = sampled_at + 8
            return (values["phase"] == 2 and values["lamps"][2] == 5
                    and 0 < values["mark"] <= 1
                    and all(bar >= values["mark"] + start_margin for bar in values["bars"]))

        def running(values):
            return values["phase"] == 9 and values["fade"] == 0

        for attempt in range(3):
            wait_for("stability-ready", stability_ready, 180 if attempt == 0 else 60)
            if attempt == 0:
                preserve("stability-ready")
            press("start:1700")
            try:
                wait_for("running-hud", running, 20 if attempt < 2 else 60)
                break
            except TimeoutError:
                if running(state()):
                    break
                log("start-retry", attempt=attempt + 1)
                if attempt == 2:
                    raise
        preserve("running-hud")

        def sample_scanouts(event, seconds, arm_profile=False, check=None, **fields):
            def sample_ack():
                tick_before = kernel.GetTickCount64()
                cpu_times = ack_thread_cpu(kernel, ack_thread)
                put, get = read(nv2a_memory + 0x800040, "<II")
                dma_words, = read(base + offsets["s_tot_words"], "<I")
                return [tick_before, kernel.GetTickCount64(), *cpu_times, put, get, dma_words]

            ack_samples = [sample_ack()] if arm_profile and ack_thread else []
            first, = read(frame_counter, "<I")
            tick_start = kernel.GetTickCount64()
            before = last = time.monotonic()
            if arm_profile:
                with profile_marker.open("x"):
                    pass
            intervals = []
            previous = first
            observed = 0
            dropped = 0
            longest = 0.0
            longest_end = None
            next_check = before
            next_ack_sample = before
            while time.monotonic() - before < seconds:
                generation, = read(frame_counter, "<I")
                if generation != previous:
                    now = time.monotonic()
                    step = generation - previous
                    if step < 1:
                        raise RuntimeError("Presentation generation moved backward")
                    if observed and step == 1:
                        frame_ms = (now - last) * 1000.0
                        intervals.append(frame_ms)
                        if frame_ms > longest:
                            longest = frame_ms
                            longest_end = tick_start + (now - before) * 1000.0
                    dropped += step - 1
                    observed += 1
                    previous, last = generation, now
                if check and time.monotonic() >= next_check:
                    check()
                    next_check = time.monotonic() + 0.12
                if arm_profile and ack_thread and time.monotonic() >= next_ack_sample:
                    ack_samples.append(sample_ack())
                    next_ack_sample = time.monotonic() + 0.1
                time.sleep(0.005)
            elapsed = time.monotonic() - before
            tick_end = kernel.GetTickCount64()
            ordered = sorted(intervals)
            worst = ordered[-max(1, math.ceil(len(ordered) * 0.01)):]
            log(event, frames=previous - first, seconds=elapsed,
                rate=(previous - first) / elapsed, skipped_generations=dropped,
                observed_unique_frames=observed, observed_unique_fps=observed / elapsed,
                complete_frame_intervals=len(ordered),
                p99_ms=ordered[math.ceil(len(ordered) * 0.99) - 1] if ordered and not dropped else None,
                longest_observed_interval_ms=longest if longest_end is not None else None,
                longest_interval_end_host_tick_ms=longest_end,
                host_tick_start_ms=tick_start, host_tick_end_ms=tick_end,
                median_ms=statistics.median(ordered) if ordered else None,
                low_1pct_estimate=1000 / statistics.mean(worst) if worst else None,
                **fields)
            if ack_samples:
                log("nv2a-ack-cpu-sample", tid=kernel.GetThreadId(ack_thread),
                    columns=["tick_before_ms", "tick_after_ms", "kernel_100ns", "user_100ns",
                             "dma_put", "dma_get", "published_dma_words_u32"], samples=ack_samples)

        if sample_ack_thread:
            kernel.GetThreadTimes.argtypes = (wt.HANDLE, *([ct.POINTER(wt.FILETIME)] * 4))
            kernel.GetThreadId.argtypes = (wt.HANDLE,)
            kernel.GetThreadId.restype = wt.DWORD
            remote_thread, = read(base + offsets["g_nv2a_ack_thread"], "<Q")
            nv2a_memory, = read(base + offsets["g_nv2a_memory"], "<Q")
            if not remote_thread or not nv2a_memory:
                raise RuntimeError("The verified NV2A worker or memory is missing")
            ack_thread = duplicate_query_thread(kernel, handle, pid, remote_thread)
        sample_scanouts("running-scanout-cadence", 15, profile_nv2a)
        preserve("running-hud-after-sample")
        if followup_sample_seconds:
            sample_scanouts("running-scanout-followup", followup_sample_seconds)
            preserve("running-hud-after-followup")

        if drive or departure or contact:
            def driving_state():
                values = state()
                if values["phase"] != 9 or values["fade"] != 0:
                    raise RuntimeError("The running cockpit gate closed during the driving check")
                gear, = read(guest + 0x351C58, "<I")
                # The decoded report starts at 0x4AF638. 0x4AF640 is
                # a button byte eight bytes into that report.
                snapshot = read_bytes(guest + 0x4AF638, 28)
                return dict(generation=values["generation"], gear=gear,
                            **decode_driving_input(snapshot))

            def wait_method_frame(stderr, offset, deadline):
                begin = None
                suffix = b""
                with stderr.open("rb") as trace:
                    trace.seek(offset)
                    while time.monotonic() < deadline:
                        at = trace.tell()
                        chunk = trace.read(256 * 1024)
                        if not chunk:
                            driving_state()
                            time.sleep(0.2)
                            continue
                        window = suffix + chunk
                        base_offset = at - len(suffix)
                        if begin is None:
                            marker = window.find(b"[FTRACE] frame begins")
                            if marker >= 0:
                                begin = base_offset + marker
                        if begin is not None:
                            marker = window.find(b"[FTRACE] end of frame", max(0, begin - base_offset))
                            if marker >= 0:
                                log("method-frame-complete", start=begin, end=base_offset + marker)
                                return
                        suffix = window[-32:]
                raise RuntimeError("No complete one-shot NV2A method frame before deadline")

            def driving_step(name, action, milliseconds, accepted, measure=False, trace_frame=False):
                if time.monotonic() + milliseconds / 1000 + 3 >= started + 868:
                    raise TimeoutError("Insufficient remaining time for the driving step")
                baseline = driving_state()
                press(f"{action}:{milliseconds}")
                deadline = time.monotonic() + milliseconds / 1000 + 2
                observed = False
                trace_offset = None
                trace_deadline = None
                stderr = output / "stderr.log"
                def check():
                    nonlocal observed, trace_offset, trace_deadline
                    current = driving_state()
                    if current["generation"] > baseline["generation"] and accepted(current):
                        if not observed:
                            log("driving-input-accepted", step=name, **current)
                            if not measure:
                                preserve(name)
                            if trace_frame:
                                trace_offset = stderr.stat().st_size
                                method_marker.touch(exist_ok=False)
                                trace_deadline = min(started + 850, time.monotonic() + 240)
                                log("method-frame-armed", step=name, offset=trace_offset,
                                    generation=current["generation"])
                            observed = True

                if measure:
                    sample_scanouts("departure-scanout-cadence", milliseconds / 1000,
                                    check=check, step=name, input=action)
                while time.monotonic() < deadline:
                    check()
                    time.sleep(0.12)
                if not observed:
                    log("driving-input-missed", step=name, **driving_state())
                    raise RuntimeError(f"Guest did not confirm {name}")
                if measure:
                    preserve(name)
                if trace_offset is not None:
                    wait_method_frame(stderr, trace_offset, trace_deadline)

            driving_step("first-gear", "up", 1300, lambda s: s["gear"] == 1)
            if departure or contact:
                # Leave the starting structure without rotating into the side
                # wall. Split the forward test so each interval has evidence.
                for segment in range(1, forward_segments + 1):
                    if segment == 3 and approach_gear == 2:
                        driving_step("second-gear", "up", 1300, lambda s: s["gear"] == 2)
                    gear = approach_gear if segment >= 3 else 1
                    driving_step(f"forward-{segment}", "rt", 20000,
                                 lambda s: s["gear"] == gear and s["throttle"] == 65535 and s["turn"] == 0,
                                 measure=measure_motion, trace_frame=trace_method_frame and segment == 3)
                driving_step("departure-brake", "lt", 11000,
                             lambda s: s["brake"] == 65535 and s["throttle"] == 0)
                preserve("after-departure")
                if contact:
                    end = min(started + 868, time.monotonic() + 150)
                    log("contact-window", seconds=max(0, end - time.monotonic()), **driving_state())
                    while time.monotonic() < end:
                        driving_state()
                        time.sleep(0.25)
                    preserve("contact-end")
            else:
                driving_step("accelerator", "rt", 11000, lambda s: s["throttle"] == 65535)
                driving_step("steering", "rt+lright", 9000,
                             lambda s: s["throttle"] == 65535 and s["turn"] == 32767)
                driving_step("brake", "lt", 11000, lambda s: s["brake"] == 65535 and s["throttle"] == 0)
                driving_step("aim-right", "rright", 2600, lambda s: s["aim"] == 65535)
                preserve("after-driving")
    finally:
        if ack_thread:
            kernel.CloseHandle(ack_thread)
        kernel.CloseHandle(handle)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("pid", type=int)
    parser.add_argument("output", type=Path)
    parser.add_argument("image", type=Path)
    parser.add_argument("base", type=lambda s: int(s, 16))
    parser.add_argument("--expected-image-sha256", default=C95_EXE_SHA256)
    parser.add_argument("--expected-map-sha256", default=C95_MAP_SHA256)
    route_options = parser.add_mutually_exclusive_group()
    route_options.add_argument("--drive", action="store_true")
    route_options.add_argument("--departure", action="store_true")
    route_options.add_argument("--contact", action="store_true")
    parser.add_argument("--forward-segments", type=int, choices=range(1, 7), default=3)
    parser.add_argument("--approach-gear", type=int, choices=(1, 2), default=1)
    parser.add_argument("--profile-nv2a", action="store_true")
    parser.add_argument("--sample-ack-thread", action="store_true",
                        help="Sample CPU time and DMA positions in the stationary NV2A profile")
    parser.add_argument("--followup-sample-seconds", type=int, choices=(15, 30, 60), default=0)
    parser.add_argument("--measure-motion", action="store_true",
                        help="Measure each mapped forward segment, including input engagement")
    parser.add_argument("--nav-ms", type=int, choices=range(80, 351), default=350, metavar="80-350",
                        help="Cursor tap length on the menu route (shorter for fast menus)")
    parser.add_argument("--trace-method-frame", action="store_true",
                        help="Capture one NV2A method frame on the third departure hold")
    args = parser.parse_args()
    if args.forward_segments != 3 and not (args.departure or args.contact):
        parser.error("--forward-segments requires --departure or --contact")
    if args.measure_motion and not (args.departure or args.contact):
        parser.error("--measure-motion requires --departure or --contact")
    if args.sample_ack_thread and (not args.profile_nv2a or args.trace_method_frame):
        parser.error("--sample-ack-thread requires the stationary NV2A profile without a method trace")
    if args.trace_method_frame and (not args.departure or args.forward_segments != 3 or args.measure_motion):
        parser.error("--trace-method-frame requires the three-segment departure without motion timing")
    if args.approach_gear == 2 and (not (args.departure or args.contact) or args.forward_segments < 3):
        parser.error("--approach-gear 2 requires at least three departure or contact segments")
    startup(args.pid, args.output, args.image, args.base,
            args.drive, args.departure, args.contact, args.forward_segments,
            args.expected_image_sha256, args.expected_map_sha256, args.approach_gear,
            args.profile_nv2a, args.followup_sample_seconds, args.measure_motion, args.trace_method_frame,
            args.sample_ack_thread, args.nav_ms)
