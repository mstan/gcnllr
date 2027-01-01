# SPDX-License-Identifier: MIT
"""Stage only the common launcher's runtime imports, never build/QA tools."""
import argparse,json,shutil,sys
from pathlib import Path
from common import read_title

ENGINE_TOOLS=('title.py','title_runtime.py','disc_import.py','common.py','shared_tools.py','workflow_support.py','device_cache.py','pipeline_cache.py','player_python.py')
CORE_TOOLS=('workflow_support.py','debug_transport.py')

def stage(engine,core,destination,*,handheld=None,compression=None):
    engine_tools = ENGINE_TOOLS + (('gba_client.py','rel_format.py') if handheld else ())
    for source,names,relative in ((engine,engine_tools,'tools'),(core,CORE_TOOLS,'third_party/lle/runtime/tools')):
        folder=destination/relative;folder.mkdir(parents=True,exist_ok=True)
        for name in names:shutil.copy2(source/'tools'/name,folder/name)
    if handheld and ('gcmb' in handheld or 'expand' in handheld or 'reader_download' in handheld or 'archive' in handheld):
        if compression is None:
            raise ValueError('Build the linked handheld program before staging the launcher')
        library = {'win32': 'recomp_compression_core.dll', 'darwin': 'librecomp_compression_core.dylib'}.get(
            sys.platform, 'librecomp_compression_core.so')
        for name in ('recomp_compression.py', library, 'recomp-compression-LICENSE.txt'):
            shutil.copy2(compression / name, destination / 'tools' / name)
    (destination/'player-runtime.json').write_text(json.dumps({'version':1})+'\n',encoding='utf-8',newline='\n')

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('engine','core','destination'):parser.add_argument('--'+name,type=Path,required=True)
    parser.add_argument('--title',type=Path)
    parser.add_argument('--compression',type=Path)
    args=parser.parse_args()
    profile=read_title(args.title) if args.title else {}
    stage(args.engine,args.core,args.destination,handheld=profile.get('build',{}).get('gba_link'),compression=args.compression)
