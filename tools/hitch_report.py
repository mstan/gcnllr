#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Join a session's bounded hitch record to every long presentation interval.

Inputs, all from one session directory:
- hitches.json (required): the always-on event ring the runtime writes at exit.
- frame-costs.json (optional): per-field host phase costs, disc I/O, draws,
  copies and the active-video scanout time of each retained field.
- frame-times.csv (optional): host present times, written only when the
  launcher sets GCNLLR_FRAME_TIMES (title.py play without --no-diagnostics). Without it, intervals are
  measured between field scanouts in frame-costs.json.

Every interval over the threshold is classified:
- boot: it ends at or before the first game scanout; never a hitch.
- loading: an explicit --loading range, or every field it covers drew nothing
  and completed no copy (loading_basis says which).
- attributed: blocking events (pipeline and variant waits, frame-slot and
  staging waits, readback, materialization, segment submit, texture work,
  disc I/O) cover it to within one native field.
- pacing: audio throttle, which is deliberate pacing rather than a stall,
  covers what blocking events do not.
- evicted: no event data is retained for its time because the ring wrapped;
  the retained window is stated in seconds.
- unattributed: anything else.
Background compile, cache maintenance and dropped frames are context only.
Hitch events, frame-times.csv and frame-costs.json all use the steady clock.
"""
import argparse
import bisect
import csv
import json
from pathlib import Path

DIRECT = {'specialized_pipeline_wait', 'general_variant_wait', 'frame_slot_wait',
          'staging_wait', 'copy_readback', 'materialization', 'segment_submit',
          'texture_decode', 'texture_upload', 'disc_io'}
PACING = {'audio_throttle'}
DROPPED = {'dropped_frame', 'held_field'}  # held_field: name before the event was redefined
# Only these causes carry a fallback reason in their detail.
REFUSAL_CAUSES = {'fallback_refusal', 'specialized_pipeline_wait'}
PHASES = ('host_ns', 'guest_ns', 'device_ns', 'gx_ns', 'gx_drain_ns', 'copy_ns', 'present_ns',
          'audio_present_ns', 'debug_ns', 'pacing_ns', 'netplay_ns')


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


def scanout_time(sample):
    """Active-video time of a field that presented a game framebuffer. Hidden
    firmware fields are observed too, but present nothing (address 0)."""
    timeline = sample.get('timeline') or {}
    return (timeline.get('scanout_time_ns') or 0) if timeline.get('scanout_xfb_address') else 0


def normalized_counters(counters):
    """Older dumps label every counter with a reason; keep it only where the
    detail is a fallback reason."""
    result = []
    for counter in counters:
        counter = dict(counter)
        if counter.get('cause') not in REFUSAL_CAUSES:
            counter.pop('reason', None)
        result.append(counter)
    return result


def window(times, wrapped):
    if not times:
        return {'wrapped': wrapped, 'first_time_ns': None, 'last_time_ns': None, 'seconds': 0.0}
    return {'wrapped': wrapped, 'first_time_ns': min(times), 'last_time_ns': max(times),
            'seconds': round((max(times) - min(times)) / 1e9, 3)}


def report(session, *, threshold_ms=25, native_fps=59.94, loading=()):
    session = Path(session)
    dump = json.loads((session / 'hitches.json').read_text(encoding='utf-8'))
    events = sorted(dump['events'], key=lambda event: event['time_ns'])
    starts = [event['time_ns'] for event in events]
    longest = max((event['duration_ns'] for event in events), default=0)
    costs_path = session / 'frame-costs.json'
    costs = json.loads(costs_path.read_text(encoding='utf-8')) if costs_path.is_file() else None
    samples = sorted(costs['samples'], key=lambda sample: sample['time_ns']) if costs else []
    sample_times = [sample['time_ns'] for sample in samples]

    times_path = session / 'frame-times.csv'
    if times_path.is_file():
        with times_path.open(newline='', encoding='utf-8') as source:
            frames = [(int(row['frame']), int(row['time_ns'])) for row in csv.DictReader(source)]
        source_name, index_kind = 'frame-times.csv', 'present'
    elif costs is not None:
        frames = [(sample['field'], scanout_time(sample)) for sample in samples if scanout_time(sample)]
        frames.sort(key=lambda frame: frame[1])
        source_name, index_kind = 'frame-costs.json', 'field'
    else:
        raise FileNotFoundError(f'{session}: neither frame-times.csv nor frame-costs.json is present')

    # The first game scanout. A cost ring that lost its oldest fields cannot
    # name it, so the first measured present stands in.
    complete_costs = costs is not None and costs.get('first_available', 1) <= 1
    scanouts = [scanout_time(sample) for sample in samples if scanout_time(sample)]
    first_scanout = min(scanouts) if complete_costs and scanouts else (frames[0][1] if frames else 0)

    hitches_wrapped = dump.get('first_available', 1) > 1
    retained = {'hitch_events': window(starts, hitches_wrapped),
                'frame_costs': window(sample_times, bool(costs) and not complete_costs)}
    event_floor = retained['hitch_events']['first_time_ns'] if hitches_wrapped else None
    cost_floor = retained['frame_costs']['first_time_ns'] if costs and not complete_costs else None

    period = 1e9 / native_fps
    findings = []
    for (_, begin), (index, end) in zip(frames, frames[1:]):
        duration = end - begin
        if duration <= threshold_ms * 1e6:
            continue
        lower = bisect.bisect_left(starts, begin - longest)
        upper = bisect.bisect_right(starts, end)
        related = [event for event in events[lower:upper]
                   if event['time_ns'] + event['duration_ns'] >= begin]

        def cover(causes):
            return covered([(max(begin, event['time_ns']), min(end, event['time_ns'] + event['duration_ns']))
                            for event in related if event['cause'] in causes])
        explained, paced = cover(DIRECT), cover(DIRECT | PACING)
        fields = samples[bisect.bisect_right(sample_times, begin):bisect.bisect_right(sample_times, end)]
        finding = dict(present=index, index_kind=index_kind, begin_ns=begin, end_ns=end,
                       interval_ms=duration / 1e6, attributed_ms=explained / 1e6,
                       pacing_ms=(paced - explained) / 1e6,
                       causes=sorted({event['cause'] for event in related if event['cause'] in DIRECT}),
                       dropped_frames=sum(event['cause'] in DROPPED for event in related),
                       fields=[sample['field'] for sample in fields],
                       frame_costs_retained=cost_floor is None or begin >= cost_floor)
        if fields:
            finding.update(
                phase_ms={phase: sum(sample.get(phase, 0) for sample in fields) / 1e6 for phase in PHASES},
                disc_io_ms=sum(sample.get('disc_io_ns', 0) for sample in fields) / 1e6,
                draws=sum(sample.get('draws', 0) for sample in fields),
                display_copies=sum(sample.get('display_copies', 0) for sample in fields),
                texture_copies=sum(sample.get('texture_copies', 0) for sample in fields))
        idle = bool(fields) and not any(sample.get('draws', 0) or sample.get('display_copies', 0) or
                                        sample.get('texture_copies', 0) for sample in fields)
        if end <= first_scanout:
            status = 'boot'
        elif any(first <= index <= last for first, last in loading):
            status, finding['loading_basis'] = 'loading', 'explicit'
        elif idle:
            status, finding['loading_basis'] = 'loading', 'no_draws_or_copies'
        elif explained >= max(0, duration - period):
            status = 'attributed'
        elif paced >= max(0, duration - period):
            status = 'pacing'
        elif event_floor is not None and begin < event_floor:
            status = 'evicted'
            finding['note'] = ('evicted (no data retained); hitch events cover only the last '
                               f"{retained['hitch_events']['seconds']:.3f} s")
        else:
            status = 'unattributed'
        finding['status'] = status
        finding['events'] = related
        findings.append(finding)

    def count(status):
        return sum(finding['status'] == status for finding in findings)
    outside = [finding for finding in findings if finding['status'] not in ('boot', 'loading')]
    return dict(version=2, threshold_ms=threshold_ms, native_fps=native_fps, interval_source=source_name,
                loading_ranges=list(loading), ring_written=dump['written'],
                first_retained_event=dump['first_available'], retained=retained,
                first_scanout_ns=first_scanout, boot=count('boot'), loading=count('loading'),
                outside_loading=len(outside), attributed=count('attributed'), pacing=count('pacing'),
                evicted=count('evicted'), unattributed=count('unattributed'),
                dropped_frames=sum(event['cause'] in DROPPED for event in events),
                intervals=findings, counters=normalized_counters(dump.get('counters', [])))


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('session', type=Path)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--threshold-ms', type=float, default=25)
    parser.add_argument('--native-fps', type=float, default=59.94)
    parser.add_argument('--loading', action='append', default=[], metavar='FIRST:LAST',
                        help='explicit loading range of present (or field) indices')
    args = parser.parse_args(argv)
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
    try:
        result = report(args.session, threshold_ms=args.threshold_ms,
                        native_fps=args.native_fps, loading=loading)
    except (OSError, ValueError, KeyError) as error:
        parser.exit(2, f'hitch report: {error}\n')
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, indent=2) + '\n', encoding='utf-8', newline='\n')
    print(json.dumps({key: result[key] for key in ('interval_source', 'outside_loading', 'attributed',
                                                   'pacing', 'evicted', 'unattributed', 'loading', 'boot')},
                     indent=2))
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
