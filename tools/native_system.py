# SPDX-License-Identifier: MIT
"""Resolve supported privileged/cache instructions during native generation."""
from __future__ import annotations
import re

FALLBACK = re.compile(r'(?P<indent>^[ \t]*)ppc_fallback_instruction\(ctx, '
                      r'0x(?P<raw>[0-9A-Fa-f]{8})u, 0x(?P<pc>[0-9A-Fa-f]{8})u\);\n'
                      r'(?P=indent)return;', re.MULTILINE)


def resolve_system_calls(source: str) -> tuple[str, dict[str, int]]:
    counts: dict[str, int] = {}
    def replace(match: re.Match) -> str:
        raw, pc = int(match['raw'], 16), int(match['pc'], 16)
        if raw >> 26 != 31:
            return match[0]
        xo = (raw >> 1) & 1023
        register = (raw >> 21) & 31
        spr = ((raw >> 16) & 31) | ((raw >> 6) & 992)
        cia = f'0x{pc:08X}u'
        if xo == 339:
            operation = 'mfspr'
            call = f'ctx->gpr[{register}] = ppc_mfspr(ctx, {spr}u, {cia});'
        elif xo == 467:
            operation = 'mtspr'
            call = f'ppc_mtspr(ctx, {spr}u, ctx->gpr[{register}], {cia});'
        elif xo in (54, 86, 470, 982):
            operation = {54: 'PPC_CACHE_DCBST', 86: 'PPC_CACHE_DCBF',
                         470: 'PPC_CACHE_DCBI', 982: 'PPC_CACHE_ICBI'}[xo]
            ra, rb = (raw >> 16) & 31, (raw >> 11) & 31
            address = f'(ctx->gpr[{ra}] + ctx->gpr[{rb}])' if ra else f'ctx->gpr[{rb}]'
            call = f'ppc_cache_control(ctx, {operation}, {address}, {cia});'
        else:
            return match[0]
        counts[operation] = counts.get(operation, 0) + 1
        # Keep the compiler's block exit/precharge boundary. The next opcode
        # is entered through its own compiled label, never a runtime decoder.
        indent = match['indent']
        return (indent + call + '\n' + indent + 'if (ctx->exception) return;\n' +
                indent + f'ctx->pc = 0x{(pc + 4) & 0xFFFFFFFF:08X}u;\n' + indent + 'return;')
    source=FALLBACK.sub(replace, source)
    # The GC host's external_user_data begins with its native retirement
    # counter (asserted in machine.c). It survives native module CPU views.
    # Insert after the instruction guard/budget check and before its body.
    source=re.sub(r'(^[ \t]*// [0-9A-Fa-f]{8}:[^\n]*\n)(?![ \t]*/\* native-retired \*/)',
        r'\1    /* native-retired */ if(ctx->external_user_data)++*(u64*)ctx->external_user_data;\n',source,flags=re.MULTILINE)
    return source, counts
