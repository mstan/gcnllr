# SPDX-License-Identifier: MIT
"""Import shared tool implementations from the engine's pinned runtime core."""
import importlib.util
import os
from pathlib import Path
import sys

_engine=Path(__file__).resolve().parents[1]
_source=None if (_engine/'player-runtime.json').is_file() else os.environ.get('GCNLLR_CORE_SOURCE_DIR')
ROOT=Path(_source or _engine/'third_party/lle/runtime')/'tools'
def export(namespace,name):
    path=ROOT/(name+'.py')
    if not path.is_file():raise RuntimeError('Initialize the pinned gc-wii-core tools')
    identity='_gc_wii_'+name
    module=sys.modules.get(identity)
    if module is None:
        spec=importlib.util.spec_from_file_location(identity,path)
        module=importlib.util.module_from_spec(spec)
        sys.modules[identity]=module
        sys.path.insert(0,str(ROOT))
        try:spec.loader.exec_module(module)
        finally:sys.path.pop(0)
    namespace.update({key:value for key,value in vars(module).items() if not key.startswith('__')})
