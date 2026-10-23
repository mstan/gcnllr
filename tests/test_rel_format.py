# SPDX-License-Identifier: MIT
from pathlib import Path
import struct
import sys
import unittest
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"tools"))
from rel_format import decompress,executable_sections


def fixture():
    data=bytearray(0xB0)
    def put(offset,value):struct.pack_into(">I",data,offset,value)
    for offset,value in [(0,7),(12,2),(16,0x4C),(28,3),(0x28,0x80),(0x2C,8),
                         (0x54,0x61),(0x58,8),(0x60,0x3C600000),(0x64,0x38630000),
                         (0x80,0),(0x84,0x90)]:put(offset,value)
    for offset,values in [(0x90,(0,202,1,0)),(0x98,(2,6,0,0x80000000)),
                          (0xA0,(4,4,0,0x80000000)),(0xA8,(0,203,0,0))]:
        struct.pack_into(">HBBI",data,offset,*values)
    return data


class RelInput(unittest.TestCase):
    def test_relocations_address_halfwords_without_moving_input(self):
        data=fixture();original=bytes(data)
        mid,sections=executable_sections(data)
        self.assertEqual(mid,7)
        self.assertEqual(sections[0].relocations,{0:6,4:4})
        self.assertEqual(sections[0].code,original[0x60:0x68])
        self.assertEqual(data,original)

    def test_invalid_extents_and_duplicate_relocations_are_rejected(self):
        invalid=[]
        data=fixture();struct.pack_into(">I",data,16,0xFFFFFFF0);invalid.append(data)
        data=fixture();struct.pack_into(">I",data,0x2C,7);invalid.append(data)
        data=fixture();data[0x93]=7;invalid.append(data)
        data=fixture();struct.pack_into(">HBBI",data,0xA0,0,6,0,0);invalid.append(data)
        invalid.extend([fixture()[:0xA7],b"",bytes(80)])
        for data in invalid:
            with self.subTest(data=bytes(data[:32]).hex()),self.assertRaises(ValueError):
                executable_sections(data)

    def test_yaz0_back_references_and_invalid_bounds(self):
        header=b"Yaz0"+struct.pack(">I",6)+bytes(8)
        self.assertEqual(decompress(header+b"\xE0ABC\x10\x02"),b"ABCABC")
        for data in [header+b"\x00\x10\x02",header+b"\xFFAB",
                     b"Yaz0"+struct.pack(">I",0xFFFFFFFF)+bytes(8)]:
            with self.assertRaises(ValueError):decompress(data)


if __name__=="__main__":unittest.main()
