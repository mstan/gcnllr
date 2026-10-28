# SPDX-License-Identifier: MIT
"""Execute the real generated caller under the guest-chunk hook macro."""
from pathlib import Path
import os,shutil,subprocess,sys,tempfile,unittest
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'tools'))
from firmware_module import caller_source


class LocalFirmwareCaller(unittest.TestCase):
    def test_local_and_host_provider_execute_once_without_hook_recursion(self):
        compiler=Path('C:/msys64/mingw64/bin/gcc.exe') if os.name=='nt' else Path(shutil.which('cc') or '/missing')
        if not compiler.is_file():self.skipTest('Native C compiler unavailable')
        source='''#include <stdbool.h>
#include <stdint.h>
typedef uint32_t u32;typedef struct {int value;} CPUState;
static CPUState bw_guest_cpu;
static int calls,drains;
static void bw_gather_pipe_drain(void){++drains;}
bool gcn_firmware_services_call(CPUState* cpu,u32 address) {
    ++calls;return cpu==&bw_guest_cpu && address==123u;
}
static bool (*caller)(CPUState*,u32)=gcn_firmware_services_call;
/* Exactly the alias injected into generated guest chunks. */
#define gcn_firmware_services_call gcn_ipl_module_caller
'''+caller_source()+'''
int main(void) {
    if(!gcn_ipl_module_caller(&bw_guest_cpu,123u) || calls!=1 || drains!=1)return 1;
#if GCNLLR_LOCAL_FIRMWARE_SERVICES
    CPUState other={0};
    if(gcn_ipl_module_caller(&other,123u) || calls!=1 || drains!=1)return 2;
#endif
    return 0;
}
'''
        with tempfile.TemporaryDirectory(prefix='gcnllr-local-caller-') as temp:
            folder=Path(temp);cfile=folder/'case.c';cfile.write_text(source,encoding='utf-8')
            env=dict(os.environ);env['PATH']=str(compiler.parent)+os.pathsep+env.get('PATH','')
            for local in (0,1):
                with self.subTest(local=local):
                    binary=folder/('case-'+str(local)+('.exe' if os.name=='nt' else ''))
                    subprocess.run([str(compiler),'-std=c11','-O2','-DGCNLLR_LOCAL_FIRMWARE_SERVICES='+str(local),str(cfile),'-o',str(binary)],env=env,check=True,capture_output=True)
                    subprocess.run([str(binary)],env=env,check=True,capture_output=True,timeout=3)


if __name__=='__main__':unittest.main()
