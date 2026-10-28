# SPDX-License-Identifier: MIT
"""Pure calculations for fixed-work BIOS measurements; never launches a runtime."""
from __future__ import annotations


EXECUTION_ERRORS = ('cpu_interpreter_instructions', 'native_misses',
                    'unsupported_instructions', 'unsupported_io', 'failed')


def require_native(execution, audio):
    if any(execution[k] for k in EXECUTION_ERRORS) or audio['failed'] or \
            audio['dsp_interpreter_instructions'] or audio.get('dsp_native_misses', 0):
        raise ValueError('Native execution failed or used fallback')
    if audio['dsp_provider'] not in ('native-hle', 'native-aot'):
        raise ValueError('Unknown native DSP provider')
    if audio['dsp_provider'] == 'native-aot' and \
            (not audio.get('dsp_native_instructions') or not audio.get('dsp_native_bindings')):
        raise ValueError('DSP AOT did not execute bound native code')


def fixed_work(first, last, expected_fields):
    """Count guest work, not host presents; reject incomplete/changed intervals."""
    for sample in (first, last):
        require_native(sample['execution'], sample['audio'])
    seconds = last['host_time'] - first['host_time']
    cpu = last['process_cpu_seconds'] - first['process_cpu_seconds']
    start, end = first['execution'], last['execution']
    fields = end['fields'] - start['fields']
    cycles = end['cycles'] - start['cycles']
    draws = end['draws'] - start['draws']
    pcm = last['audio']['pcm_frames'] - first['audio']['pcm_frames']
    if fields != expected_fields or fields <= 0 or seconds <= 0 or cpu < 0 or \
            cycles <= 0 or draws <= 0 or pcm <= 0:
        raise ValueError('Incomplete or non-advancing fixed-work interval')
    return dict(seconds=seconds, fields=fields, cycles=cycles, draws=draws,
                pcm_frames=pcm, process_cpu_seconds=cpu,
                vi_fields_per_second=fields / seconds,
                process_cpu_ms_per_field=1000 * cpu / fields,
                guest_clock_ratio=cycles / seconds / 486000000,
                qualification='Rendered fixed guest-field BIOS work with emulated audio; '
                'not gameplay headroom or paced audio-delivery qualification')
