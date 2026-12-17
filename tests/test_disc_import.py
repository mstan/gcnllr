# SPDX-License-Identifier: MIT
"""Play's disc admission policy over the recomp-image-core reader (reader mocked)."""
import hashlib
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import disc_import

SIZE = 4096
ORIGINAL = bytes(range(256)) * (SIZE // 256)


def title():
    return {"disc_size": SIZE, "disc_sha256": hashlib.sha256(ORIGINAL).hexdigest()}


class Reader:
    """Stands in for gcnllr-disc-image: describes a container and writes its logical disc."""

    def __init__(self, container, logical):
        self.container, self.logical, self.expansions = container, logical, 0

    def __call__(self, command, path, *rest):
        if command == "expand":
            total, output, stamps = rest
            self.stamps = stamps
            self.expansions += 1
            Path(output).write_bytes(self.logical[:total].ljust(total, b"\0"))
        return {"container": self.container, "nkit": self.container.startswith("nkit"),
                "size": len(self.logical)}


class DiscImport(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.root = Path(self.temporary.name)
        self.profile = self.root / "profile"
        self.profile.mkdir()

    def tearDown(self):
        self.temporary.cleanup()

    def image(self, name, data):
        path = self.root / name
        path.write_bytes(data)
        return path

    def test_full_size_plain_image_is_read_in_place(self):
        path = self.image("game.iso", ORIGINAL)
        reader = Reader("gcm", ORIGINAL)
        with patch.object(disc_import, "run_tool", reader):
            mounted, identity = disc_import.import_disc(path, title(), None, self.profile)
        self.assertEqual(mounted, path)
        self.assertEqual(identity["sha256"], title()["disc_sha256"])
        self.assertEqual(reader.expansions, 0)
        self.assertFalse((self.profile / "disc-cache").exists())

    def test_container_expands_once_into_the_cache_as_the_same_disc(self):
        for container in ("rvz", "gcz", "wia", "gamecube-ciso", "nkit-iso", "nkit-rvz"):
            with self.subTest(container=container):
                path = self.image("game." + container, b"packed-" + container.encode())
                reader = Reader(container, ORIGINAL)
                with patch.object(disc_import, "run_tool", reader):
                    mounted, identity = disc_import.import_disc(path, title(), None, self.profile)
                    again, _ = disc_import.import_disc(path, title(), None, self.profile)
                self.assertEqual(mounted.parent, self.profile / "disc-cache")
                self.assertEqual(again, mounted)
                self.assertEqual(reader.expansions, 1)
                self.assertEqual(reader.stamps, self.profile / "disc-verification")
                self.assertEqual(identity["sha256"], title()["disc_sha256"])
                self.assertEqual(path.read_bytes(), b"packed-" + container.encode())
                self.assertEqual(sorted(p.suffix for p in mounted.parent.iterdir()).count(".iso"),
                                 len(list(mounted.parent.iterdir())))

    def test_damaged_cache_entry_is_recreated_from_the_original(self):
        path = self.image("game.rvz", b"packed")
        reader = Reader("rvz", ORIGINAL)
        with patch.object(disc_import, "run_tool", reader):
            mounted, _ = disc_import.import_disc(path, title(), None, self.profile)
            mounted.write_bytes(b"\0" * SIZE)
            disc_import.import_disc(path, title(), None, self.profile)
        self.assertEqual(reader.expansions, 2)
        self.assertEqual(mounted.read_bytes(), ORIGINAL)

    def test_other_disc_fails_and_leaves_no_partial_cache(self):
        path = self.image("other.rvz", b"packed")
        with patch.object(disc_import, "run_tool", Reader("rvz", bytes(SIZE))):
            with self.assertRaises(ValueError):
                disc_import.import_disc(path, title(), None, self.profile)
        self.assertEqual(list((self.profile / "disc-cache").iterdir()), [])

    def test_reader_failure_is_reported(self):
        path = self.image("broken.rvz", b"packed")

        def failing(*_):
            raise ValueError("RVZ file header hash does not match")
        with patch.object(disc_import, "run_tool", failing):
            with self.assertRaisesRegex(ValueError, "header hash"):
                disc_import.import_disc(path, title(), None, self.profile)

    def test_short_plain_image_must_reach_the_last_game_file(self):
        content = {"original": title()["disc_sha256"], "ranges": [[0, SIZE]], "sha256": "0" * 64}
        path = self.image("trimmed.iso", ORIGINAL[:SIZE // 2])
        with patch.object(disc_import, "run_tool", Reader("gcm", ORIGINAL[:SIZE // 2])):
            with self.assertRaisesRegex(ValueError, "ends before the last game file"):
                disc_import.import_disc(path, title(), content, self.profile)

    def test_missing_reader_is_a_loud_error(self):
        with patch.object(disc_import, "TOOL", "gcnllr-disc-image-missing"):
            with self.assertRaisesRegex(ValueError, "missing its GameCube disc reader"):
                disc_import.describe(self.image("game.iso", ORIGINAL))


if __name__ == "__main__":
    unittest.main()
