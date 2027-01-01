# SPDX-License-Identifier: MIT
"""CMake arguments for the compiler environment selected by gc-wii-core."""
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'external/shared-cores/recomp-platform-core'))
import recomp_build as plans
from recomp_toolchain import cmake_compiler_args, cmake_compilers, executable, host_cmake


def selected_cmake(env):
    program, _ = host_cmake(env.get('CMAKE', 'cmake'), minimum='3.25', env=env)
    return str(program)


def compiler_args(env):
    return cmake_compiler_args(cc=env.get('CC', 'cc'), cxx=env.get('CXX', 'c++'))
