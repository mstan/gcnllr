# SPDX-License-Identifier: MIT
"""The cold bootstrap must reject missing/corrupt executed firmware evidence."""
import sys
from pathlib import Path
import unittest
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from reference_build import validate_handoff, validate_lowmem


class BootstrapEvidence(unittest.TestCase):
    def test_empty_and_truncated_vectors_are_rejected(self):
        for data in (b"", bytes(0x3000), bytes(0x2FFF)):
            with self.assertRaises(ValueError):
                validate_lowmem(data)

    def test_rfi_outside_syscall_vector_is_not_evidence(self):
        data = bytearray(0x3000)
        data[0x800:0x804] = bytes.fromhex("4c000064")
        with self.assertRaises(ValueError):
            validate_lowmem(data)
        data[0xC00:0xC04] = bytes.fromhex("4c000064")
        validate_lowmem(data)

    def test_dma_must_match_the_executed_bs1_image(self):
        reference = bytearray(0x820 + 0x16FFE0)
        reference[0x820:0x824] = bytes.fromhex("48000099")
        dma = reference[0x820:]
        validate_handoff(dma, reference)
        for invalid in (dma[:-1], bytes(len(dma))):
            with self.assertRaises(ValueError):
                validate_handoff(invalid, reference)


if __name__ == "__main__":
    unittest.main()
