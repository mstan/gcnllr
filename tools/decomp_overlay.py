# SPDX-License-Identifier: MIT
"""Pinned DTK structural annotations, independent of guest code generation.

Imports names, declared extents and compilation units, never C implementations
or original bytes. REL coordinates remain module/section-relative in the export.
"""
import hashlib
import json
from pathlib import Path
import re
import struct
from common import digest, write_json


def contained(root, relative):
    path = (root / relative).resolve(strict=True)
    if not path.is_relative_to(root.resolve()):
        raise ValueError('Annotation path escapes its checkout: ' + relative)
    return path


def build_hashes(path):
    """Read a dtk-template ``shasum -c`` list: one ``SHA1  build/VERSION/OUTPUT`` per line."""
    hashes = {}
    for number, line in enumerate(path.read_text(encoding='utf-8').splitlines(), 1):
        if not line.strip():
            continue
        match = re.fullmatch(r'([0-9a-fA-F]{40}) [ *](\S+)', line.strip())
        if not match or match[2] in hashes:
            raise ValueError(f'Unsupported build hash declaration: {path.name}:{number}')
        hashes[match[2]] = match[1].lower()
    return hashes


def config_objects(root, relative):
    """Read the DTK object's hash/symbol/split declarations, not general YAML.

    An object without a ``hash`` takes its SHA-1 from the checkout's
    ``build.sha1`` beside the config: the hash the decomp's own check step
    requires of that object's matching link output. dtk-template names the
    outputs ``build/VERSION/NAME.dol`` and ``build/VERSION/NAME/NAME.rel``
    (tools/project.py LinkStep.output), using each object's declared ``name``.
    The importer still compares the hash with the original module's bytes.
    """
    records = []
    current = None
    main_names = []
    names = {}
    for line in contained(root, relative).read_text(encoding='utf-8').splitlines():
        match = re.fullmatch(r'(?:\s*- )?object: (\S+)', line)
        if match:
            current = {'object': match[1]}
            records.append(current)
        match = re.fullmatch(r'\s*(hash|symbols|splits): (\S+)', line)
        if match and current is not None:
            current[match[1]] = match[2]
        match = re.fullmatch(r'name: (\S+)', line)
        if match:
            main_names.append(match[1])
        match = re.fullmatch(r'\s+name: (\S+)', line)
        if match and len(records) > 1:
            names.setdefault(len(records) - 1, []).append(match[1])
    if records:
        names[0] = main_names
    if any('hash' not in row for row in records):
        config = Path(relative)
        declared = build_hashes(contained(root, (config.parent / 'build.sha1').as_posix()))
        for index, row in enumerate(records):
            if 'hash' in row:
                continue
            if len(names.get(index, ())) != 1:
                raise ValueError('DTK object without a hash or one link name: ' + row['object'])
            name = names[index][0]
            output = f"build/{config.parent.name}/{name}" + (f"/{name}.rel" if index else '.dol')
            if output not in declared:
                raise ValueError('No declared build hash for DTK object: ' + row['object'])
            row['hash'] = declared[output]
            row['hash_source'] = (config.parent / 'build.sha1').as_posix()
    required = {'object', 'hash', 'symbols', 'splits'}
    if not records or any(not required <= set(row) or set(row) - required - {'hash_source'}
                          for row in records):
        raise ValueError('Incomplete DTK object identity declarations')
    return records


def splits(path):
    sections = {}
    units = []
    owner = None
    for number, line in enumerate(path.read_text(encoding='utf-8').splitlines(), 1):
        line = line.split('#', 1)[0].rstrip()
        if not line:
            continue
        header = re.fullmatch(r'([^\s].*?):(?:\s+\w+:\S+)*', line)
        if header:
            owner = header[1]
            continue
        fields = line.split()
        props = dict(re.findall(r'(\w+):([^\s]+)', line))
        if owner == 'Sections' and 'type' in props:
            sections[fields[0]] = {'kind': props['type'], 'alignment': int(props.get('align', '1'), 0)}
        elif owner and 'start' in props and 'end' in props:
            units.append({'source': owner, 'section': fields[0],
                          'start': int(props['start'], 0), 'end': int(props['end'], 0)})
        else:
            raise ValueError(f'Unsupported split declaration: {path.name}:{number}')
    if not sections:
        raise ValueError('No section declarations: ' + str(path))
    return sections, units


def binary_sections(data, declarations, rel):
    if rel:
        count, table = struct.unpack_from('>II', data, 12)
        rows = [struct.unpack_from('>II', data, table + index * 8) for index in range(count)]
        # DTK omits the reserved null and unused trailing table slots.
        active = [(index, row) for index, row in enumerate(rows) if row[1]]
        if len(declarations) != len(active):
            raise ValueError('DTK/REL section count differs')
        result = {}
        for (name, declared), (index, (offset, size)) in zip(declarations.items(), active):
            code = bool(offset & 1)
            if size and code != (declared['kind'] == 'code'):
                raise ValueError('DTK/REL executable section differs: ' + name)
            if (offset == 0) != (declared['kind'] == 'bss'):
                raise ValueError('DTK/REL BSS section differs: ' + name)
            if offset and (offset & ~3) + size > len(data):
                raise ValueError('REL section outside input')
            result[name] = {'index': index, 'start': 0, 'end': size,
                            'file_offset': offset & ~3, **declared}
        return result
    ranges = []
    for first, count, kind in ((0, 7, 'code'), (7, 11, 'data')):
        for index in range(count):
            slot = first + index
            offset, start, size = (struct.unpack_from('>I', data, base + slot * 4)[0]
                                   for base in (0, 0x48, 0x90))
            if size:
                if offset + size > len(data):
                    raise ValueError('DOL section outside input')
                ranges.append({'index': slot, 'start': start, 'end': start + size,
                               'kind': kind, 'file_offset': offset})
    start, size = struct.unpack_from('>II', data, 0xD8)
    ranges.append({'index': None, 'start': start, 'end': start + size, 'kind': 'bss'})
    return ranges


def check_extent(section, start, end, declarations, binary, rel):
    if section not in declarations or end < start:
        raise ValueError('Unknown section or reversed annotation extent: ' + section)
    kind = declarations[section]['kind']
    candidates = [binary[section]] if rel else [row for row in binary
        if row['kind'] == ('data' if kind == 'rodata' else kind)]
    if not any(row['start'] <= start <= end <= row['end'] for row in candidates):
        raise ValueError(f'Annotation outside original {section}: {start:#x}..{end:#x}')


def module_overlay(root, record, original, *, rel, extents=None):
    data = original.read_bytes()
    if hashlib.sha1(data).hexdigest() != record['hash']:
        raise ValueError('Decomp identity does not match original: ' + original.name)
    split_path = contained(root, record['splits'])
    symbol_path = contained(root, record['symbols'])
    declarations, units = splits(split_path)
    binary = binary_sections(data, declarations, rel)
    for unit in units:
        check_extent(unit['section'], unit['start'], unit['end'], declarations, binary, rel)
    symbols = []
    pending = dict(extents or {})
    pattern = re.compile(r'(.+?) = ([.\w]+):(0x[0-9a-fA-F]+);\s*//\s*(.*)')
    for line in symbol_path.read_text(encoding='utf-8').splitlines():
        match = pattern.fullmatch(line.strip())
        if not match:
            if line.strip() and not line.lstrip().startswith(('#', '//')):
                raise ValueError('Unsupported symbol declaration: ' + line[:100])
            continue
        name, section, address, attributes = match.groups()
        props = dict(re.findall(r'(\w+):([^\s]+)', attributes))
        start = int(address, 0)
        size = int(props.get('size', '0'), 0)
        if name in pending:
            begin, end = (int(value, 0) for value in pending.pop(name))
            if (props.get('type') not in ('function', 'label') or 'size' in props or start != begin
                    or declarations.get(section, {}).get('kind') != 'code'
                    or begin % 4 or end % 4 or end <= begin):
                raise ValueError('Invalid supplemental function extent: ' + name)
            if props['type'] == 'label':
                # Assembly entries can have only a DTK label. Require an
                # explicit extent wholly inside one known source unit.
                if not any(u['section'] == section and u['start'] <= begin and end <= u['end']
                           for u in units):
                    raise ValueError('Unbounded supplemental code label: ' + name)
                props['type'] = 'function'
            size = end - begin
        check_extent(section, start, start + size, declarations, binary, rel)
        owners = sorted({unit['source'] for unit in units if unit['section'] == section
                         and unit['start'] <= start < unit['end'] and start + size <= unit['end']})
        symbols.append({'name': name, 'section': section, 'start': start, 'size': size,
                        'type': props.get('type', 'unknown'), 'sources': owners})
    if pending:
        raise ValueError('Missing function for supplemental extent: ' + str(sorted(pending)))
    metadata = {record['splits']: digest(split_path), record['symbols']: digest(symbol_path)}
    if 'hash_source' in record:
        metadata[record['hash_source']] = digest(contained(root, record['hash_source']))
    return {'module': original.name, 'module_id': struct.unpack_from('>I', data)[0] if rel else 0,
            'coordinates': 'section-relative' if rel else 'absolute',
            'sha256': hashlib.sha256(data).hexdigest(), 'decomp_sha1': record['hash'],
            'decomp_sha1_source': record.get('hash_source', 'config'),
            'metadata': metadata, 'symbol_file': record['symbols'],
            'supplemental_extents': extents or {},
            'sections': declarations, 'units': units, 'symbols': symbols,
            'binary_sections': binary}


def load(profile, work, checkout):
    from native_title import checked_checkout
    from rel_format import module_filename
    checked_checkout(checkout, profile['annotation_commit'])
    if digest(work / 'main.dol') != profile['dol_sha256']:
        raise ValueError('Original DOL identity differs')
    identity = json.loads((work / 'retail-rels/identity.json').read_text())
    if identity['disc_sha256'] != profile['disc_sha256']:
        raise ValueError('Original disc provenance differs')
    objects = config_objects(checkout, profile['annotation_config'])
    retail_names = {name.casefold(): name for name in identity['modules']}
    if len(retail_names) != len(identity['modules']):
        raise ValueError('Ambiguous retail module names')
    # Some DTK objects exist only after the original loader runs. Do not
    # attach their symbols to another module or assume a runtime address.
    spec = profile['build'].get('boot_rel')
    runtime = {spec['object']: spec['sha1']} if spec and spec['name'] not in identity['modules'] else {}
    result = {}
    for index, record in enumerate(objects):
        name = record['object'].split('/')[-1]
        if index:
            if name in runtime:
                if (not re.fullmatch(r'[A-Za-z0-9_]+\.rel', name) or
                        name.casefold() in retail_names or runtime.pop(name) != record['hash']):
                    raise ValueError('Ambiguous or changed runtime REL: ' + name)
                continue
            name = spec['name'] if spec and name == spec['object'] else module_filename(name, profile['build'])
            name = retail_names.get(name.casefold(), name)
        if name in result or not re.fullmatch(r'[A-Za-z0-9_]+\.(dol|rel)', name):
            raise ValueError('Invalid or duplicate decomp module: ' + name)
        original = work / ('retail-rels/' + name if index else 'main.dol')
        if index and digest(original) != identity['modules'].get(name):
            raise ValueError('Original REL identity differs: ' + name)
        result[name] = module_overlay(checkout, record, original, rel=bool(index),
                                      extents=profile.get('annotation_extents', {}).get(name))
    if set(profile.get('annotation_extents', {})) - result.keys():
        raise ValueError('Supplemental extent names an unknown module')
    if runtime or set(result) != {'main.dol', *identity['modules']}:
        raise ValueError('Decomp and retail module inventories differ')
    return result


def compiler_symbols(checkout, module, output):
    """Add reviewed missing extents in the build tree, leaving DTK untouched."""
    source = contained(checkout, module['symbol_file'])
    if not module['supplemental_extents']:
        return source
    lines = source.read_text(encoding='utf-8').splitlines()
    for name, (begin, end) in module['supplemental_extents'].items():
        indices = [i for i, line in enumerate(lines) if line.strip().startswith(name + ' = ')]
        if len(indices) != 1:
            raise ValueError('Ambiguous supplemental function extent: ' + name)
        line = re.sub(r'\btype:label\b', 'type:function', lines[indices[0]])
        lines[indices[0]] = line + f' size:0x{int(end, 0) - int(begin, 0):X}'
    path = output / (module['module'] + '.symbols.txt')
    path.write_text('\n'.join(lines) + '\n', encoding='utf-8')
    return path


def export(profile, modules, output):
    for name, module in modules.items():
        write_json(output / (name + '.json'), module)
    summary = {'schema': 1, 'repository': profile['annotation_repository'],
               'commit': profile['annotation_commit'], 'disc_sha256': profile['disc_sha256'],
               'authority': 'Structural metadata only; C implementation matching is not asserted.',
               'modules': {name: {'symbols': len(row['symbols']), 'source_ranges': len(row['units']),
                                  'sha256': row['sha256']} for name, row in modules.items()}}
    write_json(output / 'index.json', summary)
    return output / 'index.json'


def annotate(directory, module, canonical=None):
    """Overlay readable provenance on generated native bodies, not instructions."""
    symbols = {}
    for symbol in module['symbols']:
        if symbol['type'] not in ('function', 'label'):
            continue
        address = symbol['start']
        if canonical is not None:
            section = module['binary_sections'][symbol['section']]
            if section['kind'] != 'code':
                continue
            address += canonical + section['file_offset']
        symbols.setdefault(address, []).append(symbol)
    pattern = re.compile(r'^static void dr_native_body_([A-F0-9]{8})\(DrNativeCpu\* cpu, u8\* mem\) \{', re.M)
    count = 0
    for path in directory.glob('native_*.c'):
        text = path.read_text(encoding='utf-8')
        def insert(match):
            nonlocal count
            rows = symbols.get(int(match[1], 16), [])
            if not rows:
                return match[0]
            count += 1
            comments = []
            for row in rows:
                # JSON escapes line breaks; comment terminators remain inert.
                description = json.dumps({'module': module['module'], **row}, ensure_ascii=True).replace('*/', '* /')
                comments.append('/* decomp-overlay ' + description + ' */\n')
            return ''.join(comments) + match[0]
        revised = pattern.sub(insert, text)
        if revised != text:
            path.write_text(revised, encoding='utf-8', newline='\n')
    write_json(directory / 'decomp-overlay.json', {**module, 'annotated_bodies': count})
    return count
