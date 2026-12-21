# SPDX-License-Identifier: MIT
"""Build-only observation of an SDK REL loaded by the title at boot."""
import hashlib
from pathlib import Path
import re
import struct
import tempfile

from common import environment, run
from rel_format import executable_sections


def include_cached(work, spec, modules):
    if (not all(re.fullmatch(r'[A-Za-z0-9_]+\.rel', spec[key]) for key in ('name', 'object'))
            or not re.fullmatch(r'[a-f0-9]{40}', spec['sha1'])
            or not re.fullmatch(r'0x8[0-9a-fA-F]{7}', spec['entry'])
            or type(spec['id']) is not int or not 0 < spec['id'] <= 0xffffffff
            or spec['name'] in modules):
        raise ValueError('Invalid boot-loaded REL declaration')
    path = work / 'retail-rels' / spec['name']
    if path.exists():
        data = path.read_bytes()
        validate(data, spec)
        if any(struct.unpack_from('>I', row)[0] == spec['id'] for row in modules.values()):
            raise ValueError('Duplicate boot REL id')
        modules[spec['name']] = data
        return True
    return False


def validate(data, spec):
    actual = hashlib.sha1(data).hexdigest()
    if actual != spec['sha1']:
        raise ValueError(f'Boot REL differs at SDK link: {len(data)} bytes, SHA-1 {actual}')
    module, sections = executable_sections(data, function_native=True)
    if module != spec['id'] or not sections:
        raise ValueError('Unexpected boot REL header')


def instrument(directory, spec):
    """Only the temporary producer has this entry. The final build omits it."""
    entry = f"static void dr_native_body_{int(spec['entry'], 0):08X}(DrNativeCpu* cpu, u8* mem) {{\n"
    matches = [path for path in directory.glob('native_[0-9]*.c') if entry in path.read_text(encoding='utf-8')]
    if len(matches) != 1:
        raise ValueError('Expected a unique SDK link entry for the boot module')
    path, = matches
    text = path.read_text(encoding='utf-8')
    helper = Path(__file__).with_name('boot_rel.inc').read_text(encoding='utf-8')
    call = f"    if (!cpu->continue_pc) observe_boot_rel(cpu, {spec['id']}u);\n"
    path.write_text(text.replace(entry, helper + '\n' + entry + call), encoding='utf-8', newline='\n')


def observe(work, exe, disc, spec):
    # The guest does all file IO, preparation and allocation. Observe the
    # unrelocated object once, before the SDK rewrites it in place.
    with tempfile.TemporaryDirectory(dir=work, prefix='boot-rel-') as tmp:
        root = Path(tmp)
        run([exe, '--play', '--disc', disc.resolve(), '--graphics', root, root / 'cache',
             '--hidden', '--mute', '--unpaced'], cwd=root, env=environment(root),
            log=work / 'logs/boot-rel.log')
        source = root / 'boot.rel'
        data = source.read_bytes()
        validate(data, spec)
        print(f"SDK link verified module {spec['id']}: {len(data)} bytes, SHA-1 {spec['sha1']}")
        source.rename(work / 'retail-rels' / spec['name'])
