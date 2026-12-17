# SPDX-License-Identifier: MIT
"""Read-only GameCube image import for Play and replay."""
import hashlib
import json
import os
import subprocess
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


def run_tool(*arguments, ranges=()):
    """GCM, GameCube CISO, GCZ, WIA, RVZ and NKit are decoded by recomp-image-core."""
    result = subprocess.run([str(image_tool()), *map(str, arguments)], capture_output=True,
                            input="".join(f"{a} {b}\n" for a, b in ranges),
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


class LogicalDisc:
    """Seekable reads of embedded client files, through the same decoder as Play."""
    def __init__(self, path, total, profile):
        self.path, self.total, self.stamps = path, total, profile / "disc-verification"
        self.position = 0

    def seek(self, offset):
        if not 0 <= offset <= self.total:
            raise ValueError("Invalid GameCube disc offset.")
        self.position = offset

    def read(self, size):
        if not 0 <= size <= self.total - self.position:
            raise ValueError("Invalid GameCube disc range.")
        if not size:
            return b""
        result = subprocess.run([str(image_tool()), "read", str(self.path), str(self.total),
                                 str(self.stamps), str(self.position), str(size)], capture_output=True,
                                creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        if result.returncode or len(result.stdout) != size:
            raise ValueError(result.stderr.decode("utf-8", "replace").strip() or "Incomplete GameCube disc read.")
        self.position += size
        return result.stdout


def import_disc(path, title, content, profile):
    """Validate the drive's logical bytes and preserve the selected path."""
    total = title.get("disc_size", DISC_SIZE)
    image = describe(path)
    ranges = content["ranges"] if content else ()
    if image["container"] == "gcm" and image["size"] < total:
        if not ranges or image["size"] < ranges[-1][1]:
            raise ValueError("The image ends before the last game file.")
    if image["container"] == "gcm" and not content and image["size"] != total:
        raise ValueError("Incomplete GameCube image.")
    stamps = profile / "disc-verification"
    stamps.mkdir(exist_ok=True)
    result = run_tool("digest", path, total, stamps, ranges=ranges)
    if result["sha256"] != title["disc_sha256"]:
        if (not ranges or content["original"] != title["disc_sha256"] or
                result["content"] != content["sha256"]):
            raise ValueError("The game files or revision differ from the supported disc.")
    # Netplay and recordings identify all logical bytes, including padding.
    return path, {"path": str(path.resolve()), "sha256": result["sha256"]}
