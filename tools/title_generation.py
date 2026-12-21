# SPDX-License-Identifier: MIT
"""Engine-owned original-disc preparation and native-function generation."""
import hashlib,importlib.util,json,os,re,struct,subprocess,sys
from pathlib import Path
from common import digest,write_json
import workflow_support as workflow
from title_runtime import lock_file
ROOT=None
PROFILE=None

def configure(title):
    global ROOT,PROFILE
    path=Path(title).resolve(strict=True);ROOT=path.parent
    PROFILE=json.loads(path.read_text(encoding='utf-8'))

def file_table(image, header, disc_size):
    fst_start, fst_size = struct.unpack_from(">II", header, 0x424)
    if not (0 < fst_size <= 1 << 20 and 0x440 <= fst_start <= disc_size - fst_size):
        raise ValueError("Invalid GameCube file table")
    image.seek(fst_start)
    table = image.read(fst_size)
    if len(table) != fst_size or len(table) < 12:
        raise ValueError("Incomplete GameCube file table")
    count = struct.unpack_from(">I", table, 8)[0]
    if not 1 <= count <= len(table) // 12:
        raise ValueError("Invalid GameCube file count")
    return fst_start, table, count


def resident_files(image, prepared):
    """Produce offsets only. The player supplies the bytes at mount time."""
    phase = PROFILE.get('build', {}).get('idle_sdk', {}).get('loading', {})
    roots = phase.get('resident_roots', [])
    if not roots:
        return []
    if not isinstance(roots, list) or any(not re.fullmatch(r'[A-Za-z0-9_-]+', s) for s in roots):
        raise ValueError("Resident roots must be top-level disc directories")
    total = prepared['disc']['size']
    _, table, count = file_table(image, prepared['header'], total)
    names = table[count * 12:]
    found, spans = set(), []
    index = 1
    while index < count:
        flags, parent, end = struct.unpack_from('>III', table, index * 12)
        if not flags >> 24:
            index += 1
            continue
        if parent or not index < end <= count:
            raise ValueError('Invalid root directory in disc table')
        start = flags & 0xffffff
        name = names[start:names.index(b'\0', start)].decode('ascii', 'replace')
        if name in roots:
            found.add(name)
            for child in range(index + 1, end):
                kind, offset, size = struct.unpack_from('>III', table, child * 12)
                if kind >> 24 or not size:
                    continue
                # DVDMgr rounds the transfer length to a cache line.
                stop = offset + ((size + 31) & ~31)
                if offset < 0x440 or offset + size > total:
                    raise ValueError('Invalid resident file extent')
                spans.append((offset, min(stop, total)))
        index = end
    if found != set(roots) or not spans:
        raise ValueError("Missing resident directory or no files")
    ranges = []
    for begin, end in sorted(spans):
        if ranges and begin <= ranges[-1][1]:
            ranges[-1][1] = max(end, ranges[-1][1])
        else:
            ranges.append([begin, end])
    if len(ranges) > 4096 or sum(end - begin for begin, end in ranges) > 512 << 20:
        raise ValueError('Resident disc plan exceeds the supported budget')
    return [[begin, end - begin] for begin, end in ranges]


def disc_content(image, prepared):
    """Derive the trusted layout only from the SHA-256 verified build input."""
    from disc_import import content_digest
    total = prepared["disc"]["size"]
    header = prepared["header"]
    dol = struct.unpack_from(">I", header, 0x420)[0]
    fst, table, count = file_table(image, header, total)
    spans = [(0, 0x2440 + len(prepared["apploader"])),
             (dol, dol + len(prepared["dol"])), (fst, fst + len(table))]
    for index in range(1, count):
        flags, offset, size = struct.unpack_from(">III", table, 12 * index)
        if not flags >> 24 and size:
            if offset + size > total:
                raise ValueError("GameCube file outside the disc")
            spans.append((offset, offset + size))
    ranges = []
    for start, end in sorted(spans):
        if ranges and start <= ranges[-1][1]:
            ranges[-1][1] = max(ranges[-1][1], end)
        else:
            ranges.append([start, end])
    return {"original": prepared["disc"]["sha256"], "ranges": ranges,
            "sha256": content_digest(image, ranges)}


def retail_rels(image, header: bytes,disc_size:int, *, work=None) -> dict[str, bytes]:
    from rel_format import archive_files, decompress, executable_sections, fsys_rels, module_filename, u8_rels

    _, table, count = file_table(image, header, disc_size)
    names = table[12 * count:]
    modules = {}
    ids = set()
    archives=set(PROFILE.get('build',{}).get('rel_archives',[]))
    if any(not isinstance(name,str) or not re.fullmatch(r'[A-Za-z0-9_]+\.(arc|fsys|bin)',name) for name in archives):
        raise ValueError('REL archives must be declared disc filenames')
    found_archives=set()
    # Some discs carry multiple builds of one module. The title identifies
    # the variants the retail loader leaves unused and their active sibling.
    build=PROFILE.get('build',{})
    # The extension alone does not identify an SDK module. Keep other
    # formats in the mounted disc and its content digest, outside SDK AOT.
    non_sdk = build.get('non_sdk_rel_files', {})
    if not isinstance(non_sdk, dict) or any(
            not re.fullmatch(r'[A-Za-z0-9_]+\.rel', name) or
            not isinstance(sha, str) or not re.fullmatch(r'[0-9a-f]{64}', sha)
            for name, sha in non_sdk.items()):
        raise ValueError('Expected non-SDK REL filenames and SHA-256 digests')
    seen_non_sdk = set()
    variants=build.get('rel_alternates',{})
    if not isinstance(variants,dict) or any(not isinstance(name,str) or
            not re.fullmatch(r'[A-Za-z0-9_]+\.rel',name)
            for pair in variants.items() for name in pair):
        raise ValueError('Invalid alternate REL mapping')
    alternate_ids={}
    def add(name,payload):
        if not re.fullmatch(r'[A-Za-z0-9_]+\.rel',name):
            raise ValueError('Invalid archived REL filename')
        payload=decompress(payload, work=work)
        if name in variants:
            if len(payload)<4 or name in alternate_ids:
                raise ValueError('Invalid or duplicate alternate REL: '+name)
            alternate_ids[name]=struct.unpack_from('>I',payload)[0]
            return
        if name in modules:
            if modules[name]!=payload:raise ValueError('Conflicting retail REL: '+name)
            return
        module_id,sections=executable_sections(payload,function_native=build.get('recipe')=='function-native')
        if not sections or module_id in ids:
            raise ValueError('Invalid executable REL catalog entry: '+name)
        ids.add(module_id)
        modules[name]=payload
    for index in range(1, count):
        flags, offset, size = struct.unpack_from(">III", table, 12 * index)
        name_start = flags & 0xffffff
        name_end = names.find(b"\0", name_start)
        if name_end < 0:
            raise ValueError("Invalid GameCube filename")
        name = names[name_start:name_end].decode("ascii")
        if flags >> 24 or not (name.endswith(".rel") or name in archives):
            continue
        if name.endswith('.rel'):
            name = module_filename(name, build)
        limit=(128<<20 if name.endswith('.bin') else 32<<20) if name in archives else 1<<20
        if (not re.fullmatch(r"[A-Za-z0-9_]+\.(rel|arc|fsys|bin)", name) or
                not 0 < size <= limit or not 0x440 <= offset <= disc_size - size):
            raise ValueError(f"Invalid REL file table entry: {name}")
        image.seek(offset)
        payload = image.read(size)
        if len(payload) != size:
            raise ValueError(f"Incomplete retail REL: {name}")
        if name in non_sdk:
            if name in seen_non_sdk or hashlib.sha256(payload).hexdigest() != non_sdk[name]:
                raise ValueError('Duplicate or changed non-SDK REL: ' + name)
            seen_non_sdk.add(name)
            continue
        try:
            if name in archives:
                if name in found_archives:raise ValueError('Ambiguous REL archive: '+name)
                found_archives.add(name)
                reader = {'.fsys': fsys_rels, '.bin': u8_rels, '.arc': archive_files}[Path(name).suffix]
                for member,data in reader(payload, work=work):
                    if member.endswith('.rel'):add(member,data)
            else:add(name,payload)
        except ValueError as error:
            raise ValueError(f"Invalid retail REL {name}: {error}") from error
    if found_archives!=archives:raise ValueError('Missing declared retail REL archive')
    if seen_non_sdk != non_sdk.keys():
        raise ValueError('Missing declared non-SDK REL file')
    for alternate,active in variants.items():
        if active not in modules or alternate_ids.get(alternate)!=struct.unpack_from('>I',modules[active])[0]:
            raise ValueError('Missing or mismatched alternate REL: '+alternate)
    if PROFILE.get("rel_count") is not None and ids != set(range(1, PROFILE["rel_count"] + 1)):
        raise ValueError("Expected the complete original REL module inventory")
    return modules


def prepare_handheld(image, header, total, spec, work):
    if 'gcmb' in spec or 'expand' in spec or 'reader_download' in spec or 'archive' in spec:
        from prepare_decoder import prepare_decoder
        prepare_decoder(work)
    from gba_client import read_client, program_image
    client = read_client(image, header, total, spec)
    path = work / "gba" / "client.bin"
    path.parent.mkdir(parents=True, exist_ok=True)
    if path.exists():
        if digest(path) != spec["sha256"]:
            raise ValueError("Existing handheld program differs from the declared disc")
    else:
        with path.open("xb") as out:
            out.write(client)
    disc = image
    image = program_image(client, spec, disc, header, total)
    base = 0x08000000 if spec.get("cartridge") else 0x02000000
    rows = []
    entries = dict(spec.get("entries", {}))
    # Some cartridges keep tagged Thumb callbacks in remote descriptor
    # tables, outside the contiguous program and literal pools.
    for start, stop in spec.get('thumb_callbacks', []):
        first, last = int(start,0)-base, int(stop,0)-base
        if first % 4 or last % 4 or not 0 <= first < last <= len(image):
            raise ValueError("Invalid handheld callback table")
        for (pointer,) in struct.iter_unpack("<I",image[first:last]):
            if pointer & 3 == 1 and base <= pointer-1 < int(spec['code_end'],0):
                entries.setdefault(hex(pointer-1), 'thumb')
    for address, mode in entries.items():
        pc = int(address, 0)
        if (mode not in ('arm', 'thumb') or pc % (4 if mode == 'arm' else 2)
                or not base <= pc < base+len(image)):
            raise ValueError("Invalid multiboot execution entry")
        rows.append(f"0x{pc:08x}\t{mode}\tentry_{pc:08x}\n")
    outputs = [('program.bin', image), ('entries.tsv', ''.join(rows).encode())]
    if spec.get('cartridge'):
        end = int(spec['code_end'], 0)
        if not base < end <= base + len(image):
            raise ValueError("Invalid linked cartridge code extent")
        config = (f"[program]\nload_address = {base}\nsize = {len(image)}\nentry_pc = {base}\n"
                  f"aot_scan_start = {base}\naot_scan_end = {end}\n"
                  f'[identity]\nsha1 = "{hashlib.sha1(image).hexdigest()}"\n')
        if 'reader_download' in spec:
            runtime, size = 0x02000000, len(image) - len(client)
            config += (f'[[code_copy]]\nruntime_start = {runtime}\nsource_start = {base+len(client)}\n'
                       f'size = {size}\n[[extra_func]]\naddr = {runtime}\nmode = "arm"\n')
            for offset in spec['reader_download']['thumb_entries']:
                pc = int(offset, 0)
                if pc % 2 or not 0 < pc < size:
                    raise ValueError("Invalid reader download entry")
                config += f'[[extra_func]]\naddr = {runtime+pc}\nmode = "thumb"\n'
        # Different ARM modules occupy the same physical IWRAM at different
        # times. Discover each in its own 32 KiB mirror. The existing native
        # RAM templates relocate to the actual PC and check live bytes.
        for index, (start, stop) in enumerate(spec.get('iwram_arm_overlays', [])):
            first, last = int(start,0), int(stop,0)
            if (not base <= first < last <= base+len(image) or first%4 or last%4
                    or last-first > 0x8000 or index >= 512):
                raise ValueError("Invalid handheld IWRAM overlay")
            runtime = 0x03000000 + 0x8000*index
            config += (f'[[code_copy]]\nruntime_start = {runtime}\nsource_start = {first}\n'
                       f'size = {last-first}\n[[extra_func]]\naddr = {runtime}\nmode = "arm"\n')
            # An overlay's absolute pointers address physical IWRAM even when
            # the compiler discovers it in a mirror. Include APCS entries and
            # indirect targets (notably switch tables) in that same mirror.
            words = [word for word, in struct.iter_unpack('<I', image[first-base:last-base])]
            offsets = {4*i for i, word in enumerate(words) if word == 0xe1a0c00d}
            for word in words:
                offset = word - 0x03000000
                if 0 <= offset < last-first and offset % 4 == 0 and words[offset//4] >> 28 == 14:
                    offsets.add(offset)
            for offset in sorted(offsets - {0}):
                config += f'[[extra_func]]\naddr = {runtime+offset}\nmode = "arm"\n'
        outputs.append(('cartridge.toml', config.encode()))
    if 'gcmb' in spec:
        from gba_client import game_image, gcmb_image, secondary_download
        if 'secondary' in spec['gcmb']:
            alt = secondary_download(disc, header, total, spec, len(image))
        else:
            alt, _, variant = game_image(os.environ.get('GCNLLR_GBA_ROM', ''), spec['gcmb'])
            if not variant.get('client_offset'):
                raise ValueError("Set GCNLLR_GBA_ROM to an original GBA game with the alternate link client.")
            alt = gcmb_image(alt, spec['gcmb'], variant['client_offset'])
        # Link clients install IRQ handlers and frame callbacks indirectly.
        def seeds(body):
            targets = {0x020000c0: 'arm', 0x02000104: 'arm'}
            for addr, in struct.iter_unpack('<I', body):
                if addr & 1 and 0x02000100 <= addr < 0x02000000+len(body):
                    targets[addr-1] = 'thumb'
            return ''.join(f'0x{pc:08x}\t{mode}\tentry_{pc:08x}\n'
                           for pc,mode in sorted(targets.items())).encode()
        outputs = [('program.bin', image), ('entries.tsv', seeds(image)),
                   ('alternate.bin', alt), ('alternate.tsv', seeds(alt))]
    for name, content in outputs:
        target = path.with_name(name)
        if not target.exists() or target.read_bytes() != content:
            target.write_bytes(content)
    return path


def prepare(disc: Path, work: Path, *, include_rels: bool = False) -> Path:
    prepared = workflow.read_original_disc(disc, PROFILE)
    with disc.open('rb') as image:
        modules = retail_rels(image, prepared['header'],prepared['disc']['size'], work=work) if include_rels else {}
        boot_rel = PROFILE.get('build', {}).get('boot_rel')
        if include_rels and boot_rel:
            from boot_rel import include_cached
            include_cached(work, boot_rel, modules)
        if include_rels:
            content = disc_content(image, prepared)
            resident = resident_files(image, prepared)
        spec = PROFILE.get("build", {}).get("gba_link")
        if spec is not None:
            prepare_handheld(image, prepared["header"], prepared["disc"]["size"], spec, work)
    work.mkdir(parents=True, exist_ok=True)
    rel_root = work / 'retail-rels'
    if include_rels:
        rel_root.mkdir(exist_ok=True)
        for name, data in modules.items():
            path = rel_root / name
            if path.exists() and path.read_bytes() != data:
                raise FileExistsError(f'Choose a fresh work root. Existing input differs: {path}')
    workflow.write_original_regions(prepared, work)
    if include_rels:
        for name, data in modules.items():
            path = rel_root / name
            if not path.exists():
                with path.open('xb') as output:
                    output.write(data)
    if include_rels:
        from common import write_json
        write_json(rel_root / "identity.json", {
            "disc_sha256": PROFILE["disc_sha256"],
            "disc_content": content,
            "resident": resident,
            "modules": {name: hashlib.sha256(data).hexdigest() for name, data in modules.items()},
        })
    return work / "main.dol"



def module_symbols(config, stem, build):
    roots = build.get('rel_symbol_roots', ['rels'])
    if not isinstance(roots, list) or not roots:
        raise ValueError('Expected REL symbol directories')
    matches = []
    for root in roots:
        path = (config / root / stem / 'symbols.txt').resolve()
        if not path.is_relative_to(config.resolve()):
            raise ValueError('REL symbols outside the annotation directory')
        if path.is_file():
            matches.append(path)
    if len(matches) != 1:
        raise ValueError('Expected one symbol map for ' + stem)
    return matches[0]


def native_functions(work,compiler,annotations,**options):
    from native_hook_codegen import source_hooks
    from native_title import checked_checkout
    dol=work/'main.dol'
    if digest(dol)!=PROFILE['dol_sha256']:raise ValueError('Original DOL changed')
    rel_root=work/'retail-rels';rels=json.loads((rel_root/'identity.json').read_text())
    modules=rels['modules']
    if rels['disc_sha256']!=PROFILE['disc_sha256']:raise ValueError('Original REL identity changed')
    for name,checksum in modules.items():
        if not re.fullmatch(r'[A-Za-z0-9_]+\.rel',name) or digest(rel_root/name)!=checksum:raise ValueError('Original REL changed')
    if annotations is not None:
        checked_checkout(annotations,PROFILE['annotation_commit'])
        config=annotations/Path(PROFILE['annotation_config']).parent
        symbols=config/'symbols.txt'
    else:
        if PROFILE.get('annotation_overlay'):raise ValueError('annotation_overlay needs a decompilation checkout')
        if modules:raise ValueError('Function discovery covers the DOL only; a title with RELs needs a decompilation symbol map')
        # The compiler recovers function extents, switch tables and register
        # save helpers from the original DOL. The map depends only on the DOL
        # and the compiler, both already in the generation identity below.
        config=None
        symbols=work/'function-discovery'/(digest(compiler)[:16]+'-'+PROFILE['dol_sha256'][:16]+'.txt')
        if not symbols.exists():
            symbols.parent.mkdir(parents=True,exist_ok=True)
            pending=symbols.with_suffix('.pending')
            subprocess.run([str(compiler),'discover-functions',str(dol),str(pending)],check=True)
            pending.replace(symbols)
    build=PROFILE['build'];hook_path=ROOT/build['hooks'] if build.get('hooks') else None
    boot_rel = build.get('boot_rel')
    preparing = boot_rel and boot_rel['name'] not in modules
    overlay=None
    if PROFILE.get('annotation_overlay'):
        from decomp_overlay import compiler_symbols,load
        overlay=load(PROFILE,work,annotations)
    hooks=None
    if hook_path is not None:
        if not hook_path.resolve().is_relative_to(ROOT):raise ValueError('Hook source escapes the title')
        spec=importlib.util.spec_from_file_location('gcn_title_hooks',hook_path)
        hooks=importlib.util.module_from_spec(spec);spec.loader.exec_module(hooks)
    # Host build selections and launcher presentation data never reach
    # generated guest code; changing them must not regenerate it. Hooks see
    # the same reduced profile, so the identity covers everything they read.
    title={key:value for key,value in PROFILE.items() if key!='application'}
    title['build']={key:value for key,value in build.items() if key!='selections'}
    identity={'title':title,'compiler':digest(compiler),'generator':digest(Path(__file__)),
              'hook_codegen':digest(Path(__file__).with_name('native_hook_codegen.py')),
              'hooks':digest(hook_path) if hook_path else None,'options':options,'rels':modules}
    slot=PROFILE.get('native_frame_wait') or {}
    simple_wait=options.get('native_frame_wait') and slot.get('yield_sha256')
    if simple_wait:
        identity['yield_loop']=digest(Path(__file__).with_name('native_frame_wait.py'))
    if options.get('native_idle_pollers'):
        identity['idle_pollers']=digest(Path(__file__).with_name('native_idle_pollers.py'))
    if overlay is not None:
        identity['annotation_overlay']=digest(Path(__file__).with_name('decomp_overlay.py'))
    if hooks is not None:
        identity['hook_codegen']=digest(Path(__file__).with_name('native_hook_codegen.py'))
    if preparing:
        identity['boot_producer'] = [digest(Path(__file__).with_name('boot_rel.' + ext))
                                     for ext in ('inc', 'py')]
    key=hashlib.sha256(json.dumps(identity,sort_keys=True).encode()).hexdigest()[:24]
    output=work/'function-native'/key;output.mkdir(parents=True,exist_ok=True)
    manifest=output/'native_sources.cmake'
    with lock_file(output/'generate.lock','This title source generation is already running.'):
        if manifest.exists():return manifest
        if overlay is not None:
            symbols=compiler_symbols(annotations,overlay['main.dol'],output)
        arguments=[]
        for field in build['function_arguments']:
            value=PROFILE
            for part in field.split('.'):value=value[part]
            arguments.append(str(value))
        # Without native_instruction_state the bodies carry no per-instruction
        # continuation state; misses continue from their published state.
        state=[] if options.get('native_instruction_state') else ['--no-instruction-state']
        subprocess.run([str(compiler),'function-native',*state,str(dol),str(symbols),str(output/'dol'),*arguments],check=True)
        if simple_wait:
            from native_frame_wait import bind_yield_loop
            bind_yield_loop(output/'dol',dol,slot)
        if preparing:
            from boot_rel import instrument
            instrument(output/'dol', boot_rel)
        elif hooks is not None:
            with source_hooks(output/'dol'):hooks.after_dol(output/'dol',title,options)
        declarations=['set(DR_NATIVE_BOOT_MODULE ON)\n'] if boot_rel else []
        if options.get('native_idle_pollers'):
            from native_idle_pollers import bind
            declarations.append(bind(output/'dol',dol,build,config/'symbols.txt' if config else symbols,
                                     rels.get('resident', [])))
        if overlay is not None:
            from decomp_overlay import annotate,export
            export(PROFILE,overlay,output/'annotations')
            annotate(output/'dol',overlay['main.dol'])
        includes=['dol/native_sources.cmake'];canonical=0xc0400000
        for name in sorted(modules, key=lambda n: (bool(boot_rel and n == boot_rel['name']), n)):
            rel=rel_root/name;destination='rels/'+rel.stem
            rel_symbols=(compiler_symbols(annotations,overlay[name],output) if overlay is not None
                         else module_symbols(config, rel.stem, build))
            subprocess.run([str(compiler),'function-native-rel',*state,str(rel),str(rel_symbols),
                str(output/destination),hex(canonical),str(symbols)],check=True)
            if hooks is not None and not preparing:
                if hasattr(hooks,'rel_hooks'):
                    from native_hook_codegen import wrap_rel_symbols
                    if overlay is None:raise ValueError('Named REL hooks require verified annotations')
                    bindings=hooks.rel_hooks(rel,title,canonical)
                    if bindings:
                        with source_hooks(output/destination):
                            wrap_rel_symbols(output/destination,overlay[name],canonical,**bindings)
                else:
                    with source_hooks(output/destination):hooks.after_rel(output/destination,rel,title)
            if overlay is not None:annotate(output/destination,overlay[name],canonical)
            includes.append(destination+'/native_rel_sources.cmake')
            canonical+=(rel.stat().st_size+0x1ffff)&~0xffff
        for variable,relative in build.get('sources',{}).items():
            if not re.fullmatch('DR_NATIVE_[A-Z_]+',variable):raise ValueError('Invalid source binding')
            path=(ROOT/relative).resolve(strict=True)
            if not path.is_relative_to(ROOT):raise ValueError('Title source escapes its repository')
            declarations.append(f'set({variable} "{path.as_posix()}")\n')
        for variable,field in build.get('entries',{}).items():
            if not re.fullmatch('DR_NATIVE_[A-Z_]+',variable):raise ValueError('Invalid entry binding')
            declarations.append(f'set({variable} "{PROFILE[field]}")\n')
        write_json(output/'identity.json',identity)
        pending=manifest.with_suffix('.pending')
        pending.write_text(''.join(declarations)+''.join(f'include("${{CMAKE_CURRENT_LIST_DIR}}/{path}")\n' for path in includes),encoding='utf-8')
        pending.replace(manifest)
    return manifest
