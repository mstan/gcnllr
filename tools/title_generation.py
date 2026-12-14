# SPDX-License-Identifier: MIT
"""Engine-owned original-disc preparation and native-function generation."""
import hashlib,importlib.util,json,re,struct,subprocess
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


def retail_rels(image, header: bytes,disc_size:int) -> dict[str, bytes]:
    from rel_format import archive_files, decompress, executable_sections

    _, table, count = file_table(image, header, disc_size)
    names = table[12 * count:]
    modules = {}
    ids = set()
    archives=set(PROFILE.get('build',{}).get('rel_archives',[]))
    if any(not isinstance(name,str) or not re.fullmatch(r'[A-Za-z0-9_]+\.arc',name) for name in archives):
        raise ValueError('REL archives must be declared disc filenames')
    found_archives=set()
    def add(name,payload):
        if not re.fullmatch(r'[A-Za-z0-9_]+\.rel',name):
            raise ValueError('Invalid archived REL filename')
        payload=decompress(payload)
        if name in modules:
            if modules[name]!=payload:raise ValueError('Conflicting retail REL: '+name)
            return
        module_id,sections=executable_sections(payload)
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
        limit=32<<20 if name in archives else 1<<20
        if (not re.fullmatch(r"[A-Za-z0-9_]+\.(rel|arc)", name) or
                not 0 < size <= limit or not 0x440 <= offset <= disc_size - size):
            raise ValueError(f"Invalid REL file table entry: {name}")
        image.seek(offset)
        payload = image.read(size)
        if len(payload) != size:
            raise ValueError(f"Incomplete retail REL: {name}")
        try:
            if name in archives:
                if name in found_archives:raise ValueError('Ambiguous REL archive: '+name)
                found_archives.add(name)
                for member,data in archive_files(payload):
                    if member.endswith('.rel'):add(member,data)
            else:add(name,payload)
        except ValueError as error:
            raise ValueError(f"Invalid retail REL {name}: {error}") from error
    if found_archives!=archives:raise ValueError('Missing declared retail REL archive')
    if PROFILE.get("rel_count") is not None and ids != set(range(1, PROFILE["rel_count"] + 1)):
        raise ValueError("Expected the complete original REL module inventory")
    return modules


def prepare_handheld(image, header, total, spec, work):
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
    image = program_image(client, spec)
    rows = []
    for address, mode in spec.get('entries', {}).items():
        pc = int(address, 0)
        if (mode not in ('arm', 'thumb') or pc % (4 if mode == 'arm' else 2)
                or not 0x02000000 <= pc < 0x02000000+len(image)):
            raise ValueError("Invalid multiboot execution entry")
        rows.append(f"0x{pc:08x}\t{mode}\tentry_{pc:08x}\n")
    for name, content in (('program.bin', image), ('entries.tsv', ''.join(rows).encode())):
        target = path.with_name(name)
        if not target.exists() or target.read_bytes() != content:
            target.write_bytes(content)
    return path


def prepare(disc: Path, work: Path, *, include_rels: bool = False) -> Path:
    prepared = workflow.read_original_disc(disc, PROFILE)
    with disc.open('rb') as image:
        modules = retail_rels(image, prepared['header'],prepared['disc']['size']) if include_rels else {}
        if include_rels:
            content = disc_content(image, prepared)
        spec = PROFILE.get("build", {}).get("gba_link")
        if spec is not None:
            prepare_handheld(image, prepared["header"], prepared["disc"]["size"], spec, work)
    work.mkdir(parents=True, exist_ok=True)
    rel_root = work / 'retail-rels'
    if include_rels:
        rel_root.mkdir(exist_ok=True)
        for name, content in modules.items():
            path = rel_root / name
            if path.exists() and path.read_bytes() != content:
                raise FileExistsError(f'Choose a fresh work root. Existing input differs: {path}')
    workflow.write_original_regions(prepared, work)
    if include_rels:
        for name, content in modules.items():
            path = rel_root / name
            if not path.exists():
                with path.open('xb') as output:
                    output.write(content)
    if include_rels:
        from common import write_json
        write_json(rel_root / "identity.json", {
            "disc_sha256": PROFILE["disc_sha256"],
            "disc_content": content,
            "modules": {name: hashlib.sha256(data).hexdigest() for name, data in modules.items()},
        })
    return work / "main.dol"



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
    overlay=None
    if PROFILE.get('annotation_overlay'):
        from decomp_overlay import load
        overlay=load(PROFILE,work,annotations)
    hooks=None
    if hook_path is not None:
        if not hook_path.resolve().is_relative_to(ROOT):raise ValueError('Hook source escapes the title')
        spec=importlib.util.spec_from_file_location('gcn_title_hooks',hook_path)
        hooks=importlib.util.module_from_spec(spec);spec.loader.exec_module(hooks)
    # Host build selections never reach generated guest code; changing them
    # must not regenerate it.
    title={**PROFILE,'build':{key:value for key,value in build.items() if key!='selections'}}
    identity={'title':title,'compiler':digest(compiler),'generator':digest(Path(__file__)),
              'hook_codegen':digest(Path(__file__).with_name('native_hook_codegen.py')),
              'hooks':digest(hook_path) if hook_path else None,'options':options,'rels':modules}
    if overlay is not None:
        identity['annotation_overlay']=digest(Path(__file__).with_name('decomp_overlay.py'))
    key=hashlib.sha256(json.dumps(identity,sort_keys=True).encode()).hexdigest()[:24]
    output=work/'function-native'/key;output.mkdir(parents=True,exist_ok=True)
    manifest=output/'native_sources.cmake'
    with lock_file(output/'generate.lock','This title source generation is already running.'):
        if manifest.exists():return manifest
        arguments=[]
        for field in build['function_arguments']:
            value=PROFILE
            for part in field.split('.'):value=value[part]
            arguments.append(str(value))
        # Without native_instruction_state the bodies carry no per-instruction
        # continuation state; misses continue from their published state.
        state=[] if options.get('native_instruction_state') else ['--no-instruction-state']
        subprocess.run([str(compiler),'function-native',*state,str(dol),str(symbols),str(output/'dol'),*arguments],check=True)
        if hooks is not None:
            with source_hooks(output/'dol'):hooks.after_dol(output/'dol',PROFILE,options)
        if overlay is not None:
            from decomp_overlay import annotate,export
            export(PROFILE,overlay,output/'annotations')
            annotate(output/'dol',overlay['main.dol'])
        includes=['dol/native_sources.cmake'];canonical=0xc0400000
        for name in sorted(modules):
            rel=rel_root/name;destination='rels/'+rel.stem
            subprocess.run([str(compiler),'function-native-rel',*state,str(rel),str(config/'rels'/rel.stem/'symbols.txt'),
                str(output/destination),hex(canonical),str(symbols)],check=True)
            if hooks is not None:
                with source_hooks(output/destination):hooks.after_rel(output/destination,rel,PROFILE)
            if overlay is not None:annotate(output/destination,overlay[name],canonical)
            includes.append(destination+'/native_rel_sources.cmake')
            canonical+=(rel.stat().st_size+0x1ffff)&~0xffff
        declarations=[]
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
