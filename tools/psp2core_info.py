#!/usr/bin/env python3
# Copyright (C) 2026 UKO_Productions
# SPDX-License-Identifier: GPL-3.0-or-later

"""Summarise a PS Vita crash dump (ux0:data/psp2core-*.psp2dmp) without extra dependencies.

    python3 -I tools/psp2core_info.py DUMP.psp2dmp [--elf build/vita/l4d2vita] [--module l4d2vita]

Prints every thread (name, stop reason, PC, registers), the module map with the module that
contains each crashed thread's PC, and a scan of the crashed thread's stack for return
addresses inside --module. With --elf (the unstripped ELF that produced the eboot) those
addresses are resolved with arm-vita-eabi-addr2line.

Layout notes (reverse-engineered from dumps of this project; written for this repo):
  * the .psp2dmp is gzip-compressed; inside is an ELF core (ET_CORE, EM_ARM)
  * PT_NOTE segments hold COREFILE_INFO, THREAD_INFO, THREAD_REG_INFO, MODULE_INFO, ...
  * THREAD_INFO:     u32 ?, u32 count, then records (u32 size first): uid @4, name @8,
                     status u16 @0x30, stop_reason @0x74, pc @0x9c
  * THREAD_REG_INFO: u32 ?, u32 count, then records (u32 size first): tid @4, r0..r15 @8
  * MODULE_INFO:     names followed by segment records (attr 5 = RX / 6 = RW, base, size)
"""
import argparse
import gzip
import os
import re
import shutil
import struct
import subprocess
import sys


def u32(b, o):
    return struct.unpack_from("<I", b, o)[0]


def load(path):
    raw = open(path, "rb").read()
    if raw[:2] == b"\x1f\x8b":
        raw = gzip.decompress(raw)
    if raw[:4] != b"\x7fELF":
        sys.exit("not an ELF core: %s" % path)
    return raw


def parse(d):
    phoff = u32(d, 28)
    phentsize, phnum = struct.unpack_from("<HH", d, 42)
    notes, loads = {}, []
    for i in range(phnum):
        o = phoff + i * phentsize
        p_type, p_off, p_vaddr, _, p_filesz = struct.unpack_from("<5I", d, o)
        if p_type == 4:
            q = p_off
            while q < p_off + p_filesz:
                ns, ds, _ = struct.unpack_from("<3I", d, q)
                name = d[q + 12:q + 12 + ns].rstrip(b"\0").decode("latin1")
                dq = q + 12 + ((ns + 3) & ~3)
                notes[name] = d[dq:dq + ds]
                q = dq + ((ds + 3) & ~3)
        elif p_type == 1:
            loads.append((p_vaddr, p_off, p_filesz))
    return notes, loads


def records(blob):
    n, off = u32(blob, 4), 8
    for _ in range(n):
        sz = u32(blob, off)
        yield blob[off:off + sz]
        off += sz


def modules(mi):
    names = [(m.start(), m.group().decode()) for m in re.finditer(rb"[A-Za-z][A-Za-z0-9_]{3,}", mi)]
    segs, seen = [], set()
    for o in range(0, len(mi) - 12, 4):
        attr = u32(mi, o) & 0xFFFF
        if attr not in (5, 6):
            continue
        base, size = struct.unpack_from("<II", mi, o + 4)
        if not (0x80000000 <= base < 0xF0000000 and 0 < size < 0x4000000):
            continue
        name = None
        for no, n in names:
            if no < o:
                name = n
        if (name, base) not in seen:
            seen.add((name, base))
            segs.append((name, "RX" if attr == 5 else "RW", base, size))
    return segs


def read_mem(d, loads, addr, length):
    for vaddr, off, size in loads:
        if vaddr <= addr < vaddr + size:
            n = min(length, vaddr + size - addr)
            return d[off + addr - vaddr:off + addr - vaddr + n]
    return b""


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("dump")
    ap.add_argument("--elf", help="unstripped ELF of the crashed eboot (for addr2line)")
    ap.add_argument("--module", default="l4d2vita", help="module whose return addresses to resolve")
    ap.add_argument("--stack-words", type=int, default=512)
    a = ap.parse_args()

    d = load(a.dump)
    notes, loads = parse(d)
    segs = modules(notes.get("MODULE_INFO", b""))

    def owner(pc):
        for n, kind, b, s in segs:
            if b <= pc < b + s:
                return "%s+0x%x" % (n, pc - b)
        return "?"

    threads = {}
    for t in records(notes["THREAD_INFO"]):
        threads[u32(t, 4)] = (t[8:40].split(b"\0")[0].decode("latin1"), struct.unpack_from("<H", t, 0x30)[0],
                              u32(t, 0x74), u32(t, 0x9C))
    regs = {u32(r, 4): [u32(r, 8 + 4 * i) for i in range(16)] for r in records(notes["THREAD_REG_INFO"])}

    crashed = []
    print("threads:")
    for uid, (name, status, reason, pc) in threads.items():
        mark = "  <-- STOPPED (reason 0x%08x)" % reason if reason else ""
        print("  %08x %-26s status %04x pc %08x %s%s" % (uid, name, status, pc, owner(pc), mark))
        if reason:
            crashed.append(uid)
    print("modules:")
    for n, kind, b, s in segs:
        print("  %-26s %s %08x..%08x" % (n, kind, b, b + s))

    rx = [(b, s) for n, k, b, s in segs if n == a.module and k == "RX"]
    addr2line = shutil.which("arm-vita-eabi-addr2line") or os.path.expanduser("~/vitasdk/bin/arm-vita-eabi-addr2line")
    link_base = None
    if a.elf and rx:
        out = subprocess.run([os.path.expanduser("~/vitasdk/bin/arm-vita-eabi-readelf"), "-lW", a.elf],
                             capture_output=True, text=True).stdout
        m = re.search(r"LOAD\s+\S+\s+(0x[0-9a-f]+)\s+\S+\s+\S+\s+\S+\s+R E", out)
        link_base = int(m.group(1), 16) if m else None

    for uid in crashed:
        r = regs.get(uid)
        if not r:
            continue
        print("crashed thread %08x (%s):" % (uid, threads[uid][0]))
        print("  " + " ".join("r%d=%08x" % (i, v) for i, v in enumerate(r)))
        print("  pc %s, lr %s" % (owner(r[15]), owner(r[14])))
        if not rx:
            continue
        lo, size = rx[0]
        stack = read_mem(d, loads, r[13], 4 * a.stack_words)
        print("  return addresses into %s on the stack (newest first):" % a.module)
        for k in range(len(stack) // 4):
            v = u32(stack, 4 * k)
            if lo <= v < lo + size:
                line = "    sp+0x%03x %08x" % (4 * k, v)
                if link_base is not None:
                    elf_addr = (v & ~1) - lo + link_base
                    fn = subprocess.run([addr2line, "-f", "-C", "-e", a.elf, "%x" % elf_addr],
                                        capture_output=True, text=True).stdout.splitlines()
                    line += "  %s" % (fn[0] if fn else "?")
                print(line)


if __name__ == "__main__":
    main()
