# SPDX-License-Identifier: MIT
"""Read-only GameCube image import for Play and replay."""
import hashlib
import json
import os
import subprocess
import tempfile
from pathlib import Path

CHUNK = 1 << 20
DISC_SIZE = 1459978240
# The launcher stages the pinned recomp-image-core reader beside its executable.
TOOL = "gcnllr-disc-image" + (".exe" if os.name == "nt" else "")


def read_exact(source, size):
    data = source.read(size)
    if len(data) != size:
        raise ValueError("Incomplete GameCube disc image.")
    return data


def content_digest(image, ranges):
    # The build supplies all boundaries. A damaged input cannot redefine them.
    digest = hashlib.sha256()
    for start, end in ranges:
        image.seek(start)
        while start < end:
            data = read_exact(image, min(end - start, CHUNK))
            digest.update(data)
            start += len(data)
    return digest.hexdigest()


def image_tool():
    tool = Path(__file__).resolve().parents[2] / TOOL
    if not tool.is_file():
        raise ValueError("This installation is missing its GameCube disc reader: " + str(tool))
    return tool


def run_tool(*arguments):
    """GCM, GameCube CISO, GCZ, WIA, RVZ and NKit are decoded by recomp-image-core."""
    result = subprocess.run([str(image_tool()), *map(str, arguments)], capture_output=True,
                            text=True, encoding="utf-8", errors="replace",
                            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    if result.returncode:
        raise ValueError(result.stderr.strip() or "Unsupported GameCube disc image.")
    try:
        return json.loads(result.stdout)
    except ValueError as error:
        raise ValueError("The GameCube disc reader returned no description.") from error


def describe(path):
    return run_tool("describe", path)


def verify(path, title, content):
    import workflow_support as workflow
    if not content:
        return workflow.validate_original_identity(path, title)
    if path.stat().st_size != title.get("disc_size", DISC_SIZE):
        raise ValueError("Incomplete GameCube image.")
    identity = workflow.identity(path)
    if identity["sha256"] != title["disc_sha256"]:
        with path.open("rb") as image:
            if (content["original"] != title["disc_sha256"] or not content["ranges"] or
                    content_digest(image, content["ranges"]) != content["sha256"]):
                raise ValueError("The game files or revision differ from the supported disc.")
    # Preserve the actual mounted SHA-256 for netplay and recordings.
    return identity


def import_disc(path, title, content, profile):
    """Called under the profile lock. Never replace the player's input."""
    total = title.get("disc_size", DISC_SIZE)
    info = path.stat()
    image = describe(path)
    # Some titles were generated from an original compact ISO. Its FST
    # addresses refer to the compact layout. Restoring the full disc would
    # change those addresses. Only the exact declared input can use it.
    if (image["container"] == "nkit-iso" and info.st_size == total
            and total < image["size"] and total < DISC_SIZE):
        import workflow_support as workflow
        return path, workflow.validate_original_identity(path, title)
    plain = image["container"] == "gcm"
    if plain and (image["size"] == total or not content):
        return path, verify(path, title, content)
    if plain and image["size"] < content["ranges"][-1][1]:
        raise ValueError("The image ends before the last game file.")
    folder = profile / "disc-cache"
    folder.mkdir(exist_ok=True)
    key = hashlib.sha256(str((path, info.st_size, info.st_mtime_ns, total)).encode()).hexdigest()
    cached = folder / (key + ".iso")
    if cached.is_file():
        try:
            return cached, verify(cached, title, content)
        except ValueError:
            pass  # Recreate a damaged cache entry from the original.
    descriptor, name = tempfile.mkstemp(dir=folder)
    os.close(descriptor)
    pending = Path(name)
    try:
        # NKit stamps are per user and shared with the launcher's admission check.
        stamps = profile / "disc-verification"
        stamps.mkdir(exist_ok=True)
        run_tool("expand", path, total, pending, stamps)
        identity = verify(pending, title, content)
        pending.replace(cached)
        identity["path"] = str(cached.resolve())
        return cached, identity
    finally:
        pending.unlink(missing_ok=True)
