# SPDX-License-Identifier: MIT
"""Recognize an SDK yield while a single signed MEM1 counter is positive."""
import hashlib
import struct


def yield_loop(words, pc, target):
    """Return (base register, signed displacement) for the entire back edge."""
    if len(words) != 4:
        return None
    branch, load, compare, again = words
    offset = target - pc
    if not -(1 << 25) <= offset < (1 << 25) or offset & 3:
        return None
    if branch != (0x48000001 | (offset & 0x03fffffc)) or load >> 26 != 32:
        return None
    reg, base = (load >> 21) & 31, (load >> 16) & 31
    # The pointer must survive the ABI call. Only CR0 signed compare to
    # zero followed by bgt to the bl itself. No timer or abort test.
    if base < 13 or reg == base or compare != (0x2c000000 | reg << 16) or again != 0x4181fff4:
        return None
    return base, ((load & 0xffff) ^ 0x8000) - 0x8000


def bind_yield_loop(output, dol, binding):
    caller, call, target, pending, queue = (int(binding[key], 0) for key in
                                            ('caller', 'call', 'callee', 'pending', 'run_queue'))
    with dol.open('rb') as stream:
        header = struct.unpack('>54I', stream.read(216))

        def code(pc, length):
            for n in range(7):
                delta = pc - header[18+n]
                if 0 <= delta <= header[36+n] - length:
                    stream.seek(header[n] + delta)
                    return stream.read(length)
            raise ValueError(f'Yield wait outside executable code at {pc:08X}')

        loop = yield_loop(struct.unpack('>4I', code(call, 16)), call, target)
        sdk = code(target, 60)
        if not loop or hashlib.sha256(sdk).hexdigest() != binding['yield_sha256']:
            raise ValueError('Frame wait or SDK yield function changed')
        # Pin the interrupt mask, scheduler and restore callees as well.
        callees = [target]
        for pos in (16, 28, 36):
            word, = struct.unpack_from('>I', sdk, pos)
            if word & 0xfc000003 != 0x48000001:
                raise ValueError('Expected an SDK call')
            callees.append(target + pos + ((word & 0x03fffffc) ^ 0x02000000) - 0x02000000)
    base, disp = loop
    guards = ','.join(f'0x{pc:08X}u' for pc in callees)
    entry = f'static void dr_native_body_{caller:08X}(DrNativeCpu* cpu, u8* mem) {{\n'
    original = f'    dr_native_{target:08X}(cpu, mem); }}'
    for shard in sorted(output.glob('native_[0-9]*.c')):
        source = shard.read_text(encoding='utf-8')
        head, found, rest = source.partition(entry)
        if not found:
            continue
        body, end, tail = rest.partition('\n}\n')
        link = f'    lr = DR_NATIVE_GUEST_PC(0x{call+4:08X}u);'
        if not end or body.count(original) != 1 or link not in body.partition(original)[0]:
            raise ValueError('Expected a single direct frame wait call')
        replacement = (
            '    extern bool dr_native_yield_wait(DrNativeCpu*,u32,u32,u32,const u32*);\n'
            f'    static const u32 sdk_entries[] = {{{guards}}};\n'
            f'    if (r[{base}]+0x{disp & 0xffffffff:08X}u != 0x{pending:08X}u ||\n'
            f'        !dr_native_yield_wait(cpu,0x{call:08X}u,0x{queue:08X}u,0x{pending:08X}u,sdk_entries))\n'
            f'    {original}')
        shard.write_text(head + found + body.replace(original, replacement) + end + tail,
                         encoding='utf-8', newline='\n')
        return
    raise ValueError('Missing native yield wait caller')
