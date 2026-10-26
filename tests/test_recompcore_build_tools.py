# SPDX-License-Identifier: MIT
"""The configured compiler may differ from a bare cache/PATH name."""
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
from recompcore_build import configured_tools


class ConfiguredTools(unittest.TestCase):
    def test_resolved_cmake_metadata_wins_over_bare_cache_and_path(self):
        with tempfile.TemporaryDirectory() as temporary:
            root=Path(temporary)
            metadata=root/'CMakeFiles/4.4.3';metadata.mkdir(parents=True)
            c=root/'actual-c.exe';c.write_bytes(b'compiler C')
            cxx=root/'actual-cxx.exe';cxx.write_bytes(b'compiler CXX')
            ninja=root/'ninja.exe';ninja.write_bytes(b'build tool')
            for language,path in [('C',c),('CXX',cxx)]:
                (metadata/('CMake'+language+'Compiler.cmake')).write_text(
                    'set(CMAKE_'+language+'_COMPILER "'+path.as_posix()+'")\n')
            cache=root/'CMakeCache.txt'
            cache.write_text('CMAKE_C_COMPILER:UNINITIALIZED=clang\n'
                'CMAKE_CXX_COMPILER:UNINITIALIZED=clang++\n'
                'CMAKE_CACHE_MAJOR_VERSION:INTERNAL=4\nCMAKE_CACHE_MINOR_VERSION:INTERNAL=4\n'
                'CMAKE_CACHE_PATCH_VERSION:INTERNAL=3\nCMAKE_MAKE_PROGRAM:FILEPATH='+ninja.as_posix()+'\n')
            files=configured_tools(root,{'PATH':''})
            self.assertIn(c.resolve(),files);self.assertIn(cxx.resolve(),files)
            self.assertIn(metadata/'CMakeCXXCompiler.cmake',files)
            self.assertIn(ninja.resolve(),files)
            (metadata/'CMakeCXXCompiler.cmake').write_text('set(CMAKE_CXX_COMPILER "clang++")\n')
            with self.assertRaises(ValueError):configured_tools(root,{'PATH':''})


if __name__=='__main__':unittest.main()
