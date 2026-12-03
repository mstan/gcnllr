# SPDX-License-Identifier: MIT
"""Optional title-owned firmware hooks, selected explicitly by the build manifest."""
import json,sys
from pathlib import Path

_root=None

def configure(title):
    global _root
    if _root is not None:
        sys.path.remove(str(_root/'hooks'))
        for name,module in list(sys.modules.items()):
            location=getattr(module,'__file__',None)
            if location and Path(location).resolve().is_relative_to(_root/'hooks'):
                del sys.modules[name]
    _root=None
    title=Path(title).resolve(strict=True)
    value=json.loads(title.read_text(encoding='utf-8')).get('build',{}).get('firmware_providers')
    if value is None:return
    relative=Path(value)
    root=(title.parent/relative).resolve(strict=True)
    if relative.is_absolute() or not root.is_relative_to(title.parent) or not (root/'hooks').is_dir():
        raise ValueError('Firmware providers must belong to the title repository')
    _root=root
    sys.path.insert(0,str(root/'hooks'))

def root(required=True):
    if _root is None and required:raise ValueError('The selected firmware services require title-owned providers')
    return _root

def source(relative):
    return root()/relative

def inputs():
    if _root is None:return []
    return [path for directory in ('hooks','src/cpu','src/firmware_services')
            for path in (_root/directory).glob('*') if path.is_file() and path.suffix in ('.py','.c','.h','.inc')]
