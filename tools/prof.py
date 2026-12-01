#!/usr/bin/env python3
# frank-xcom — frank-sdk's PC samples ("~C prof US~": PROF BEGIN n, rows of
# hex PCs, PROF END) as a table of functions, from the ELF's symbols.
#
#   tools/prof.py LOG [build-m2/m2_frank-xcom.elf] [TOP]
#
# tools/play.py's "prof" step calls table() itself.
# SPDX-License-Identifier: GPL-3.0-or-later
import bisect
import re
import subprocess
import sys


class Symbols:
    def __init__(self, elf):
        syms = []
        out = subprocess.run(["arm-none-eabi-nm", "-n", "-S", "--defined-only", "-C", elf],
                             capture_output=True, text=True).stdout
        for line in out.splitlines():
            p = line.split(None, 3)
            if len(p) == 4 and p[2] in "tTwW":
                syms.append((int(p[0], 16), int(p[1], 16), p[3]))
            elif len(p) >= 3 and len(p[1]) == 1 and p[1] in "tTwW":   # no size
                syms.append((int(p[0], 16), 0, line.split(None, 2)[2]))
        syms.sort()
        self.syms = syms
        self.addrs = [s[0] for s in syms]

    def name(self, a):
        i = bisect.bisect_right(self.addrs, a) - 1
        j = i
        while i >= 0:
            start, size, name = self.syms[i]
            if start <= a < start + max(size, 2):
                return name
            if a - start > 0x10000:
                break
            i -= 1
        # no sized symbol covers it (libgcc's and the SDK's assembly):
        # the nearest one before it
        if j >= 0 and a - self.syms[j][0] < 0x1000:
            return "~" + self.syms[j][2]
        return "?%08x" % a


def samples(lines):
    """the PCs of the last PROF BEGIN..PROF END block"""
    pcs, inside = [], False
    for line in lines:
        if line.startswith("PROF BEGIN"):
            pcs, inside = [], True
        elif line.startswith("PROF END"):
            inside = False
        elif inside:
            pcs += [int(w, 16) for w in re.findall(r"\b[0-9a-f]{8}\b", line)]
    return [p for p in pcs if p]


def short(name):
    name = name.replace("OpenXcom::", "").replace("(anonymous namespace)::", "")
    name = re.sub(r"\((?:[^()]|\([^()]*\))*\)( const)?$", r"()\1", name)   # the arguments
    return name[:110]


def table(lines, elf, top=40):
    pcs = samples(lines)
    if not pcs:
        return "no samples\n"
    sym = Symbols(elf)
    funcs = {}
    for pc in pcs:
        a = pc & ~1
        region = "sram" if a >= 0x20000000 else "flash"
        k = (short(sym.name(a)), region)
        funcs[k] = funcs.get(k, 0) + 1
    out = ["%d samples" % len(pcs)]
    for (f, region), n in sorted(funcs.items(), key=lambda kv: -kv[1])[:top]:
        out.append("%6.2f%%  %5d  %-5s %s" % (100.0 * n / len(pcs), n, region, f))
    return "\n".join(out) + "\n"


if __name__ == "__main__":
    log = sys.argv[1]
    elf = sys.argv[2] if len(sys.argv) > 2 else "build-m2/m2_frank-xcom.elf"
    top = int(sys.argv[3]) if len(sys.argv) > 3 else 40
    print(table(open(log, errors="replace").read().splitlines(), elf, top), end="")
