# SPDX-License-Identifier: MIT
"""Shared player launch path, moved from the first GameCube consumer."""
from contextlib import contextmanager
import hashlib,json,os,re,shutil,subprocess,sys
from pathlib import Path
from uuid import uuid4
import workflow_support as workflow
ROOT=None
PROFILE=None
def configure(title):
    global ROOT,PROFILE
    path=Path(title).resolve(strict=True);ROOT=path.parent
    PROFILE=json.loads(path.read_text(encoding='utf-8'))
def load_receipt(work):
    path=work/PROFILE['application']['receipt']
    value=json.loads(path.read_text(encoding='utf-8'))
    if 'host_receipt' in value:
        if value.get('status')!='candidate':raise ValueError('The native runtime build is incomplete.')
        for key in ('host_receipt','module_receipt'):
            row=value.get(key)
            if row and workflow.digest(row['path'])!=row['sha256']:raise ValueError('Native build receipt changed.')
        value={'runtime':'recompcore','native_host':value['host_receipt']['path'],
               'native_module':value.get('module_receipt',{}).get('path'),
               'build_cache':value.get('build_cache')}
    for key in ('native_host','native_module'):
        if value.get(key):
            location=Path(value[key])
            if not location.is_absolute():value[key]=str((work/location).resolve())
    return value

@contextmanager
def lock_file(path: Path, busy: str):
    with path.open("a+b") as lock:
        if os.name == "nt":
            import msvcrt
            lock.seek(0)
            try:
                msvcrt.locking(lock.fileno(), msvcrt.LK_NBLCK, 1)
            except OSError as error:
                raise RuntimeError(busy) from error
        else:
            import fcntl
            try:
                fcntl.flock(lock.fileno(), fcntl.LOCK_EX | fcntl.LOCK_NB)
            except BlockingIOError as error:
                raise RuntimeError(busy) from error
        yield

def retain_legacy_device_cache(directory: Path) -> None:
    if (directory / "dawn_cache.db").exists():
        return
    try:
        source = max((path for path in directory.glob("*/dawn_cache.db")
                      if re.fullmatch(r"[0-9a-f]{64}", path.parent.name)),
                     key=lambda path: path.stat().st_mtime_ns, default=None)
    except OSError as error:
        print(f"Could not restore the previous graphics device cache: {error}", file=sys.stderr)
        return
    if source is not None:
        from device_cache import seed_graphics_device_cache
        seed_graphics_device_cache(directory, source)

PIPELINE_CACHE_SEED = "initial_pipeline_cache.db"

def pipeline_cache_seed(executable: Path, directory: Path, *, runtime_abi: dict | None = None,
                        variant: str | None = None, portable: bool = True,
                        known_variants: dict | None = None) -> Path | None:
    """A package ships the seed beside its executable; a source checkout or a
    staged launcher prepares the recipes its title declares.

    runtime_abi/variant describe the built renderer mode; portable=False means
    that mode has no portable recipes; known_variants is the build receipt's
    table of every mode's ABI. Recipes recorded for another mode are skipped
    with one notice; recipes stale for this mode fail."""
    application = PROFILE["application"]
    if application.get("pipeline_cache") and application.get("pipeline_manifest"):
        raise ValueError("Declare a graphics recipe manifest or a legacy cache, not both")
    seed = executable.with_name(PIPELINE_CACHE_SEED)
    if seed.is_file():
        return seed
    staged = (Path(__file__).resolve().parents[1] / "player-runtime.json").is_file()
    manifest = application.get("pipeline_manifest")
    declared = manifest or application.get("pipeline_cache")
    if not declared:
        return None
    source = (ROOT / declared).resolve()
    if not source.is_relative_to(ROOT.resolve()):
        raise ValueError("The graphics recipe data must be inside the title")
    # Staged launchers copy the declared data beside the player-runtime marker.
    # Packages normally have only the compiled seed; missing data loses
    # coverage, not the ability to Play. A source title must have its manifest.
    if not source.is_file() and (staged or not manifest):
        return None
    if runtime_abi is None and portable:
        raise ValueError("Rebuild the runtime to record its renderer recipe ABI before preparing recipes")
    from pipeline_cache import CacheError, digest, known_recipe_variants, select_seed_rows, write
    selected = None if runtime_abi is None else {**runtime_abi, "variant": variant} if variant else runtime_abi

    def variants():
        # The build recorded every mode; a staged player carries no renderer
        # sources, so the selector is only a fallback for older receipts.
        if known_variants:
            return known_variants
        try:
            return known_recipe_variants()
        except (CacheError, RuntimeError):
            return None
    rows, notice = select_seed_rows(source, PROFILE, selected, legacy=not manifest, variants=variants)
    if notice:
        print(notice, file=sys.stderr)
    if rows is None or not manifest:
        # A compatible legacy database is the seed itself (package-time check).
        return None if rows is None else source
    seed = directory / "manifests" / (digest(source) + ".db")
    if not seed.is_file():
        write(seed, rows)
    return seed

def play_recompcore(work: Path, receipt: dict, bios: Path, disc: Path, profile: Path,
                    session: str, port: int, *, background: bool, diagnostics: bool,
                    fit_to_screen: bool, efb_scale: int | None = None,
                    interpolation_fps: int = 0, netplay: list[str] | None = None,
                    widescreen_aspect: str = "fit", netplay_aspect: str = "16:9",
                    keyboard_mouse: str | None = None, cards: list[str] | None = None,
                    netplay_input: Path | None = None, netplay_blank_card: bool = False) -> int:
    from common import environment, write_json

    module = receipt.get("native_module")
    widescreen = fit_to_screen and PROFILE['application'].get('widescreen',False) and not netplay
    fixed_aspect = widescreen and widescreen_aspect != "fit"
    if interpolation_fps or netplay or fixed_aspect or keyboard_mouse:
        host_build = json.loads(Path(receipt["native_host"]).read_text(encoding="utf-8"))
        features = host_build.get("configuration", {})
        if interpolation_fps and (os.name != "nt" or not features.get("scanout_interpolation")):
            raise ValueError("Frame interpolation requires a compatible Windows GX build.")
        if netplay and not features.get("netplay"):
            raise ValueError("This title runtime was built without Recomp Net.")
        if fixed_aspect and not features.get("fixed_display_aspect"):
            raise ValueError("Fixed widescreen requires a compatible native GX build.")
        if keyboard_mouse and not features.get("keyboard_mouse"):
            raise ValueError("Mouse + Keyboard requires a compatible native title build.")
    host=json.loads(Path(receipt['native_host']).read_text(encoding='utf-8'))
    firmware_only=PROFILE.get('input',{}).get('kind','disc')=='ipl'
    if module is None and host['configuration'].get('firmware_cpu')=='module':
        raise ValueError('The selected runtime requires its native module')
    inputs=workflow.artifact_closure(Path(receipt['native_host']),Path(module) if module else None)
    original=bios if bios.is_file() else bios/'ipl.bin'
    inputs['bios']={'ipl.bin':workflow.identity(original)}
    if inputs['bios']['ipl.bin']['sha256']!=host['firmware']['identity']['ipl']:
        raise ValueError('IPL differs from the verified original')
    if host['configuration'].get('dsp','hle')!='hle':
        for name in ('dsp_rom.bin','dsp_coef.bin'):inputs['bios'][name]=workflow.identity(original.parent/name)
    if firmware_only:
        if disc is not None:raise ValueError('This title accepts the original IPL only')
    else:
        if disc is None:raise ValueError('Choose your original disc image')
        inputs['disc']=workflow.validate_original_identity(disc,PROFILE)

    out = workflow.prepare_session(profile, session, fresh=True)["session"]
    # The profile lock also protects the renderer cache across Play sessions.
    device_cache = profile / "display-cache"
    device_cache.mkdir(exist_ok=True)
    retain_legacy_device_cache(device_cache)
    executable = Path(inputs["executable"]["path"])
    recipe_inputs = host.get("renderer_recipe_abi_inputs") or {}
    seed = pipeline_cache_seed(executable, device_cache, runtime_abi=host.get("renderer_recipe_abi"),
                               variant=recipe_inputs.get("variant"),
                               known_variants=host.get("renderer_recipe_variants"),
                               portable=host.get("configuration", {}).get("graphics", "aurora") == "aurora")
    command=[str(executable),str(original),'--menu' if firmware_only else '--play']
    if not firmware_only:command.extend(('--disc',str(disc)))
    command.extend(('--graphics',str(profile),str(device_cache)))
    if netplay:
        hashes = [inputs["executable"]["sha256"], inputs["disc"]["sha256"],
                  *[entry["sha256"] for _, entry in sorted(inputs["bios"].items())]]
        if "module" in inputs:
            hashes.append(inputs["module"]["sha256"])
        identity = hashlib.sha256("".join(hashes).encode("ascii")).hexdigest()
        if features.get("netplay_input_replay"):
            if netplay_input is not None:
                command.extend(("--netplay-play-input", str(netplay_input)))
            elif diagnostics:
                command.extend(("--netplay-record-input", str(out / "netplay-inputs.bin")))
        elif netplay_input is not None:
            raise ValueError("This title runtime does not support netplay input playback.")
        else:
            identity = identity[:8]
        command.extend(("--netplay", *netplay, identity))
        if netplay_blank_card:
            command.append("--netplay-blank-card-a")
    else:
        if cards is None:
            card = profile / "MemoryCardA.raw"
            if not card.exists():
                with card.open("xb") as new_card:
                    new_card.write(b"\xff" * 0x1000000)
            cards = [str(card), "-"]
        for slot, path in zip(("a", "b"), cards, strict=True):
            if path != "-":
                command.extend((f"--card-{slot}", path))
        command.extend(("--sram", str(profile / "SRAM.raw")))
    if "module" in inputs:
        command.extend(("--module", inputs["module"]["path"]))
    if port:
        command.extend(("--debug-port", str(port)))
    if background:
        command.extend(("--hidden", "--mute"))
    env = environment(out, playback=not background)
    env["GCNLLR_DEVICE_CACHE_DIRECTORY"] = str(device_cache)
    env.pop("GCNLLR_PIPELINE_CACHE_SEED", None)
    if seed is not None:
        env["GCNLLR_PIPELINE_CACHE_SEED"] = str(seed)
    # Every build appends each newly interpreted guest address here once.
    env["GCNLLR_INTERPRETER_MANIFEST"] = str(out / "interpreter.jsonl")
    # Exit records (hitches.json, frame-costs.json) name the session explicitly.
    env["GCNLLR_SESSION_DIRECTORY"] = str(out)
    prefetch=PROFILE["application"].get("prefetch_plan")
    if prefetch:env["GCNLLR_DISC_PREFETCH_PLAN"]=str(ROOT/prefetch)
    if efb_scale is not None:
        env["GCNLLR_EFB_SCALE"] = str(efb_scale)
    env["GCNLLR_FRAME_INTERPOLATION"] = str(interpolation_fps)
    env.pop("GCNLLR_NETPLAY_ASPECT", None)
    if netplay:
        env.update(PROFILE["application"].get("netplay_environment",{}))
        env["GCNLLR_NETPLAY_ASPECT"] = netplay_aspect
    env.update(GCN_WINDOW_TITLE=PROFILE["name"], GCNLLR_NATIVE_CAPTURE="1" if diagnostics else "0",
               SDL_WINDOW_ACTIVATE_WHEN_SHOWN="0" if background else "1")
    env.pop("GCNLLR_CONTROLLER_PROFILE", None)
    env.pop("GCNLLR_FRAME_TIMES", None)
    env.pop("GCNLLR_DISPLAY_PIXEL_ASPECT", None)
    env.pop("GCNLLR_DISPLAY_FILL_WINDOW", None)
    env.pop("GCNLLR_DISPLAY_ASPECT", None)
    env.pop("GCNLLR_KEYBOARD_MOUSE", None)
    env.pop("GCNLLR_MOUSE_SENSITIVITY_FILE", None)
    if widescreen:
        env["GCNLLR_DISPLAY_FILL_WINDOW"] = "1"
        aspect_address = PROFILE.get("display_pixel_aspect_address")
        if aspect_address:
            env["GCNLLR_DISPLAY_PIXEL_ASPECT"] = aspect_address
    if fixed_aspect:
        env["GCNLLR_DISPLAY_ASPECT"] = widescreen_aspect
    if keyboard_mouse:
        env["GCNLLR_KEYBOARD_MOUSE"] = keyboard_mouse
        env["GCNLLR_MOUSE_SENSITIVITY_FILE"] = str(profile / "mouse-sensitivity.cfg")
    controllers = profile / "controllers.cfg"
    if controllers.is_file() and receipt.get("controller_profiles"):
        env["GCNLLR_CONTROLLER_PROFILE"] = str(controllers)
    if diagnostics:
        env["GCNLLR_FRAME_TIMES"] = str(out / "frame-times.csv")
    write_json(out / "session.json", {"build": inputs, "command": command,
                                     "debug_port": port, "fit_to_screen": widescreen and not fixed_aspect,
                                     "widescreen_aspect": widescreen_aspect if widescreen else "off",
                                     "keyboard_mouse": bool(keyboard_mouse),
                                     "netplay": netplay is not None,
                                     "netplay_blank_card_a": netplay_blank_card,
                                     "netplay_input_playback": str(netplay_input) if netplay_input else None,
                                     "netplay_aspect": netplay_aspect if netplay else None,
                                     "requested_efb_scale": env.get("GCNLLR_EFB_SCALE", "1"),
                                     "frame_interpolation": bool(interpolation_fps),
                                     "interpolation_fps": interpolation_fps, "accepted": False})
    with (out / "run.log").open("xb") as log:
        flags = getattr(subprocess, "CREATE_NO_WINDOW", 0)
        code = subprocess.run(command, cwd=out, env=env, stdout=log,
                              stderr=subprocess.STDOUT, creationflags=flags).returncode
    if host.get("configuration", {}).get("development") is True:
        try:
            from pipeline_cache import export_learned
            abi = host.get("renderer_recipe_abi")
            if abi is not None:
                export_learned(out / "learned-recipes.json", device_cache, PROFILE, abi,
                               recipe_inputs.get("variant"))
        except (OSError, ValueError, KeyError) as error:
            print(f"Could not export learned graphics recipes: {error}", file=sys.stderr)
    return code

def play(work: Path, bios: Path, disc: Path, profile: Path, port: int, *,
         background: bool, diagnostics: bool, fit_to_screen: bool, efb_scale: int | None = None,
         interpolation_fps: int | None = None, netplay: list[str] | None = None,
         widescreen_aspect: str = "fit", netplay_aspect: str = "16:9",
         keyboard_mouse: str | None = None, cards: list[str] | None = None,
         netplay_input: Path | None = None, netplay_blank_card: bool = False) -> int:
    profile.mkdir(parents=True, exist_ok=True)
    session = f"play-{uuid4().hex}"
    try:
        # Keep the lock until the runtime has flushed its shared SRAM and card.
        with lock_file(profile / "game.lock", "This title profile is already in use."):
            receipt = load_receipt(work)
            if interpolation_fps is None:
                interpolation_fps = 0
                if os.name == "nt" and receipt.get("runtime") == "recompcore":
                    host = json.loads(Path(receipt["native_host"]).read_text(encoding="utf-8"))
                    if host.get("configuration", {}).get("scanout_interpolation"):
                        interpolation_fps = 60
            elif interpolation_fps == 30:
                interpolation_fps = 0
            if efb_scale is not None and (efb_scale < 1 or not receipt.get("efb_supersampling") or
                                          receipt.get("runtime") != "recompcore"):
                raise ValueError("Choose a positive EFB scale with a supersampling-capable RecompCore build.")
            if widescreen_aspect not in ("fit", "16:9", "21:9", "32:9"):
                raise ValueError("Choose Fit to screen, 16:9, 21:9, or 32:9 widescreen.")
            if interpolation_fps and not 31 <= interpolation_fps <= 360:
                raise ValueError("Choose 30 for native presentation or an interpolation target from 31 to 360 fps.")
            if interpolation_fps and receipt.get("runtime") != "recompcore":
                raise ValueError("Frame interpolation requires a compatible Windows GX build.")
            if netplay and receipt.get("runtime") != "recompcore":
                raise ValueError("Recomp Net requires the function-native title runtime.")
            if cards is not None and not netplay:
                selected = [None if path == "-" else Path(path).resolve(strict=True) for path in cards]
                for slot, card in zip(("A", "B"), selected, strict=True):
                    if card is not None and not card.is_file():
                        raise ValueError(f"Memory Card {slot} is not a file.")
                if all(selected) and selected[0].samefile(selected[1]):
                    raise ValueError("Choose a different memory card for each slot.")
                cards = ["-" if card is None else str(card) for card in selected]
            if receipt.get("runtime") == "recompcore":
                code = play_recompcore(work, receipt, bios, disc, profile, session, port,
                                       background=background, diagnostics=diagnostics,
                                       fit_to_screen=fit_to_screen, efb_scale=efb_scale,
                                       interpolation_fps=interpolation_fps, netplay=netplay,
                                       widescreen_aspect=widescreen_aspect,
                                       netplay_aspect=netplay_aspect,
                                       keyboard_mouse=keyboard_mouse, cards=cards,
                                       netplay_input=netplay_input, netplay_blank_card=netplay_blank_card)
            else:
                raise ValueError("Build the native player runtime before playing.")
            if code:
                raise RuntimeError(f"Runtime exited with code {code}. See sessions/{session}/run.log.")
        return 0
    except (OSError, ValueError, RuntimeError, KeyError) as error:
        (profile / "play-error.log").write_text(f"{error}\n", encoding="utf-8")
        return 1
