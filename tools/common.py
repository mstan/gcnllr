# SPDX-License-Identifier: MIT
"""Storage, execution and identity shared by both build-selected runtimes."""
from __future__ import annotations
import hashlib
import json
import os
from pathlib import Path
import subprocess
import time
import sys

ROOT = Path(__file__).resolve().parents[1]

if not (ROOT / 'player-runtime.json').is_file():
    sys.path.insert(0, str(ROOT / 'external/shared-cores/recomp-platform-core'))

GX_COPY_MODES=('eager','resident','streamed','composed','gpu-owned-display','gpu-owned')


def read_title(path):
    # A packaged launcher contains only the player scripts and title data.
    if (ROOT / 'player-runtime.json').is_file():
        return json.loads(Path(path).read_text(encoding='utf-8-sig'))
    from recomp_project import read_manifest
    return read_manifest(path, format='json')


def resolve_gx_copies(graphics, choice='auto', *, direct_display_copy=False, game_state=False,
                      cpu_memory='guarded'):
    """The one EFB copy ownership default for every build path.

    Returns (mode, source). An explicit choice is returned as selected and the
    build validates it, failing loudly on a conflict. `auto` selects GPU-owned
    display and texture copies for Aurora, unless another selection of the same
    build requires eager copies: the software renderer, direct display copies,
    block-native checkpoints (game_state) and eager block-native CPU memory.
    Copy ownership is not netplay data; peers already agree on the exact
    executable, which carries this build-time choice."""
    if choice!='auto':
        if choice not in GX_COPY_MODES:raise ValueError('Unknown GX copy provider: %r'%(choice,))
        return choice,'selected'
    eager=graphics!='aurora' or direct_display_copy or game_state or cpu_memory!='guarded'
    return ('eager' if eager else 'gpu-owned'),'default'


def default_gx_copy_mode(graphics, choice='auto', **context):
    """The effective copy mode only; see resolve_gx_copies."""
    return resolve_gx_copies(graphics, choice, **context)[0]


def work_root(value: str | Path) -> Path:
    path = Path(value).expanduser().resolve()
    path.mkdir(parents=True, exist_ok=True)
    return path


def environment(work: Path, *, playback: bool = False) -> dict[str, str]:
    env = dict(os.environ)
    for name, leaf in {"TEMP": "temp", "TMP": "temp", "TMPDIR": "temp",
                       "CCACHE_DIR": "cache/ccache", "SCCACHE_DIR": "cache/sccache",
                       "__GL_SHADER_DISK_CACHE_PATH": "cache/nvidia",
                       "MESA_SHADER_CACHE_DIR": "cache/mesa", "DXVK_STATE_CACHE_PATH": "cache/dxvk",
                       "XDG_CACHE_HOME": "cache", "XDG_DATA_HOME": "data",
                       "APPDATA": "data/roaming", "LOCALAPPDATA": "data/local",
                       "CARGO_HOME": "cache/cargo", "RUSTUP_HOME": "cache/rustup"}.items():
        directory = work / leaf
        directory.mkdir(parents=True, exist_ok=True)
        env[name] = str(directory)
    env.update(PYTHONDONTWRITEBYTECODE="1", PYTHONUNBUFFERED="1",
               GCNLLR_WORK_ROOT=str(work), GCN_AUDIO="1" if playback else "0")
    if playback:
        env.pop("SDL_AUDIODRIVER", None)
    else:
        env["SDL_AUDIODRIVER"] = "dummy"
    if os.name == "nt" and not (ROOT/'player-runtime.json').is_file():
        # Avoid MSYS path-rewriting shims when invoking native tools.
        tools=Path(env.get('SystemDrive','C:')+'/')/'msys64/mingw64/bin'
        env["PATH"] = str(tools) + os.pathsep + env.get("PATH", "")
    return env


def digest(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            h.update(block)
    return h.hexdigest()


def write_json(path: Path, value: object) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    pending = path.with_suffix(path.suffix + ".tmp")
    pending.write_text(json.dumps(value, indent=2) + "\n", encoding="utf-8")
    pending.replace(path)


def run(command: list, *, env: dict, log: Path, cwd: Path = ROOT,
        allow_failure: bool = False) -> subprocess.CompletedProcess:
    log.parent.mkdir(parents=True, exist_ok=True)
    print(f"{log.stem}: {' '.join(map(str, command))}", flush=True)
    start = time.monotonic()
    flags = getattr(subprocess, "NORMAL_PRIORITY_CLASS", 0)
    with log.open("wb") as stream:
        process = subprocess.Popen(list(map(str, command)), env=env, cwd=cwd,
                                   stdout=stream, stderr=subprocess.STDOUT, creationflags=flags)
        try:
            while True:
                try:
                    code = process.wait(timeout=30)
                    break
                except subprocess.TimeoutExpired:
                    print(f"{log.stem}: {time.monotonic()-start:.0f}s, log {log}", flush=True)
        except BaseException:
            process.terminate()
            process.wait()
            raise
    if code and not allow_failure:
        tail = log.read_text(encoding="utf-8", errors="replace").splitlines()[-35:]
        raise RuntimeError(f"Command failed ({code}); {log}\n" + "\n".join(tail))
    return subprocess.CompletedProcess(command, code)
