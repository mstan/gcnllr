# SPDX-License-Identifier: MIT
"""Shared player launch path, moved from the first GameCube consumer."""
from contextlib import contextmanager
import hashlib,json,os,re,shutil,struct,subprocess,sys,threading
from pathlib import Path
from common import read_title
from uuid import uuid4
import workflow_support as workflow
from disc_import import import_disc
ROOT=None
PROFILE=None

class DiscImportError(ValueError):
    """A player-facing disc error, reported separately from runtime failures."""


def configure(title):
    global ROOT,PROFILE
    path=Path(title).resolve(strict=True);ROOT=path.parent
    PROFILE=read_title(path)
def load_receipt(work):
    path=work/PROFILE['application']['receipt']
    value=json.loads(path.read_text(encoding='utf-8'))
    if 'host_receipt' in value:
        if value.get('status')!='candidate':raise ValueError('The native runtime build is incomplete.')
        for key in ('host_receipt','module_receipt'):
            row=value.get(key)
            if row and workflow.digest(row['path'])!=row['sha256']:raise ValueError('Native build receipt changed.')
        value={'runtime':'recompcore','native_host':value['host_receipt']['path'],
               'disc_content':value.get('disc_content'),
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

# Gameplay Diagnostics retention. Play keeps the recorder's replay/ data of the
# newest RETAIN_SESSIONS sessions while their total stays within RETAIN_BYTES,
# whichever limit is reached first; older sessions lose only those files. One
# recording is capped at 256 MiB by the runtime, so the newest eight always
# fit. Everything else in a session (run.log, hitches.json, saves) is kept.
# Replay sessions (replay-*) are a separate pool under the same limits: their
# regenerable data (the new render-cache[-n] directories each replay creates
# and the --replay-verify-full block log) goes; their reports stay.
# title.py replay exit status; the runtime's values match session_replay.h.
REPLAY_COMPLETE, REPLAY_HOST_FAILURE, REPLAY_FAILED, REPLAY_DIVERGED, REPLAY_INCOMPLETE, REPLAY_NOT_STARTED = range(6)

RETAIN_SESSIONS = 20
RETAIN_BYTES = 2 * 1024 ** 3
RECORDER_FILES = ("session.replay", "session.replay.state", "disc.sha256")
REPLAY_DATA_FILES = ("replay-full.log",)
REPLAY_CACHE_PREFIX = "render-cache"

# Settings Play passes in the environment that reach guest-visible state or
# select the same renderer/view path; a replay applies the recorded values.
# Per-player files (controller profile, mouse sensitivity) are not replayed:
# their effect is in the recorded inputs.
REPLAY_ENVIRONMENT = ("GCNLLR_EFB_SCALE", "GCNLLR_DISPLAY_PIXEL_ASPECT", "GCNLLR_DISPLAY_FILL_WINDOW",
                      "GCNLLR_DISPLAY_ASPECT", "GBARECOMP_HANDHELD_ASPECT", "GCNLLR_KEYBOARD_MOUSE", "GCNLLR_FRAME_INTERPOLATION",
                      "GCNLLR_HANDHELD_MASK", "GBARECOMP_HANDHELD_SCALE", "GBARECOMP_HANDHELD_INTERPOLATION",
                      "GCNLLR_NETPLAY_ASPECT", "GCN_WINDOW_TITLE", "GCNLLR_TITLE_MODS")


def _is_link(path: Path) -> bool:
    return path.is_symlink() or bool(getattr(os.path, "isjunction", lambda _: False)(path))


def _tree_stats(root: Path) -> tuple[int, int]:
    """Total bytes and newest mtime of a directory tree; links are not followed."""
    size = newest = 0
    for directory, directories, files in os.walk(root, followlinks=False):
        directories[:] = [name for name in directories if not _is_link(Path(directory) / name)]
        for name in files:
            try:
                stat = os.lstat(os.path.join(directory, name))
            except OSError:
                continue
            size += stat.st_size
            newest = max(newest, stat.st_mtime_ns)
    return size, newest


def _bounded_data(session: Path):
    """(files, directories, size, newest mtime, owner) of the retention data
    of one session, or None. owner is the directory that holds it."""
    files, directories = [], []
    if session.name.startswith("play-"):
        owner = session / "replay"
        if _is_link(owner) or not owner.is_dir():
            return None
        files = [owner / name for name in RECORDER_FILES
                 if (owner / name).is_file() and not _is_link(owner / name)]
    elif session.name.startswith("replay-"):
        owner = session
        files = [session / name for name in REPLAY_DATA_FILES
                 if (session / name).is_file() and not _is_link(session / name)]
        try:
            directories = [entry for entry in session.iterdir()
                           if (entry.name == REPLAY_CACHE_PREFIX or entry.name.startswith(REPLAY_CACHE_PREFIX + "-"))
                           and not _is_link(entry) and entry.is_dir()]
        except OSError:
            directories = []
    else:
        return None
    if not files and not directories:
        return None
    stats = [path.stat() for path in files]
    size = sum(stat.st_size for stat in stats)
    newest = max((stat.st_mtime_ns for stat in stats), default=0)
    for directory in directories:
        tree_size, tree_newest = _tree_stats(directory)
        size += tree_size
        # An empty cache directory still dates its replay.
        newest = max(newest, tree_newest, directory.stat().st_mtime_ns)
    return files, directories, size, newest, owner


def retain_replays(profile: Path, keep: str | None = None, *, sessions: int = RETAIN_SESSIONS,
                   limit: int = RETAIN_BYTES) -> list[Path]:
    """Delete the bounded Gameplay Diagnostics data of older sessions beyond
    the retention limits, for Play sessions and replay sessions separately.
    Play sessions lose only RECORDER_FILES directly inside <session>/replay/
    (then that directory when it is left empty); replay sessions lose only
    their render-cache[-n] directories and REPLAY_DATA_FILES. Links are never
    followed. Returns the data owner of each pruned session (<play>/replay or
    the replay session directory)."""
    root = profile / "sessions"
    try:
        candidates = list(root.iterdir()) if root.is_dir() and not _is_link(root) else []
    except OSError:
        return []
    pools: dict[str, list] = {"play-": [], "replay-": []}
    for session in candidates:
        if session.name == keep or _is_link(session) or not session.is_dir():
            continue
        data = _bounded_data(session)
        if data is None:
            continue
        files, directories, size, newest, owner = data
        pools["play-" if session.name.startswith("play-") else "replay-"].append(
            (newest, session.name, owner, files, directories, size))
    removed = []
    for prefix, entries in pools.items():
        entries.sort(key=lambda entry: (entry[0], entry[1]), reverse=True)
        kept = total = freed = pruned = 0
        full = False  # once a limit is reached, every older session goes
        for _, _, owner, files, directories, size in entries:
            full = full or kept >= sessions or total + size > limit
            if not full:
                kept += 1
                total += size
                continue
            for path in files:
                try:
                    path.unlink()
                except OSError as error:
                    print(f"Could not remove old Gameplay Diagnostics data {path}: {error}", file=sys.stderr)
            for directory in directories:
                try:
                    shutil.rmtree(directory)
                except OSError as error:
                    print(f"Could not remove old replay data {directory}: {error}", file=sys.stderr)
            if prefix == "play-":
                try:
                    owner.rmdir()
                except OSError:
                    pass  # other files remain; they are not the recorder's
            removed.append(owner)
            freed += size
            pruned += 1
        if pruned:
            what = "recordings" if prefix == "play-" else "replay caches"
            print(f"Gameplay Diagnostics: removed the {what} of {pruned} older session(s) "
                  f"({freed / 1048576:.1f} MiB); kept {kept} ({total / 1048576:.1f} MiB)", file=sys.stderr)
    return removed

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

def prepare_title_media(profile, session, inputs, original, disc, device_cache, env, enabled):
    """Render optional menu art once from the verified disc, without player media."""
    import tempfile
    env.pop("GCNLLR_PREPARE_MEDIA", None)
    env.pop("GCNLLR_MEDIA_VARIANT", None)
    base_command = [inputs["executable"]["path"], str(original), "--play", "--disc", str(disc),
                    "--graphics", ".", str(device_cache)]
    if "module" in inputs:
        base_command.extend(("--module", inputs["module"]["path"]))
    for spec in PROFILE["application"].get("mods", ()):
        if spec["id"] not in enabled:
            continue
        for recipe in spec.get("media", ()):
            script = "\n".join(recipe["inputs"]) + "\nquit\n"
            variant = str(recipe.get("variant", ""))
            key = hashlib.sha256((PROFILE["disc_sha256"] + spec["id"] + variant + script).encode()).hexdigest()[:24]
            cache = profile / "mod-media" / key
            files = [f"portrait-{int(line.split()[1])}.rgb" for line in recipe["inputs"]
                     if line.startswith("portrait ")]
            def ready(path):
                return files and all((path / f).is_file() and (path / f).stat().st_size == 72000 for f in files)
            if not ready(cache):
                with tempfile.TemporaryDirectory(dir=session) as temp:
                    folder = Path(temp)
                    (folder / "inputs.txt").write_text(script, encoding="ascii")
                    prep = {k:v for k,v in env.items() if not k.startswith(
                        ("GCNLLR_TEST_", "GCNLLR_DISPLAY_", "GCNLLR_NETPLAY_", "GCNLLR_TITLE_MODS"))}
                    prep.update(GCNLLR_PREPARE_MEDIA=spec["id"], GCNLLR_MEDIA_VARIANT=variant, GCNLLR_TEST_INPUT_SCRIPT="inputs.txt",
                                GCNLLR_TEST_CAPTURE_PRESENT="1", GCNLLR_RENDER_HIDDEN="1",
                                GCNLLR_EFB_SCALE="2", GCNLLR_FRAME_INTERPOLATION="0",
                                GCNLLR_SESSION_DIRECTORY=temp, SDL_WINDOW_ACTIVATE_WHEN_SHOWN="0",
                                GCNLLR_INTERPRETER_MANIFEST=str(folder / "interpreter.jsonl"))
                    with (session / f"media-{key}.log").open("wb") as log:
                        code = subprocess.run([*base_command, "--hidden", "--mute", "--unpaced"], cwd=folder, env=prep,
                            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
                            stdout=log, stderr=subprocess.STDOUT).returncode
                    if code or not ready(folder):
                        raise RuntimeError(f"Could not prepare menu pictures for {spec['name']}.")
                    cache.mkdir(parents=True, exist_ok=True)
                    for f in files:
                        (folder / f).replace(cache / f)
            for f in files:
                shutil.copyfile(cache / f, session / f)


def prepare_handhelds(host: dict, disc: Path, profile: Path, env: dict, work: Path | None = None) -> None:
    """Boot embedded clients from the validated disc for both Play and replay."""
    if PROFILE.get("build", {}).get("gba_link"):
        # The source CLI uses the output of title generation. Packaged launchers
        # import the same binding beside gba_client, without a build toolchain.
        if work and not (Path(__file__).resolve().parents[1] / "player-runtime.json").is_file():
            sys.path.insert(0, str(work / "compression"))
        from gba_client import read_client, program_image
        spec = PROFILE["build"]["gba_link"]
        env.pop("GCNLLR_HANDHELD_SECONDARY", None)
        if host["configuration"].get("gba_link") != spec:
            raise ValueError("The handheld runtime differs from the selected title")
        if 'gcmb' in spec:
            from gba_client import prepare_games
            mask = env.setdefault("GCNLLR_HANDHELD_MASK", "0")
            if mask != 'pad':
                prepare_games(spec['gcmb'], profile, env, int(mask))
        accessory = spec.get("accessory_port")
        if accessory:
            mask = env.setdefault("GCNLLR_HANDHELD_MASK", "pad")
            if mask not in ("pad", "0", str(1 << (accessory-1))):
                raise ValueError("Invalid accessory port selection")
        if env.get("GCNLLR_HANDHELD_MASK") in ("0", "pad"):
            if 'gcmb' not in spec and not accessory and PROFILE['application'].get('controller_types') != 'gba-or-solo-pad':
                raise ValueError("This title requires a linked handheld.")
            env.pop("GCNLLR_HANDHELD_PROGRAM", None)
            env.pop("GCNLLR_HANDHELD_LAYOUT", None)
            return
        with disc.open("rb") as image:
            header, total = image.read(0x440), disc.stat().st_size
            client = read_client(image, header, total, spec)
            program = program_image(client, spec, image, header, total)
            if 'secondary' in spec.get('gcmb', {}):
                from gba_client import secondary_download
                second = secondary_download(image, header, total, spec, len(program))
                secondary = profile / "handheld-secondary.bin"
                if not secondary.is_file() or secondary.read_bytes() != second:
                    secondary.write_bytes(second)
                env["GCNLLR_HANDHELD_SECONDARY"] = str(secondary)
        if spec.get("cartridge"):
            import gba_client
            env["GCNLLR_READER_PYTHON"] = sys.executable
            env["GCNLLR_READER_TOOL"] = str(Path(gba_client.__file__).resolve())
            card_file = profile / "reader-card.txt"
            env["GCNLLR_READER_CARD_FILE"] = str(card_file)
            remembered = os.environ.get("GCNLLR_READER_CARD")
            if not remembered and card_file.is_file() and card_file.stat().st_size < 4096:
                try:
                    remembered = card_file.read_text(encoding="utf-8")
                except (OSError, UnicodeError):
                    remembered = None
            if remembered and "\0" not in remembered:
                env["GCNLLR_READER_CARD"] = remembered
        source = profile / "handheld-program.bin"
        if not source.is_file() or source.stat().st_size != len(program) or source.read_bytes() != program:
            source.write_bytes(program)
        env["GCNLLR_HANDHELD_PROGRAM"] = str(source)
        env["GCNLLR_HANDHELD_LAYOUT"] = str(profile / "handheld-windows.cfg")
        # Aurora enables background controller input itself. An environment
        # override makes its SDL_SetHint fail during visible window creation.
        env.pop("SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS", None)
        # A visible, muted diagnostics run needs the SDL2 audio sink too.
        if env.get("SDL_AUDIO_DRIVER") == "dummy":
            env["SDL_AUDIODRIVER"] = "dummy"


def run_logged(command, log, *, endpoint=None, **options) -> int:
    """Run the runtime with its output in the session's run.log AND on this
    process's stderr, which the player launcher keeps in its own capped log --
    the one file a player sends. Bytes pass through unchanged."""
    process = subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, **options)
    if endpoint:
        endpoint.close()

    def copy() -> None:
        sink = getattr(sys.stderr, "buffer", None)
        for chunk in iter(lambda: process.stdout.read1(65536), b""):
            log.write(chunk)
            log.flush()
            if sink is not None:
                try:
                    sink.write(chunk)
                    sink.flush()
                except (OSError, ValueError):
                    sink = None  # no launcher log attached; run.log still has it

    reader = threading.Thread(target=copy, daemon=True)
    reader.start()
    code = process.wait()
    reader.join()
    process.stdout.close()
    return code


def boot_input(host, bios, inputs):
    if host['configuration'].get('boot')=='hle':
        inputs['bios']={}
        return None
    if bios is None:
        raise ValueError('Choose the matching GameCube ipl.bin for this build.')
    original=bios if bios.is_file() else bios/'ipl.bin'
    inputs['bios']={'ipl.bin':workflow.identity(original)}
    if inputs['bios']['ipl.bin']['sha256']!=host['firmware']['identity']['ipl']:
        raise ValueError('IPL differs from the verified original')
    if host['configuration'].get('dsp','hle')!='hle':
        for name in ('dsp_rom.bin','dsp_coef.bin'):inputs['bios'][name]=workflow.identity(original.parent/name)
    return original


class LocalEndpoint:
    """Transfer only this console's pipe ends to its own runtime."""
    def __init__(self, index, read_fd, write_fd):
        self.index = index
        self.fds = [read_fd, write_fd]

    def close(self):
        while self.fds:
            os.close(self.fds.pop())

    def prepare(self, env, options):
        handles = self.fds
        if os.name == "nt":
            import msvcrt
            handles = [msvcrt.get_osfhandle(fd) for fd in self.fds]
            for handle in handles:
                os.set_handle_inheritable(handle, True)
            info = subprocess.STARTUPINFO()
            info.lpAttributeList = {"handle_list": handles}
            options["startupinfo"] = info
        else:
            options["pass_fds"] = tuple(self.fds)
        env["GCNLLR_LOCAL_PAIR"] = ",".join(map(str, [self.index, *handles]))
        env["GCN_WINDOW_TITLE"] += f" - GameCube {self.index}"
        # Aurora sets this SDL hint itself and treats an override as fatal.
        env.pop("SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS", None)
        for output in ("AUDIO", "DISPLAY"):
            key = "GCNLLR_" + output + "_OUTPUT"
            env[key] = env.get(f"{key}_{self.index}", "default")
        if self.index > 1:
            env.pop("RECOMP_REVIEW_ENDPOINT_FILE", None)
            script = env.get(f"GCNLLR_TEST_INPUT_SCRIPT_{self.index}")
            if script:
                env["GCNLLR_TEST_INPUT_SCRIPT"] = script
            else:
                env.pop("GCNLLR_TEST_INPUT_SCRIPT", None)


def play_pair(launch):
    a, b = os.pipe()
    try:
        c, d = os.pipe()
    except BaseException:
        os.close(a)
        os.close(b)
        raise
    first, second = LocalEndpoint(1, a, d), LocalEndpoint(2, c, b)
    errors = []
    def partner():
        try:
            if launch(second):
                raise RuntimeError("The second GameCube exited with an error.")
        except BaseException as exc:
            errors.append(exc)
        finally:
            second.close()
    thread = threading.Thread(target=partner)
    try:
        thread.start()
        code = launch(first)
    finally:
        first.close()
        if thread.ident is not None:
            thread.join()
        second.close()
    if errors:
        raise RuntimeError(f"GameCube 2: {errors[0]}") from errors[0]
    return code


def prepare_link_cards(profile, cards, count):
    source = Path(cards[0]) if cards and cards[0] != "-" else profile / "MemoryCardA.raw"
    used = [Path(p) for p in cards if p != "-"] if cards else [source, profile / "MemoryCardB.raw"]
    for index in range(2, count + 1):
        other = profile / f"GameCube{index}"
        other.mkdir(exist_ok=True)
        for slot in "AB":
            card = other / f"MemoryCard{slot}.raw"
            if any(p.resolve() == card.resolve() or (p.exists() and card.exists() and p.samefile(card))
                   for p in used):
                raise ValueError(f"GameCube {index} needs its own memory card in Slot {slot}.")
            used.append(card)
            if slot == "A" and not card.exists() and source.is_file() and (not cards or cards[0] != "-"):
                pending = card.with_suffix(".tmp-" + uuid4().hex)
                try:
                    shutil.copyfile(source, pending)
                    pending.replace(card)
                finally:
                    pending.unlink(missing_ok=True)


def play_hub(launch, count):
    """One field at a time. The virtual hub repeats each frame in console
    order. Each adapter's own MAC filter decides which frames to accept."""
    header = struct.Struct("<III")
    cables, consoles, threads, errors = [], [], [], []

    def receive(fd, size):
        data = bytearray()
        while len(data) < size:
            chunk = os.read(fd, size - len(data))
            if not chunk:
                raise EOFError
            data.extend(chunk)
        return data

    def send(fd, data):
        view = memoryview(data)
        while view:
            written = os.write(fd, view)
            if not written:
                raise EOFError
            view = view[written:]

    def run(console):
        try:
            code = launch(console)
            if code:
                raise RuntimeError(f"runtime exited with code {code}")
        except Exception as error:
            errors.append((console.index, error))
        finally:
            console.close()

    try:
        for index in range(1, count + 1):
            rd, to_console = os.pipe()
            try:
                from_console, wr = os.pipe()
            except OSError:
                os.close(rd)
                os.close(to_console)
                raise
            cables.append((from_console, to_console))
            consoles.append(LocalEndpoint(index, rd, wr))
        for console in consoles:
            thread = threading.Thread(target=run, args=(console,))
            thread.start()
            threads.append(thread)
        while True:
            packets = []
            for i, (rd, _) in enumerate(cables):
                data = receive(rd, header.size)
                low, high, size = header.unpack(data)
                if i == 0 and (low, high, size) == (0xffffffff, 0xffffffff, 0):
                    # Keep every paused review window responsive without advancing time.
                    for _, wr in cables[1:]:
                        send(wr, data)
                    break
                if size > 16384 or (i and data[:8] != packets[0][:8]):
                    raise RuntimeError(f"GameCube {i+1} lost LAN synchronization.")
                data.extend(receive(rd, size))
                packets.append(data)
            else:
                for i, (_, wr) in enumerate(cables):
                    send(wr, b"".join(packets[:i] + packets[i+1:]))
    except (EOFError, BrokenPipeError):
        pass  # One window closed. EOF releases the other consoles.
    finally:
        for rd, wr in cables:
            os.close(rd)
            os.close(wr)
        for thread in threads:
            thread.join()
        for console in consoles:
            console.close()
    if errors:
        index, error = errors[0]
        raise RuntimeError(f"GameCube {index}: {error}") from error
    return 0


def play_recompcore(work: Path, receipt: dict, bios: Path | None, disc: Path, profile: Path,
                    session: str, port: int, *, background: bool, diagnostics: bool,
                    fit_to_screen: bool, efb_scale: int | None = None,
                    title_mods=(), endpoint=None,
                    interpolation_fps: int = 0, netplay: list[str] | None = None, netplay_handhelds: str | None = None,
                    widescreen_aspect: str = "fit", handheld_aspect: str = "fit", handheld_mask: int | str | None = None, handheld_scale: int = 1, handheld_interpolation: bool = False, netplay_aspect: str = "16:9",
                    keyboard_mouse: str | None = None, cards: list[str] | None = None,
                    netplay_input: Path | None = None, netplay_blank_card: bool = False,
                    recipe_seed: bool = True, netplay_pipe: list[int] | None = None) -> int:
    from common import environment, write_json

    module = receipt.get("native_module")
    declared = {mod["id"] for mod in PROFILE["application"].get("mods", ())}
    enabled = sorted(set(title_mods))
    if any(key not in declared or not re.fullmatch(r"title\.[a-z0-9][a-z0-9.-]{0,40}", key)
           for key in enabled):
        raise ValueError("Unknown title mod for this game.")
    switches = ",".join(enabled)
    link = PROFILE.get('build', {}).get('gba_link')
    if netplay_handhelds is not None and (not netplay or not link or netplay_handhelds not in ('mine', 'all')):
        raise ValueError("Handheld visibility requires a linked match.")
    local_port = None
    if netplay and link:
        seats = netplay[3]
        slot = int(netplay[1])
        if (not 0 <= slot < len(seats) or len(set(seats)) != len(seats)
                or any(c not in '0123'[:link['ports']] for c in seats)):
            raise ValueError("Invalid handheld seats.")
        netplay_handhelds = netplay_handhelds or 'mine'
        local_port = int(seats[slot])
    widescreen = fit_to_screen and PROFILE['application'].get('widescreen',False) and (not netplay or bool(link))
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
    original=boot_input(host,bios,inputs)
    if firmware_only:
        if disc is not None:raise ValueError('This title accepts the original IPL only')
    else:
        if disc is None:raise ValueError('Choose your original disc image')
        try:
            disc, inputs['disc'] = import_disc(disc, PROFILE, receipt.get('disc_content'), profile)
        except ValueError as error:
            raise DiscImportError(str(error)) from error

    out = workflow.prepare_session(profile, session, fresh=True)["session"]
    retain_replays(profile, keep=session)
    # The profile lock also protects the renderer cache across Play sessions.
    device_cache = profile / "display-cache"
    device_cache.mkdir(exist_ok=True)
    retain_legacy_device_cache(device_cache)
    executable = Path(inputs["executable"]["path"])
    recipe_inputs = host.get("renderer_recipe_abi_inputs") or {}
    # Without the seed, a new profile starts with an empty renderer cache.
    seed = None if not recipe_seed else pipeline_cache_seed(
        executable, device_cache, runtime_abi=host.get("renderer_recipe_abi"), variant=recipe_inputs.get("variant"),
        known_variants=host.get("renderer_recipe_variants"),
        portable=host.get("configuration", {}).get("graphics", "aurora") == "aurora")
    command=[str(executable),*([str(original)] if original else []),'--menu' if firmware_only else '--play']
    if not firmware_only:command.extend(('--disc',str(disc)))
    command.extend(('--graphics',str(profile),str(device_cache)))
    scene = None
    state = None
    if port and os.environ.get("RECOMP_REVIEW_CASE"):
        case = json.loads(os.environ["RECOMP_REVIEW_CASE"])
        scene = case.get("args", {}).get("replay_checkpoint")
        state = case.get("args", {}).get("save_state")
        if state is not None:
            if (case.get("kind") != "gameplay" or netplay or (link and "gcmb" not in link) or firmware_only or scene is not None or
                    not host["configuration"].get("development") or not isinstance(state, dict)):
                raise ValueError("Save states require an offline development game build.")
            slot = Path(state.get("path", ""))
            if not slot.is_absolute() or not slot.is_file():
                raise ValueError("The prepared state or its source card is missing.")
            hashes = [inputs["executable"]["sha256"], inputs["disc"]["sha256"]]
            if "module" in inputs:
                hashes.append(inputs["module"]["sha256"])
            hashes.extend(digest for _, digest in sorted(host["runtime_libraries"].items()))
            identity = hashlib.sha256("".join(hashes).encode("ascii")).hexdigest()
            command.extend(("--checkpoint-id", identity))
            if state.get("prepare_from_card") is True:
                command.extend(("--state-card-a", str(slot)))
            else:
                if hashlib.sha256(slot.read_bytes()).hexdigest() != state.get("sha256"):
                    raise ValueError("The prepared save state has changed.")
                command.extend(("--start-state", str(slot)))
        if scene is not None:
            if (case.get("kind") != "gameplay" or netplay or link or firmware_only or
                    not host["configuration"].get("development")):
                raise ValueError("Prepared replay scenes require an offline development disc build.")
            if not isinstance(scene, dict) or type(scene.get("field")) is not int or not 0 < scene["field"] < 2**32-1:
                raise ValueError("Choose a recorded field for the prepared scene.")
            recording = Path(scene.get("directory", ""))
            if not recording.is_absolute() or not all((recording / name).is_file() for name in RECORDER_FILES):
                raise ValueError("The prepared scene is missing its recording, console state or disc identity.")
            command.extend(("--session-replay", str(recording), "--review-resume-field", str(scene["field"])))
    if netplay:
        hashes = [inputs["executable"]["sha256"], inputs["disc"]["sha256"],
                  *[entry["sha256"] for _, entry in sorted(inputs["bios"].items())]]
        if "module" in inputs:
            hashes.append(inputs["module"]["sha256"])
        if link:
            # All peers must have the same linked simulation and host rule.
            # The local seat and presentation aspect never enter this identity.
            hashes.extend(digest for _, digest in sorted(host["runtime_libraries"].items()))
            hashes.append("handhelds=" + netplay_handhelds)
        if switches:
            hashes.append("title-mods=" + switches)
        identity = hashlib.sha256("".join(hashes).encode("ascii")).hexdigest()
        if features.get("netplay_input_replay"):
            if netplay_input is not None:
                command.extend(("--session-replay", str(netplay_input)))
        elif netplay_input is not None:
            raise ValueError("This title runtime does not support netplay input playback.")
        else:
            identity = identity[:8]
        command.extend(("--netplay", *netplay, identity))
        if netplay_pipe:
            command.extend(("--netplay-pipe", *(str(handle) for handle in netplay_pipe)))
        if netplay_blank_card:
            command.append("--netplay-blank-card-a")
    elif scene is None and state is None:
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
    if diagnostics and netplay_input is None and scene is None and state is None:
        command.extend(("--session-record", str(out / "replay")))
    if port:
        command.extend(("--debug-port", str(port)))
        if os.environ.get("RECOMP_REVIEW_ENDPOINT_FILE"):
            if netplay:
                raise ValueError("Desktop review controls require an offline session.")
            # The panel resumes after it connects unless Pause on Start was selected.
            if scene is None:
                command.append("--start-paused")
    if background:
        command.extend(("--hidden", "--mute"))
    env = environment(out, playback=not background)
    if background and env.get("GCNLLR_TEST_MUTED_AUDIO_DEVICE") == "1":
        # The audio host sets stream gain to zero before starting playback.
        # A dummy driver bypasses the actual device's clock and callback cadence.
        for name in ("SDL_AUDIODRIVER", "SDL_AUDIO_DRIVER"):
            if env.get(name) == "dummy":
                env.pop(name)
    env.pop("GCNLLR_LOCAL_PAIR", None)
    env.pop("GCNLLR_TITLE_MODS", None)
    if switches:
        env["GCNLLR_TITLE_MODS"] = switches
    env["GCNLLR_DEVICE_CACHE_DIRECTORY"] = str(device_cache)
    env.pop("GCNLLR_PIPELINE_CACHE_SEED", None)
    if seed is not None:
        env["GCNLLR_PIPELINE_CACHE_SEED"] = str(seed)
    # Every build appends each newly interpreted guest address here once.
    env["GCNLLR_INTERPRETER_MANIFEST"] = str(out / "interpreter.jsonl")
    # Exit records (hitches.json, frame-costs.json; link-events.json for
    # linked handhelds) name the session explicitly.
    env["GCNLLR_SESSION_DIRECTORY"] = str(out)
    prepare_title_media(profile, out, inputs, original, disc, device_cache, env, enabled)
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
    env.pop("GBARECOMP_HANDHELD_ASPECT", None)
    if PROFILE["application"].get("handheld_widescreen"):
        if handheld_aspect not in ("off", "fit", "16:9", "21:9", "32:9"):
            raise ValueError("Unsupported handheld aspect ratio.")
        env["GBARECOMP_HANDHELD_ASPECT"] = handheld_aspect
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
    env.pop("GCNLLR_HANDHELD_MASK", None)
    if handheld_mask is not None:
        if netplay or not link or (handheld_mask != 'pad' and not 0 <= handheld_mask < (1 << link['ports'])):
            raise ValueError("Invalid local GBA mask for this session.")
        env["GCNLLR_HANDHELD_MASK"] = str(handheld_mask)
    if link:
        if handheld_scale not in (1,2,3,4):
            raise ValueError("Invalid GBA resolution scale")
        env["GBARECOMP_HANDHELD_SCALE"] = str(handheld_scale)
        env["GBARECOMP_HANDHELD_INTERPOLATION"] = "120" if handheld_interpolation else "0"
    prepare_handhelds(host, disc, profile, env, work)
    env.pop("GBARECOMP_VISIBLE_PORT", None)
    if netplay_handhelds == "mine":
        env["GBARECOMP_VISIBLE_PORT"] = str(local_port)
        env["GCNLLR_HANDHELD_LAYOUT"] = str(profile / f"handheld-seat-{local_port+1}.cfg")
    controllers = profile / ("lan-controllers.cfg" if endpoint and env.get("GCNLLR_LAN_LAYOUT") else "controllers.cfg")
    if controllers.is_file() and receipt.get("controller_profiles"):
        env["GCNLLR_CONTROLLER_PROFILE"] = str(controllers)
    if diagnostics:
        env["GCNLLR_FRAME_TIMES"] = str(out / "frame-times.csv")
    write_json(out / "session.json", {"build": inputs, "command": command,
                                     "replay_environment": {name: env[name] for name in REPLAY_ENVIRONMENT
                                                            if name in env},
                                     "title_mods": enabled,
                                     "debug_port": port, "fit_to_screen": widescreen and not fixed_aspect,
                                     "widescreen_aspect": widescreen_aspect if widescreen else "off",
                                     "handheld_aspect": env.get("GBARECOMP_HANDHELD_ASPECT", "off"),
                                     "keyboard_mouse": bool(keyboard_mouse),
                                     "netplay": netplay is not None,
                                     "netplay_handhelds": netplay_handhelds,
                                     "netplay_blank_card_a": netplay_blank_card,
                                     "netplay_input_playback": str(netplay_input) if netplay_input else None,
                                     "netplay_aspect": netplay_aspect if netplay else None,
                                     "requested_efb_scale": env.get("GCNLLR_EFB_SCALE", "1"),
                                     "frame_interpolation": bool(interpolation_fps),
                                     "interpolation_fps": interpolation_fps, "accepted": False})
    if netplay_pipe and (netplay is None or os.name != "nt"):
        raise ValueError("A launcher match pipe needs a Windows netplay match.")
    with (out / "run.log").open("xb") as log:
        flags = getattr(subprocess, "CREATE_NO_WINDOW", 0)
        options = {}
        if endpoint:
            endpoint.prepare(env, options)
            if env.get("GCNLLR_AUDIO_OUTPUT") == "none" and "--mute" not in command:
                command.append("--mute")
            options["endpoint"] = endpoint
        if netplay_pipe:
            # Only the match pipe (plus the standard handles) reaches the game.
            info = subprocess.STARTUPINFO()
            info.lpAttributeList = {"handle_list": list(netplay_pipe)}
            options["startupinfo"] = info
        code = run_logged(command, log, cwd=out, env=env, creationflags=flags, **options)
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

def play(work: Path, bios: Path | None, disc: Path, profile: Path, port: int, *,
         background: bool, diagnostics: bool, fit_to_screen: bool, efb_scale: int | None = None,
         title_mods=(),
         interpolation_fps: int | None = None, netplay: list[str] | None = None, netplay_handhelds: str | None = None,
         widescreen_aspect: str = "fit", handheld_aspect: str = "fit", handheld_mask: int | str | None = None, handheld_scale: int = 1, handheld_interpolation: bool = False, netplay_aspect: str = "16:9",
         keyboard_mouse: str | None = None, cards: list[str] | None = None,
         netplay_input: Path | None = None, netplay_blank_card: bool = False, recipe_seed: bool = True,
         netplay_pipe: list[int] | None = None) -> int:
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
                def launch(endpoint=None):
                    secondary = endpoint is not None and endpoint.index > 1
                    directory = profile / f"GameCube{endpoint.index}" if secondary else profile
                    if secondary:
                        directory.mkdir(exist_ok=True)
                    control = port
                    if secondary and port:
                        control = port + endpoint.index - 1 if background and port + endpoint.index <= 65536 else 0
                    return play_recompcore(work, receipt, bios, disc, directory, session, control,
                                       background=background, diagnostics=diagnostics,
                                       fit_to_screen=fit_to_screen, efb_scale=efb_scale,
                                       title_mods=title_mods, endpoint=endpoint,
                                       interpolation_fps=interpolation_fps, netplay=netplay, netplay_handhelds=netplay_handhelds,
                                       widescreen_aspect=widescreen_aspect, handheld_aspect=handheld_aspect,
                                       handheld_mask=handheld_mask, handheld_scale=handheld_scale, handheld_interpolation=handheld_interpolation,
                                       netplay_aspect=netplay_aspect,
                                       keyboard_mouse=keyboard_mouse, cards=None if secondary else cards,
                                       netplay_input=netplay_input, netplay_blank_card=netplay_blank_card,
                                       recipe_seed=recipe_seed, netplay_pipe=netplay_pipe)
                if not netplay and "title.local-lan" in title_mods:
                    count = int(os.environ.get("GCNLLR_LAN_COUNT", "2"))
                    if not 2 <= count <= 8:
                        raise ValueError("Local LAN needs 2 to 8 GameCubes.")
                    prepare_link_cards(profile, cards, count)
                    code = play_pair(launch) if count == 2 else play_hub(launch, count)
                else:
                    code = launch()
            else:
                raise ValueError("Build the native player runtime before playing.")
            if code:
                raise RuntimeError(f"Runtime exited with code {code}. See sessions/{session}/run.log.")
        return 0
    except (OSError, ValueError, RuntimeError, KeyError) as error:
        (profile / "play-error.log").write_text(f"{error}\n", encoding="utf-8")
        return 6 if isinstance(error, DiscImportError) else 1


def replay_command(executable: Path, ipl: Path | None, disc: Path | None, profile: Path, device_cache: Path,
                   recording: Path, module: str | None, *, until_field: int | None = None,
                   paced_from_field: int | None = None, verify_full: bool = False, hidden: bool = False,
                   mute: bool = False, unpaced: bool = False, inputs_only: bool = False) -> list[str]:
    """The native replay command: Play's command for the same build and disc,
    playing <recording>/replay instead of recording. No memory card or SRAM
    path is passed (the recorded media are used, volatile) and no debug port."""
    command = [str(executable), *([str(ipl)] if ipl else []), "--play" if disc is not None else "--menu"]
    if disc is not None:
        command.extend(("--disc", str(disc)))
    command.extend(("--graphics", str(profile), str(device_cache)))
    if module:
        command.extend(("--module", str(module)))
    command.extend(("--session-replay", str(recording / "replay")))
    if until_field is not None:
        command.extend(("--replay-until-field", str(until_field)))
    if paced_from_field is not None:
        command.extend(("--replay-paced-from-field", str(paced_from_field)))
    if verify_full:
        command.append("--replay-verify-full")
    if inputs_only:
        command.append("--replay-inputs-only")
    if hidden:
        command.append("--hidden")
    if mute:
        command.append("--mute")
    if unpaced:
        command.append("--unpaced")
    return command


def recorded_environment(meta: dict) -> dict[str, str]:
    """The guest-affecting settings the recording ran with."""
    if isinstance(meta.get("replay_environment"), dict):
        return {name: str(value) for name, value in meta["replay_environment"].items() if name in REPLAY_ENVIRONMENT}
    # Sessions written before replay_environment: the view settings session.json kept.
    env = {"GCNLLR_FRAME_INTERPOLATION": str(meta.get("interpolation_fps", 0))}
    aspect = meta.get("widescreen_aspect", "off")
    if aspect != "off":
        env["GCNLLR_DISPLAY_FILL_WINDOW"] = "1"
        if PROFILE.get("display_pixel_aspect_address"):
            env["GCNLLR_DISPLAY_PIXEL_ASPECT"] = PROFILE["display_pixel_aspect_address"]
        if aspect != "fit":
            env["GCNLLR_DISPLAY_ASPECT"] = aspect
    return env


def replay(work: Path, bios: Path | None, disc: Path | None, profile: Path, recording: Path, *,
           until_field: int | None = None, paced_from_field: int | None = None, verify_full: bool = False,
           hidden: bool = False, mute: bool = False, unpaced: bool = False,
           empty_render_cache: bool = False, inputs_only: bool = False) -> int:
    """Replay one recorded Gameplay Diagnostics session and verify every field.

    inputs_only plays the recorded inputs on a different build (another
    executable or mod plan): the first divergence is reported once, playback
    continues and replay-result.json counts divergent parts (exit 3).

    Staging matches Play (verified build closure, original IPL and disc, the
    title's recipe seed) but in a new profile directory, never the recording
    player's. Writes <profile>/sessions/replay-<id>/ with run.log, the exit
    records (hitches.json, frame-costs.json), replay-result.json and, on a
    divergence, replay-divergence.json. Returns:
      0 (REPLAY_COMPLETE)    every recorded field replayed and verified
      1 (REPLAY_HOST_FAILURE) the runtime failed or ended without a replay result
      2 (REPLAY_FAILED)      refused (identity, format, disc), corrupt recording,
                             or diverged (strict playback)
      3 (REPLAY_DIVERGED)    inputs-only playback replayed with a divergence
      4 (REPLAY_INCOMPLETE)  stopped before the recording ended (window closed,
                             development intervention); nothing diverged
    title.py returns REPLAY_NOT_STARTED (5) when staging fails before the
    runtime starts (this function raises then)."""
    recording = recording.resolve(strict=True)
    if not (recording / "replay" / "session.replay").is_file():
        raise ValueError(f"{recording} has no Gameplay Diagnostics recording (replay/session.replay).")
    meta_path = recording / "session.json"
    meta = json.loads(meta_path.read_text(encoding="utf-8")) if meta_path.is_file() else {}
    if meta.get("netplay"):
        raise ValueError("Netplay matches replay through netplay input playback, not title.py replay.")
    for name, value in (("--until-field", until_field), ("--paced-from-field", paced_from_field)):
        if value is not None and value < 1:
            raise ValueError(f"{name} must be a positive field number.")
    profile = profile.resolve()
    owner = recording.parent.parent
    if profile == owner or owner in profile.parents or profile == recording or recording in profile.parents:
        raise ValueError("Choose a new replay profile directory outside the recording player's profile.")
    recorded = meta.get("command") or []
    if disc is None and "--disc" in recorded:
        disc = Path(recorded[recorded.index("--disc") + 1])
    profile.mkdir(parents=True, exist_ok=True)
    name = f"replay-{uuid4().hex}"
    with lock_file(profile / "game.lock", "This replay profile is already in use."):
        receipt = load_receipt(work)
        if receipt.get("runtime") != "recompcore":
            raise ValueError("Build the native player runtime before replaying.")
        host = json.loads(Path(receipt["native_host"]).read_text(encoding="utf-8"))
        module = receipt.get("native_module")
        inputs = workflow.artifact_closure(Path(receipt["native_host"]), Path(module) if module else None)
        if bios is None and host["configuration"].get("boot")!="hle" and len(recorded)>1:
            bios=Path(recorded[1])
        original=boot_input(host,bios,inputs)
        if PROFILE.get("input", {}).get("kind", "disc") == "ipl":
            raise ValueError("Firmware-only sessions are not recorded.")
        if disc is None:
            raise ValueError("Choose your original disc image")
        disc, inputs["disc"] = import_disc(disc, PROFILE, receipt.get('disc_content'), profile)
        out = workflow.prepare_session(profile, name, fresh=True)["session"]
        # Replays create a new render cache each; keep this profile bounded.
        retain_replays(profile, keep=name)
        device_cache = profile / "display-cache"
        device_cache.mkdir(exist_ok=True)
        executable = Path(inputs["executable"]["path"])
        seed = None
        if not empty_render_cache:
            recipe_inputs = host.get("renderer_recipe_abi_inputs") or {}
            seed = pipeline_cache_seed(executable, device_cache, runtime_abi=host.get("renderer_recipe_abi"),
                                       variant=recipe_inputs.get("variant"),
                                       known_variants=host.get("renderer_recipe_variants"),
                                       portable=host.get("configuration", {}).get("graphics", "aurora") == "aurora")
        command = replay_command(executable, original, disc, profile, device_cache, recording,
                                 inputs.get("module", {}).get("path"), until_field=until_field,
                                 paced_from_field=paced_from_field, verify_full=verify_full,
                                 hidden=hidden, mute=mute, unpaced=unpaced, inputs_only=inputs_only)
        from common import environment, write_json
        env = environment(out, playback=not mute)
        for variable in (*REPLAY_ENVIRONMENT, "GCNLLR_PIPELINE_CACHE_SEED", "GCNLLR_CONTROLLER_PROFILE",
                         "GCNLLR_MOUSE_SENSITIVITY_FILE", "GCNLLR_TEST_INPUT_SCRIPT", "GCNLLR_FRAME_TIMES",
                         "GCNLLR_DISC_PREFETCH_PLAN"):
            env.pop(variable, None)
        env.update(recorded_environment(meta))
        prepare_handhelds(host, disc, profile, env, work)
        env.setdefault("GCN_WINDOW_TITLE", PROFILE["name"])
        if seed is not None:
            env["GCNLLR_PIPELINE_CACHE_SEED"] = str(seed)
        env["GCNLLR_DEVICE_CACHE_DIRECTORY"] = str(device_cache)
        env["GCNLLR_INTERPRETER_MANIFEST"] = str(out / "interpreter.jsonl")
        env["GCNLLR_SESSION_DIRECTORY"] = str(out)
        prepare_title_media(profile, out, inputs, original, disc, device_cache, env,
                            env.get("GCNLLR_TITLE_MODS", "").split(","))
        env["GCNLLR_FRAME_TIMES"] = str(out / "frame-times.csv")
        env["GCNLLR_NATIVE_CAPTURE"] = "1"
        env["SDL_WINDOW_ACTIVATE_WHEN_SHOWN"] = "0" if hidden else "1"
        prefetch = PROFILE["application"].get("prefetch_plan")
        if prefetch:
            env["GCNLLR_DISC_PREFETCH_PLAN"] = str(ROOT / prefetch)
        write_json(out / "session.json", {"build": inputs, "command": command, "replay_of": str(recording),
                                         "replay_environment": recorded_environment(meta),
                                         "empty_render_cache": empty_render_cache})
        with (out / "run.log").open("xb") as log:
            flags = getattr(subprocess, "CREATE_NO_WINDOW", 0)
            code = subprocess.run(command, cwd=out, env=env, stdout=log,
                                  stderr=subprocess.STDOUT, creationflags=flags).returncode
    result = out / "replay-result.json"
    summary = json.loads(result.read_text(encoding="utf-8")) if result.is_file() else {}
    if not summary:
        # The runtime stopped before it opened the recording (or wrote no
        # verdict): a host failure, whatever status it exited with.
        print(f"Replay did not report a result (runtime exit {code}); see {out / 'run.log'}", file=sys.stderr)
        return REPLAY_HOST_FAILURE
    print(f"Replay {summary.get('outcome', 'did not report')}: {summary.get('fields_verified', 0)} field(s) "
          f"verified; exit {code}; see {out}", file=sys.stderr)
    return code
