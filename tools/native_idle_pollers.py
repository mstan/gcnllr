# SPDX-License-Identifier: MIT
"""Bind verified OSYieldThread sites. All addresses are for the original DOL."""
import hashlib
import json
import re
import struct
import sys


def integer(value):
    number = int(value, 0) if isinstance(value, str) else value
    if type(number) is not int or not 0 <= number <= 0xffffffff:
        raise ValueError("invalid unsigned value")
    return number


def address(value, size=4):
    n = integer(value)
    if n & 3 or not 0x80000000 <= n <= 0x81800000 - size:
        raise ValueError("expected an aligned MEM1 address")
    return n


def predicate(item):
    op = item['op']
    if op in ('zero', 'nonzero'):
        offset = integer(item.get('indirect_offset', 0))
        if offset & 3 or offset > 4092:
            raise ValueError("invalid indirect offset")
        return [address(item['address']), offset, int('indirect_offset' in item), int(op == 'nonzero'), 0]
    if op == 'array_clear':
        count, stride, offset, mask = (integer(item[k]) for k in ('count', 'stride', 'offset', 'mask'))
        if not (0 < count <= 1024 and offset < stride <= 4096 and
                count * stride <= 0x10000 and 0 < mask <= 255):
            raise ValueError("invalid array guard")
        return [address(item['pointer']), offset, count, mask, stride]
    raise ValueError("unknown idle condition")


def initializer(values):
    return '{' + ','.join(f'0x{v:X}u' for v in values) + '}'


def binding_digest(dol, build):
    sdk = dict(build['idle_sdk'])
    sdk.pop('sha256', None)
    spec = [sdk, build['sdk']['save_context_call'], build['idle_pollers']]
    h = hashlib.sha256(dol.read_bytes())
    h.update(json.dumps(spec, separators=(',', ':'), sort_keys=True).encode('ascii'))
    return h.hexdigest()


def describe(dol, build, symbols):
    sdk = build['idle_sdk']
    # Pin the entire original program together with the reviewed declaration.
    # This includes each complete callee, call site, data address and condition.
    if binding_digest(dol, build) != sdk['sha256']:
        raise ValueError("DOL or idle declaration mismatch")
    objects = {int(at, 16): int(size, 16) for at, size in re.findall(
        r'\.(?:s?bss|s?data):0x([\da-fA-F]+);\s*// type:object size:0x([\da-fA-F]+)',
        symbols.read_text(encoding='utf-8'))}

    def variable(value, size=4):
        at = address(value, size)
        if objects.get(at, 0) < size:
            raise ValueError(f"missing or short data object at {at:08X}")
        return at

    pc = address(sdk['yield'])
    select = address(sdk['select'])
    save = address(build['sdk']['save_context_call'])
    with dol.open('rb') as f:
        h = struct.unpack('>54I', f.read(216))

        def code(at, size):
            for i in range(7):
                delta = at - h[18+i]
                if 0 <= delta <= h[36+i] - size:
                    f.seek(h[i] + delta)
                    data = f.read(size)
                    if len(data) == size:
                        return data
            raise ValueError(f"not in DOL text at {at:08X}")

        def target(at):
            insn, = struct.unpack('>I', code(at, 4))
            if insn & 0xfc000003 != 0x48000001:
                raise ValueError(f"expected a direct call at {at:08X}")
            return at + ((insn & 0x03fffffc) ^ 0x02000000) - 0x02000000

        calls = [target(pc + n) for n in (16, 28, 36)] + [target(save)]
        if calls[1] != select or not select <= save < select + 4096:
            raise ValueError("unexpected scheduler")
        entries = [pc, *calls]
        loading = ''
        if 'loading' in sdk:
            phase = sdk['loading']
            at = address(phase['function'])
            code(at, 4)
            seq = variable(phase['sequence'], 8)
            value, first, last = (integer(phase[k]) for k in ('value', 'first', 'last'))
            if not value or not first or first > last:
                raise ValueError("invalid covered loading phase")
            loading = ('#define GCNLLR_LOAD_PHASE 1\n'
                       f'static const u32 load_pc=0x{at:X}u, load_seq=0x{seq:X}u, '
                       f'load_value={value}u, load_first={first}u, load_last={last}u;\n')
        rows = []
        seen = set()
        for row in build['idle_pollers']:
            entry, lr = address(row['caller']), address(row['yield_return'])
            if lr in seen or target(lr-4) != pc or lr <= entry:
                raise ValueError("ambiguous or invalid yield call")
            seen.add(lr)
            thread = variable(row['thread'], 0x318) if 'thread' in row else 0
            if not thread and 'queues' in sdk:
                raise ValueError("peer waits require specific thread identities")
            guards = [predicate(g) for g in row['idle']]
            for guard in guards:
                variable(guard[0])
            if len(guards) > 8:
                raise ValueError("too many idle conditions")
            for value in [entry, *map(address, row.get('also_guard', []))]:
                code(value, 4)
                if value not in entries:
                    entries.append(value)
            checks = ','.join(map(initializer, guards)) or '{0}'
            reg = offset = mask = value = 0
            if 'disc_wait' in row:
                reg, offset, mask, value = (integer(row['disc_wait'][k]) for k in
                                            ('register', 'offset', 'mask', 'value'))
                if not (thread and 14 <= reg <= 31 and offset <= 4094 and not offset & 1
                        and 0 < mask <= 65535 and not value & ~mask):
                    raise ValueError("invalid active DVD status guard")
            rows.append(f'    {{0x{thread:X}u,0x{lr:X}u,{len(guards)},{{{checks}}},'
                        f'{reg},{offset},{mask},{value}}}')
    if not 1 <= len(rows) <= 8:
        raise ValueError("expected one to eight polling sites")
    queues = variable(sdk['queues'], 256) if 'queues' in sdk else 0
    return pc, (
        f'static const char idle_binding[]="{sdk["sha256"]}";\n'
        f'static const u32 idle_sdk_entries[]={initializer(entries)};\n'
        f'static const u32 idle_bits=0x{variable(sdk["ready"]):X}u, idle_queues=0x{queues:X}u;\n'
        f'static const u32 idle_save_return=0x{save+4:X}u, idle_yield_return=0x{pc+32:X}u;\n'
        + loading + 'static const IdlePoller idle_pollers[]={\n' + ',\n'.join(rows) + '\n};\n')


def bind(directory, dol, build, symbols, resident=()):
    try:
        pc, data = describe(dol, build, symbols)
        if resident:
            ranges = ','.join(initializer([integer(a), integer(n)]) for a, n in resident)
            data += f'static const GcnDiscSpan resident_spans[]={{ {ranges} }};\n'
            data += '#define GCNLLR_RESIDENT_FILES 1\n'
        marker = f'static void dr_native_body_{pc:08X}(DrNativeCpu* cpu, u8* mem) {{\n'
        for shard in directory.glob('native_[0-9]*.c'):
            src = shard.read_text(encoding='utf-8')
            if marker not in src:
                continue
            hook = ('    if (!cpu->continue_pc) {\n'
                    '        extern void dr_native_idle_poll(DrNativeCpu*);\n'
                    '        dr_native_idle_poll(cpu);\n'
                    '        if (cpu->resume) return;\n'
                    '    }\n')
            shard.write_text(src.replace(marker, marker + hook, 1), encoding='utf-8', newline='\n')
            (directory/'idle_pollers.inc').write_text(data, encoding='ascii', newline='\n')
            return 'set(DR_NATIVE_IDLE_DATA "${CMAKE_CURRENT_LIST_DIR}/dol/idle_pollers.inc")\n'
        raise ValueError("no native OSYieldThread entry")
    except (KeyError, TypeError, ValueError, struct.error) as exc:
        print(f'[idle-pollers] disabled: {exc}', file=sys.stderr)
        return 'set(DR_NATIVE_IDLE_MISMATCH ON)\n'
