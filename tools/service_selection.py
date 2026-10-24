# SPDX-License-Identifier: MIT
"""Build-time provider groups; the optimized implementations remain intact."""
from __future__ import annotations
from pathlib import Path

GROUPS = ("graphics", "firmware", "clock")


def add_service_options(parser, default_dsp="lle"):
    parser.add_argument("--lle", action="append", choices=GROUPS, default=[], metavar="GROUP",
                        help="Replace an optimized service group with its LLE providers (repeatable)")
    parser.add_argument("--dsp",choices=("lle","aot"),default=default_dsp,help="DSP execution provider (native CLI defaults to AOT; reference defaults to LLE)")
    parser.add_argument("--dsp-aot-dir",type=Path,help="Private generated DSP AOT catalog")


def resolve_dsp(profile, requested):
    return requested if requested is not None else "aot" if profile=="machine-native" else "lle"


def selection(native: bool, lle=()) -> dict[str, str]:
    unknown = set(lle) - set(GROUPS)
    if unknown:
        raise ValueError(f"Unknown service groups: {sorted(unknown)}")
    if lle and not native:
        raise ValueError("--lle selects alternatives within the machine-native profile")
    return {group: "LLE" if not native or group in lle else "HLE" for group in GROUPS}


def variant_suffix(lle=()) -> str:
    selection(True, lle)  # validate before constructing paths
    return "-optimized"+"".join("-lle-"+group for group in GROUPS if group in lle)
