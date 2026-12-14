# SPDX-License-Identifier: MIT
"""Title hooks run only for true calls, never on a call-return continuation."""
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
from native_hook_codegen import wrap_bodies  # noqa: E402

BODY = '''#include <stdbool.h>
#include <stdint.h>
typedef uint8_t u8; typedef uint32_t u32;
typedef struct { u32 continue_pc; u32 gpr[32]; } DrNativeCpu;
static void dr_native_body_80001000(DrNativeCpu* cpu, u8* mem) {
    (void)mem;
    u32 r3 = cpu->gpr[3];
    if (cpu->continue_pc) {
    const u32 start = cpu->continue_pc;
    cpu->continue_pc = 0;
    switch (start) {
    case 0x80001010u: goto loc_80001010;
    default: for(;;){}
    }
    }
    cpu->gpr[4] = r3 + 1;
    if (r3 == 7) return;
loc_80001010:
    cpu->gpr[5] = 9;
    return;
}
'''

HARNESS = '''
#include <stdio.h>
int entries, exits; u32 seen;
void hook_enter(DrNativeCpu* cpu, u32* token) { ++entries; *token = cpu->gpr[3]; }
void hook_leave(u32 token) { ++exits; seen = token; }
int main(void) {
    DrNativeCpu cpu = {0};
    cpu.gpr[3] = 5;
    dr_native_body_80001000(&cpu, 0);
    if (entries != 1 || exits != 1 || seen != 5 || cpu.gpr[4] != 6 || cpu.gpr[5] != 9) return 1;
    cpu.gpr[3] = 7; cpu.gpr[5] = 0;
    dr_native_body_80001000(&cpu, 0);   /* conditional early return */
    if (entries != 2 || exits != 2 || seen != 7 || cpu.gpr[5] != 0) return 2;
    cpu.gpr[3] = 0xDEAD; cpu.gpr[5] = 0; cpu.continue_pc = 0x80001010u;
    dr_native_body_80001000(&cpu, 0);   /* continuation: no hooks, body resumes */
    if (entries != 2 || exits != 2 || cpu.gpr[5] != 9 || cpu.continue_pc != 0) return 3;
    puts("hooks ran for true calls only");
    return 0;
}
'''

ENTRY = '''    extern void hook_enter(DrNativeCpu*,u32*);
    extern void hook_leave(u32);
    u32 token;
    hook_enter(cpu,&token);'''


class HookContinuation(unittest.TestCase):
    def test_continuation_skips_entry_and_exit(self):
        compiler = shutil.which('gcc') or shutil.which('clang') or shutil.which('cc')
        if not compiler:
            self.skipTest('no C compiler')
        with tempfile.TemporaryDirectory() as temp:
            work = Path(temp)
            (work / 'native_0000.c').write_text(BODY, encoding='utf-8', newline='\n')
            wrap_bodies(work, {'0x80001000': (ENTRY, 'hook_leave(token);')})
            wrapped = (work / 'native_0000.c').read_text(encoding='utf-8')
            self.assertIn('dr_hook_live', wrapped)
            source = work / 'test.c'
            source.write_text(wrapped + HARNESS, encoding='utf-8', newline='\n')
            program = work / ('test.exe' if sys.platform == 'win32' else 'test')
            subprocess.run([compiler, '-std=c11', '-Wall', '-Werror', '-Wno-unused-label',
                            str(source), '-o', str(program)], check=True, capture_output=True, text=True)
            result = subprocess.run([str(program)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_missing_exit_is_refused(self):
        with tempfile.TemporaryDirectory() as temp:
            work = Path(temp)
            (work / 'native_0000.c').write_text(
                'static void dr_native_body_80002000(DrNativeCpu* cpu, u8* mem) {\n    for(;;){}\n}\n',
                encoding='utf-8', newline='\n')
            with self.assertRaisesRegex(ValueError, 'no exit: 80002000'):
                wrap_bodies(work, {'0x80002000': ('', 'leave();')})


if __name__ == '__main__':
    unittest.main()
