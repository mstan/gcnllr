# SPDX-License-Identifier: MIT
"""Only replace an entire positive-counter SDK yield loop."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
from native_frame_wait import yield_loop  # noqa: E402


class FrameWait(unittest.TestCase):
    def test_signed_pending(self):
        # Synthetic instructions using the same r29 addressing form.
        self.assertEqual(yield_loop((0x48000101, 0x801d0000, 0x2c000000, 0x4181fff4),
                                    0x1000, 0x1100), (29, 0))

    def test_timebase_is_not_a_counter(self):
        self.assertIsNone(yield_loop((0x48000101, 0x7c0c42e6, 0x2c000000, 0x4181fff4),
                                     0x1000, 0x1100))

    def test_pointer_must_survive_call(self):
        self.assertIsNone(yield_loop((0x48000101, 0x80030000, 0x2c000000, 0x4181fff4),
                                     0x1000, 0x1100))


if __name__ == '__main__':
    unittest.main()
