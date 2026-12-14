#!/usr/bin/env python3
# This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
# Copyright (C) 2026 The OpenDJ contributors.
"""Summarises the logs of scripts/benchmark-macos.sh as Markdown tables.

Each log is named <build>-<buffer>-r<round>.jsonl and holds one JSON line every
ten seconds; the last line of a finished run has the phase "final". The
percentiles are the upper edge of a 10 microsecond bin.
"""
import collections
import glob
import json
import os
import statistics
import sys


def load(path):
    lines = []
    with open(path) as f:
        for line in f:
            line = line.strip()
            if line:
                lines.append(json.loads(line))
    return lines


def summarise_run(lines):
    final = [l for l in lines if l.get('phase') == 'final']
    if not final:
        return None
    f = final[-1]
    measuring = [l for l in lines if l.get('phase') in ('running', 'final')]
    cpu = [l['cpuPercentOfOneCoreSinceLastLine'] for l in measuring if 'cpuPercentOfOneCoreSinceLastLine' in l]
    audio, paint = f['audio'], f.get('paint', {})
    # Frames are counted at whichever paint ran for every frame: the scrolling
    # waveform in a normal run.
    frames = paint.get('waveform scrolling', {}).get('gapOfFirstMs', {})
    budget = 1000.0 * f['bufferSize'] / f['sampleRate']
    return dict(
        rate=f['sampleRate'], buffer=f['bufferSize'], decks=f['decksPlaying'],
        xruns=f['deviceXruns'], layer=f.get('windowLayer', ''),
        p50=audio['durationMs']['p50'], p95=audio['durationMs']['p95'], p99=audio['durationMs']['p99'], p999=audio['durationMs']['p999'], max=audio['durationMs']['max'],
        use=audio['durationMs']['p999'] / budget * 100,
        overruns=audio['budgetOverruns'], late=audio['lateStarts'],
        cpu=statistics.mean(cpu) if cpu else float('nan'), memory=f['footprintMB'],
        fps=frames.get('count', 0) / f['measuredSeconds'] if f['measuredSeconds'] else 0.0,
        gap99=frames.get('p99'), gap999=frames.get('p999'), gapmax=frames.get('max'),
        scroll=paint.get('waveform scrolling', {}).get('tookMs', {}).get('p50'),
        overview=paint.get('waveform overview', {}).get('tookMs', {}).get('p50'),
        minutes=f['measuredSeconds'] / 60.0,
        visuals=summarise_visuals(measuring, f))


def summarise_visuals(measuring, f):
    """What --visuals adds: how fast the visuals were drawn, line by line,
    how often the window showed one, and the audio they could not take."""
    if 'visuals' not in f:
        return None
    rates = [l['visuals']['framesPerSecondSinceLastLine'] for l in measuring
             if 'framesPerSecondSinceLastLine' in l.get('visuals', {})]
    panel = f.get('paint', {}).get('visuals panel', {})
    return dict(
        size=f"{f['visuals']['width']}x{f['visuals']['height']}",
        running=f['visuals']['running'],
        fps=statistics.mean(rates) if rates else None, slowest=min(rates) if rates else None,
        shown=panel.get('tookMs', {}).get('count', 0) / f['measuredSeconds'] if f['measuredSeconds'] else 0.0,
        paint=panel.get('tookMs', {}).get('p50'),
        dropped=f['visuals']['droppedSamples'],
        heard=min((l['visuals']['inputPeakDb'] for l in measuring if 'inputPeakDb' in l.get('visuals', {})), default=None))


def number(value, digits=2):
    return '—' if value is None else f'{value:.{digits}f}'


def gap(value):
    # The histograms end at 50 ms: a percentile there only says "50 or more".
    return number(value, 1) if value is None or value < 50.0 else '≥ 50'


def main():
    if len(sys.argv) != 2:
        sys.exit('Usage: summarise-benchmark.py LOG_FOLDER')
    runs = collections.defaultdict(list)
    for path in sorted(glob.glob(os.path.join(sys.argv[1], '*.jsonl'))):
        name = os.path.basename(path)[:-len('.jsonl')]
        try:
            build, buffer, _ = name.rsplit('-', 2)
        except ValueError:
            continue
        run = summarise_run(load(path))
        if run is None:
            print(f'{name}: no final line (the run did not finish)')
            continue
        runs[(int(buffer), build)].append(run)

    print('| Buffer | Build | Runs | Minutes | Layer | CPU % of one core (mean, range) | Callback P50 / P95 / P99 / P99.9 / max ms | P99.9 as % of budget | Overruns | Late starts | Device xruns | Frames/s | Frame gap P99 / P99.9 / max ms | Waveform paint P50 ms (scroll / overview) | Memory MB |')
    print('|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|')
    for (buffer, build) in sorted(runs):
        rs = runs[(buffer, build)]
        cpus = [r['cpu'] for r in rs]
        gaps = [r for r in rs if r['gap99'] is not None]
        worst = lambda key: max(r[key] for r in gaps) if gaps else None
        scrolls = [r['scroll'] for r in rs if r['scroll'] is not None]
        overviews = [r['overview'] for r in rs if r['overview'] is not None]
        print(f"| {buffer} @ {rs[0]['rate']:.0f} | {build} | {len(rs)} | {statistics.mean(r['minutes'] for r in rs):.0f} | {rs[0]['layer'] or '—'} | "
              f"{statistics.mean(cpus):.1f} ({min(cpus):.1f}–{max(cpus):.1f}) | "
              f"{max(r['p50'] for r in rs):.2f} / {max(r['p95'] for r in rs):.2f} / {max(r['p99'] for r in rs):.2f} / {max(r['p999'] for r in rs):.2f} / {max(r['max'] for r in rs):.2f} | "
              f"{max(r['use'] for r in rs):.1f} | {sum(r['overruns'] for r in rs)} | {sum(r['late'] for r in rs)} | "
              f"{', '.join(str(r['xruns']) for r in rs)} | {statistics.mean(r['fps'] for r in rs):.1f} | "
              f"{gap(worst('gap99'))} / {gap(worst('gap999'))} / {number(worst('gapmax'), 1)} | "
              f"{number(statistics.mean(scrolls) if scrolls else None)} / {number(statistics.mean(overviews) if overviews else None)} | "
              f"{statistics.mean(r['memory'] for r in rs):.0f} |")
    print()
    print('Device xruns of -1 mean the device does not report them. Worst run shown for tails.')

    visual = [(key, r) for key in sorted(runs) for r in runs[key] if r['visuals'] is not None]
    if visual:
        print()
        print('| Buffer | Build | Visuals | Drawn frames/s (mean / slowest 10 s) | Shown in the window /s | Window paint P50 ms | Audio not taken (samples) | Quietest 10 s heard, peak dBFS |')
        print('|---|---|---|---|---|---|---|---|')
        for (buffer, build), r in visual:
            v = r['visuals']
            print(f"| {buffer} | {build} | {v['size'] if v['running'] else 'not running'} | "
                  f"{number(v['fps'], 1)} / {number(v['slowest'], 1)} | {v['shown']:.1f} | {number(v['paint'])} | {v['dropped']} | {number(v['heard'], 1)} |")


if __name__ == '__main__':
    main()
