#!/usr/bin/env python3
# SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
# SPDX-FileCopyrightText: 2026 Manoj Bhat
# Android's app seccomp filter kills (SIGSYS) syscalls bionic does not use. glibc probes these at start-up and has a fallback
# for ENOSYS, so turn each "mov x8,#N ; ... ; svc #0" for those N into "mov x0,#-ENOSYS".
import struct, sys
path = sys.argv[1]
data = bytearray(open(path, 'rb').read())
NUMS = {99: 'set_robust_list', 293: 'rseq', 435: 'clone3'}
SVC = 0xD4000001
NOSYS = 0x92800000 | (37 << 5)           # movn x0, #37  => x0 = -38
words = len(data) // 4
done = {}
for i in range(0, words * 4, 4):
    w = struct.unpack_from('<I', data, i)[0]
    n = None
    if (w & 0xFFE0001F) == 0xD2800008: n = (w >> 5) & 0xFFFF       # movz x8, #imm
    elif (w & 0xFFE0001F) == 0x52800008: n = (w >> 5) & 0xFFFF     # movz w8, #imm
    if n in NUMS:
        for j in range(1, 25):
            if i + 4 * j + 4 > len(data): break
            v = struct.unpack_from('<I', data, i + 4 * j)[0]
            if v == SVC:
                struct.pack_into('<I', data, i + 4 * j, NOSYS); done[NUMS[n]] = done.get(NUMS[n], 0) + 1; break
            if (v & 0xFFE0001F) in (0xD2800008, 0x52800008) or (v & 0xFC000000) in (0x14000000, 0x94000000) or v == 0xD65F03C0: break
open(path, 'wb').write(data)
print('patched', done)
