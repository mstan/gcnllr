#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Join a session's bounded hitch record to every long presentation interval.

Loading exclusions must be explicit present ranges (--loading FIRST:LAST),
not inferred from a stall, absent drawing or disk activity. Background compile,
writer-side cache maintenance and held fields are context, not proof that they
caused an interval.
"""
import argparse
import csv
import json
from pathlib import Path

DIRECT = {'specialized_pipeline_wait', 'general_variant_wait', 'frame_slot_wait',
          'staging_wait', 'copy_readback', 'materialization', 'segment_submit',
          'texture_decode', 'texture_upload', 'disc_io', 'audio_throttle'}


def covered(intervals):
    total = 0
    last = None
    for begin, end in sorted(intervals):
        if last is None or begin > last:
            total += end - begin
            last = end
        elif end > last:
            total += end - last
            last = end
    return total


def report(session, *, threshold_ms=25, native_fps=59.94, loading=()):
    dump = json.loads((session / 'hitches.json').read_text(encoding='utf-8'))
    events = dump['events']
    with (session / 'frame-times.csv').open(newline='', encoding='utf-8') as source:
        frames = list(csv.DictReader(source))
    findings = []
    period = 1e9 / native_fps
    for before, after in zip(frames, frames[1:]):
        begin, end = int(before['time_ns']), int(after['time_ns'])
        duration = end - begin
        if duration <= threshold_ms * 1e6:
            continue
        present = int(after['frame'])
        excluded = any(first <= present <= last for first, last in loading)
        related = [e for e in events if e['time_ns'] <= end and
                   e['time_ns'] + e['duration_ns'] >= begin]
        direct = [e for e in related if e['cause'] in DIRECT]
        explain = covered([(max(begin, e['time_ns']), min(end, e['time_ns'] + e['duration_ns']))
                           for e in direct])
        status = 'loading' if excluded else 'attributed' if explain >= max(0, duration-period) else 'unattributed'
        findings.append(dict(present=present, begin_ns=begin, end_ns=end,
                             interval_ms=duration/1e6, attributed_ms=explain/1e6,
                             status=status, causes=sorted({e['cause'] for e in direct}),
                             events=related))
    return dict(version=1, threshold_ms=threshold_ms, native_fps=native_fps,
                loading_ranges=list(loading), ring_written=dump['written'],
                first_retained_event=dump['first_available'],
                outside_loading=sum(f['status'] != 'loading' for f in findings),
                attributed=sum(f['status'] == 'attributed' for f in findings),
                unattributed=sum(f['status'] == 'unattributed' for f in findings),
                intervals=findings, counters=dump.get('counters', []))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('session', type=Path)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--threshold-ms', type=float, default=25)
    parser.add_argument('--native-fps', type=float, default=59.94)
    parser.add_argument('--loading', action='append', default=[], metavar='FIRST:LAST')
    args = parser.parse_args()
    if args.threshold_ms <= 0 or args.native_fps <= 0:
        parser.error('threshold and cadence must be positive')
    loading = []
    for value in args.loading:
        try:
            first, last = map(int, value.split(':'))
            if first < 0 or last < first:
                raise ValueError
        except ValueError:
            parser.error('loading ranges use nonnegative FIRST:LAST')
        loading.append((first, last))
    result = report(args.session, threshold_ms=args.threshold_ms,
                    native_fps=args.native_fps, loading=loading)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, indent=2) + '\n', encoding='utf-8', newline='\n')
    print(json.dumps({key: result[key] for key in ('outside_loading', 'attributed', 'unattributed')}, indent=2))


if __name__ == '__main__':
    main()
