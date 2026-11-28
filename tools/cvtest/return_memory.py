"""Memory samples at each native return and each minute of post-load gameplay (USA)."""
import csv
import ctypes
import os
import struct
from pathlib import Path

import cvtest


def host_bytes(pid):
    if os.name != "nt":
        process = Path("/proc") / str(pid)
        status = (process / "status").read_text().splitlines()
        resident = int(next(line.split()[1] for line in status if line.startswith("VmRSS:"))) * 1024
        # Linux reports private resident pages, Windows reports private committed bytes.
        rollup = process / "smaps_rollup"
        if not rollup.is_file():
            return resident, None
        private = sum(int(line.split()[1]) for line in rollup.read_text().splitlines()
                      if line.startswith(("Private_Clean:", "Private_Dirty:", "Private_Hugetlb:")))
        return resident, private * 1024
    from ctypes import wintypes

    class Counters(ctypes.Structure):
        _fields_ = [("size", wintypes.DWORD), ("faults", wintypes.DWORD)] + [
            (name, ctypes.c_size_t) for name in ("peak_ws", "ws", "peak_paged", "paged", "peak_nonpaged",
                                                 "nonpaged", "pagefile", "peak_pagefile", "private")]
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.OpenProcess.restype = wintypes.HANDLE
    handle = kernel.OpenProcess(0x410, False, pid)
    counts = Counters()
    counts.size = ctypes.sizeof(counts)
    try:
        if not ctypes.WinDLL("psapi").GetProcessMemoryInfo(wintypes.HANDLE(handle), ctypes.byref(counts), counts.size):
            raise ctypes.WinError(ctypes.get_last_error())
        return counts.ws, counts.private
    finally:
        kernel.CloseHandle(wintypes.HANDLE(handle))


class MemoryGame(cvtest.Game):
    # The seven work arenas' descriptors (start, length, circular free list).
    arenas = {0xC6D710: 0x8000, 0xC69710: 0x4000, 0xC77710: 0x4000, 0xC3D710: 0x4000,
              0xC75710: 0x2000, 0xC41710: 0x18000, 0xC59710: 0x10000}

    def play(self, entries, limit=None):
        sample = "return" if "back+start" in entries else "minute" if "60000:wait:5" in entries else None
        if not sample:
            return super().play(entries, limit)
        spans = {0x565560: 84, 0x12FCB00: 4, **self.arenas}
        for addr in getattr(self, "segments", ()):
            spans[addr] = 0x48
        if getattr(self, "heap", 0):
            spans[self.heap] = 0x160
        dump = self.live / "dump.txt"
        dump.write_text(",".join(f"{a:#x}:{n:#x}" for a, n in spans.items()))
        try:
            result = super().play(entries, limit)
        finally:
            dump.write_text("")
        state = result[0]
        if state is None or state["frame"] < 10 or "Relaunched:" in self.log.read_text(errors="replace"):
            return result
        memory = {a: (self.live / f"mem-{self.n}-{a:08X}.bin").read_bytes() for a in spans}
        allocated = 0
        for addr, size, head in struct.iter_unpack("<III", memory[0x565560]):
            if self.arenas.get(addr) != size:
                raise ValueError("Invalid guest work arena descriptor")
            free, node, seen = 0, head, set()
            while node and node not in seen:
                seen.add(node)
                if not addr <= node <= addr + size - 8:
                    raise ValueError("Invalid guest work arena free list")
                node, length = struct.unpack_from("<II", memory[addr], node - addr)
                free += length
            if node != head or free > size:
                raise ValueError("Invalid guest work arena size")
            allocated += size - free
        self.heap, = struct.unpack("<I", memory[0x12FCB00])
        heap = memory.get(self.heap)
        in_use = None
        if heap and len(heap) >= 0x160 and struct.unpack_from("<I", heap, 0x10)[0] == 0xEEFFEEFF:
            self.segments = [addr for addr in struct.unpack_from("<64I", heap, 0x60) if addr]
            if all(a in memory and struct.unpack_from("<I", memory[a], 0x10)[0] == 0xFFEEFFEE for a in self.segments):
                committed = sum(struct.unpack_from("<I", memory[a], 0x24)[0] - struct.unpack_from("<I", memory[a], 0x30)[0]
                                for a in self.segments) * 4096
                in_use = committed - struct.unpack_from("<I", heap, 0x30)[0] * 16
        resident, private = host_bytes(self.proc.pid)
        path = self.folder.parent / "return-memory.csv"
        first = not path.exists()
        with path.open("a", newline="", encoding="utf-8") as stream:
            writer = csv.writer(stream)
            if first:
                writer.writerow(("sample", "frame", "resident_bytes", "private_bytes", "arena_bytes", "default_heap_bytes"))
            writer.writerow((sample, state["frame"], resident, private, allocated, in_use))
        return result
