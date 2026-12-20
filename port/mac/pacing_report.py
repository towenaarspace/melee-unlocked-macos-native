"""Measure render-completion pacing from hidden Mac run CSVs.

A source gap spans the first presentation of one simulation to the first of the
next, including every intervening repeat. These are CPU-side completion times.
The traces cannot measure when pixels reached the display. Boundary samples are
reported separately and do not contribute to in-match percentiles.
"""
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
from collections import Counter
import csv
from dataclasses import dataclass
import json
import math
from pathlib import Path


@dataclass(frozen=True)
class Point:
    frame: int
    scene: tuple
    retrace: int
    simulation: int
    presentation: int
    phase: float
    age: int
    duration: int
    clock: int


def microseconds(value):
    # Both trace writers emit milliseconds to three decimal places. Sum the
    # original integer units so that exactly 33 ms never trips a >33 ms check.
    ms = float(value)
    if not math.isfinite(ms) or ms < 0:
        raise ValueError(f'invalid duration {value!r}')
    return round(ms * 1000)


def points(path, present):
    prefix = 'source_' if present else ''
    metadata = [prefix + name for name in ('match_frame', 'scene_major', 'scene_minor', 'retrace')]
    required = metadata + (['presentation', 'simulation', 'interval_ms', 'phase', 'source_age_ms']
                           if present else ['sim_ms'])
    clock = 0
    with path.open(newline='') as file:
        rows = csv.DictReader(file)
        missing = sorted(set(required).difference(rows.fieldnames or ()))
        if missing:
            raise ValueError(f'{path} missing {", ".join(missing)}')
        for row in rows:
            try:
                frame, major, minor, retrace = (int(row[key]) for key in metadata)
                if present:
                    number, simulation = int(row['presentation']), int(row['simulation'])
                    phase = float(row['phase'])
                    if not 0 <= phase <= 1:
                        raise ValueError(f'invalid phase {phase}')
                    age = microseconds(row['source_age_ms'])
                    duration = microseconds(row['interval_ms'])
                    clock += duration
                else:
                    number = simulation = retrace
                    age = phase = 0
                    duration = microseconds(row['sim_ms'])
                yield Point(frame, (major, minor), retrace, simulation, number, phase, age, duration, clock)
            except (ValueError, TypeError, OverflowError) as error:
                raise ValueError(f'{path}:{rows.line_num} {error}') from error


class Samples:
    """Nearest-rank percentiles with bounded details for just the worst sample."""

    def __init__(self):
        self.values = Counter()
        self.worst = None
        self.peak = -1
        self.count = 0

    def add(self, duration, point, previous=None, reason=None):
        self.values[duration] += 1
        self.count += 1
        if duration > self.peak:
            self.peak = duration
            self.worst = dict(frame=point.frame, retrace=point.retrace)
            if previous:
                self.worst.update(from_frame=previous.frame, from_presentation=previous.presentation,
                                  presentation=point.presentation)
            if reason:
                self.worst['reason'] = reason

    def report(self, threshold):
        count = self.count
        p50 = p99 = None
        seen = 0
        for us, n in sorted(self.values.items()):
            seen += n
            if seen * 2 >= count and p50 is None:
                p50 = us / 1000
            if seen * 100 >= count * 99:
                p99 = us / 1000
                break
        return dict(count=count, p50_ms=p50, p99_ms=p99,
                    max_ms=self.peak / 1000 if count else None,
                    over_threshold=sum(n for us, n in self.values.items() if us > threshold),
                    worst=self.worst)


class Motion:
    """Compare the recorded source plus phase to elapsed render time.

    The signed error is positive when the represented timeline advances
    faster than the completion clock. Neither a stationary timestamp nor a
    large error is proof of identical pixels or a skipped physical refresh.
    """

    def __init__(self):
        self.error = Samples()
        self.over_tick = self.stationary = self.backwards = 0

    def add(self, previous, current):
        # Phases have six decimal places. Keep millionths of a tick until
        # the comparison so exactly one tick is never counted as over one.
        ticks = ((current.frame - previous.frame) * 1_000_000
                 + round(current.phase * 1_000_000) - round(previous.phase * 1_000_000))
        delta = ticks - current.duration * 60
        self.over_tick += abs(delta) > 1_000_000
        self.stationary += ticks == 0
        self.backwards += ticks < 0
        error_us = round(abs(delta) / 60)
        peak = error_us > self.error.peak
        self.error.add(error_us, current, previous)
        if peak:
            self.error.worst.update(from_phase=previous.phase, phase=current.phase,
                                    represented_ms=round(ticks / 60) / 1000,
                                    interval_ms=current.duration / 1000,
                                    signed_error_ms=round(delta / 60) / 1000)

    def report(self, threshold):
        return dict(absolute_error=self.error.report(threshold), error_over_one_tick=self.over_tick,
                    stationary=self.stationary, backwards=self.backwards)


def link(a, b):
    if a is None:
        return 'start'
    if b.frame <= 0 or a.frame <= 0:
        return 'match_exit' if b.frame <= 0 else 'match_entry'
    if b.presentation != a.presentation + 1:
        return 'presentation_break'
    if b.scene != a.scene:
        return 'scene_change'
    step = b.simulation - a.simulation
    if step == b.retrace - a.retrace == b.frame - a.frame and step >= 0:
        # On fast runs the renderer routinely samples every fourth or fifth
        # source. Count these skips without treating them as a replay seek.
        return 'advance' if step else 'repeat'
    return 'held_frame' if b.frame == a.frame else 'timeline_break'


class Region:
    def __init__(self, threshold, start=None, end=None):
        self.threshold = threshold
        self.start, self.end = start, end
        self.sim, self.interval, self.source_gap = Samples(), Samples(), Samples()
        self.age, self.repeat_age, self.drift = Samples(), Samples(), Samples()
        self.motion = Motion()
        self.boundary, self.reasons = Samples(), Counter()
        self.slow_boundaries = Counter()
        self.skip_gaps = self.slow_skip_gaps = 0
        self.sources = self.skipped = self.aged = self.segments = 0
        self.phase_one = self.run = self.max_run = self.max_hold = 0
        self.anchor = self.hold = self.last_drift = None
        self.contiguous = 0
        self.complete = False

    def includes(self, point):
        return self.start is None or self.start <= point.frame <= self.end

    def edge(self, reason, origin, current):
        elapsed = current.clock - origin.clock
        self.reasons[reason] += 1
        if elapsed > self.threshold:
            self.slow_boundaries[reason] += 1
        self.boundary.add(elapsed, current, origin, reason)

    def observe(self, previous, first, current, kind, was_active, active):
        before = was_active and self.includes(previous)
        inside = active and self.includes(current)
        crossed = (self.start is not None and kind == 'advance' and was_active and
                   previous.frame < self.start and current.frame > self.end)
        if not (before or inside or crossed):
            return
        regular = before and inside and kind in ('repeat', 'advance')
        if regular:
            self.interval.add(current.duration, current, previous)
            self.motion.add(previous, current)
        elif previous:
            reason = kind
            if kind == 'advance' and not was_active:
                reason = 'held_resume'
            elif kind == 'advance':
                reason = 'window_skipped' if crossed else ('window_entry' if inside else 'window_exit')
            self.edge(reason, first if was_active else previous, current)
        if not inside:
            return

        self.age.add(current.age, current)
        repeat = regular and kind == 'repeat'
        if repeat:
            self.repeat_age.add(current.age, current)
            self.aged += current.age * 60 > 1_000_000
            self.phase_one += current.phase == 1
        else:
            self.sources += 1
            if regular:
                gap = current.clock - first.clock
                self.source_gap.add(gap, current, first)
                step = current.frame - first.frame
                if step > 1:
                    self.skipped += step - 1
                    self.skip_gaps += 1
                    self.slow_skip_gaps += gap > self.threshold
                self.contiguous = self.contiguous + 1 if step == 1 else 1
                elapsed = current.clock - self.anchor.clock
                self.last_drift = elapsed - round((current.frame - self.anchor.frame) * 1_000_000 / 60)
                self.drift.add(abs(self.last_drift), current, self.anchor)
            else:
                self.segments += 1
                self.anchor = current
                self.last_drift = None
                self.contiguous = 1
            if self.start is not None and self.contiguous == self.end - self.start + 1:
                self.complete = True

        if current.phase == 1:
            if not repeat or not self.run:
                self.hold, self.run = current, 0
            self.run += 1
            self.max_run = max(self.max_run, self.run)
            self.max_hold = max(self.max_hold, current.clock - self.hold.clock)
        else:
            self.run = 0

    def report(self, paced):
        threshold = self.threshold
        result = dict(presentations=self.age.count, sources=self.sources,
                      skipped_sources=self.skipped, segments=self.segments,
                      gaps_with_skips=self.skip_gaps, over_threshold_with_skips=self.slow_skip_gaps,
                      aged_repeats=self.aged, phase_one_repeats=self.phase_one,
                      max_phase_one_run=self.max_run, max_phase_one_hold_ms=self.max_hold / 1000,
                      sim=self.sim.report(threshold), interval=self.interval.report(threshold),
                      source_gap=self.source_gap.report(threshold), source_age=self.age.report(threshold),
                      repeat_age=self.repeat_age.report(threshold), boundary=self.boundary.report(threshold),
                      boundary_reasons=dict(self.reasons), boundary_over_threshold=dict(self.slow_boundaries))
        if paced:
            result['absolute_drift'] = self.drift.report(threshold)
            result['last_drift_ms'] = self.last_drift / 1000 if self.last_drift is not None else None
            result['motion'] = self.motion.report(threshold)
        if self.start is not None:
            result.update(start=self.start, end=self.end, complete_source_coverage=self.complete)
        return result


def analyze(work, starts=(), *, threshold_ms=33.0, window_frames=61, paced=True):
    """Read one run. Starts and both window endpoints are inclusive match frames.

    Aged repeats have a source older than one 60 Hz tick at render start.
    Drift compares the first completion for each source to its match timeline,
    restarting on discontinuities. Motion compares the change in match frame
    plus fractional phase at 60 Hz to every in-segment completion interval.
    Disable both comparisons for intentionally unpaced runs.
    Simulation work durations are independent of the render-completion clock.
    """
    threshold = microseconds(threshold_ms)
    if threshold <= 0 or not isinstance(window_frames, int) or window_frames < 1:
        raise ValueError('expected positive threshold_ms and positive integer window_frames')
    regions = [Region(threshold)]
    for start in starts:
        if not isinstance(start, int) or start <= 0:
            raise ValueError('expected positive integer match frames')
        regions.append(Region(threshold, start, start + window_frames - 1))

    work = Path(work)
    present = next((p for p in (work/'present.csv', work/'presents.csv') if p.is_file()), None)
    sim = next((p for p in (work/'times.csv', work/'frame-times.csv') if p.is_file()), None)
    if not (present or sim):
        raise FileNotFoundError(f'no timing CSV in {work}')
    if sim:
        previous = None
        for current in points(sim, False):
            if current.frame > 0 and (previous is None or current.frame != previous.frame):
                for region in regions:
                    if region.includes(current):
                        region.sim.add(current.duration, current)
            previous = current
    if present:
        previous = first = None
        was_active = False
        for current in points(present, True):
            kind = link(previous, current)
            # Post-match scenes retain the last frame number across hundreds
            # of fresh retraces. Exclude them and any repeats of those sources.
            active = (was_active if kind == 'repeat' else
                      current.frame > 0 and (previous is None or current.frame != previous.frame))
            for region in regions:
                region.observe(previous, first, current, kind, was_active, active)
            if kind != 'repeat':
                first = current
            previous, was_active = current, active
        # A final repeat sequence is censored. Its elapsed time is only a lower
        # bound on the next source gap, so keep it out of the regular samples.
        if was_active and first != previous:
            for region in regions:
                if region.includes(previous):
                    region.edge('trace_end', first, previous)

    return dict(threshold_ms=threshold / 1000, paced=paced,
                present_file=present.name if present else None, sim_file=sim.name if sim else None,
                match=regions[0].report(paced), windows=[r.report(paced) for r in regions[1:]])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('work', type=Path)
    parser.add_argument('--starts', default='', help='Comma-separated dodge start frames')
    parser.add_argument('--threshold-ms', type=float, default=33)
    parser.add_argument('--window-frames', type=int, default=61)
    parser.add_argument('--unpaced', action='store_true', help='Omit drift and motion against the 60 Hz timeline')
    args = parser.parse_args()
    try:
        starts = [int(item) for item in args.starts.split(',')] if args.starts else []
        result = analyze(args.work, starts, threshold_ms=args.threshold_ms,
                         window_frames=args.window_frames, paced=not args.unpaced)
    except (OSError, ValueError, csv.Error) as error:
        parser.error(str(error))
    print(json.dumps(result, indent=2, allow_nan=False))


if __name__ == '__main__':
    main()
