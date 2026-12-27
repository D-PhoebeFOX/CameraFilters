"""Summarize steady-state CameraFilters DX12 timing blocks after a scene change."""
import argparse
import re
import statistics
from pathlib import Path

def windows(lines, after):
    rows = []
    for line in lines:
        if ' loaded (init source:' in line:
            rows.clear()
        m = re.search(r'\[\s*(\d+) ms\] HDR GPU frames=512 p50=([\d.]+) p95=([\d.]+) p99=([\d.]+) max=([\d.]+)', line)
        if m and int(m[1]) >= after:
            rows.append(tuple(map(float, m.groups()[1:])))
    if not rows:
        raise ValueError("No 512-frame windows after the requested start time")
    return rows


def spike_stages(lines, after):
    """Count only logged slow samples. The runtime rate-limits these rows."""
    counts = {}
    for line in lines:
        if " loaded (init source:" in line:
            counts.clear()
        m = re.search(r"\[\s*(\d+) ms\] HDR GPU total=([\d.]+)", line)
        if not m or int(m[1]) < after or float(m[2]) <= 1:
            continue
        parts = {name: float(val) for name, val in re.findall(
            r"(capture|ui|replay|grade|copyOrBloom|composite|tail)=([\d.]+)", line)}
        if parts:
            stage = max(parts, key=parts.get)
            counts[stage] = counts.get(stage, 0) + 1
    return counts


def summarize(lines, after):
    rows = windows(lines, after)
    cols = list(zip(*rows))
    return len(rows), *(statistics.median(c) for c in cols[:3]), max(cols[3])

if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log', type=Path)
    parser.add_argument('--after-ms', type=int, default=0, help='Earliest window end time, relative to plugin load')
    parser.add_argument('--p99-limit', type=float, help='Fail if any window exceeds this many ms')
    parser.add_argument('--stages', action='store_true', help='Show dominant stage of logged spikes over 1 ms')
    opt = parser.parse_args()
    lines = opt.log.read_text(encoding='utf-8-sig',errors='replace').splitlines()
    values = summarize(lines,opt.after_ms)
    print('512-frame windows={} median of window P50/P95/P99={:.4f}/{:.4f}/{:.4f} ms, worst frame={:.4f} ms'.format(*values))

    if opt.stages:
        print("Dominant stage in logged spikes >1 ms (rate limited):", spike_stages(lines, opt.after_ms))
    if opt.p99_limit is not None:
        import math
        if not math.isfinite(opt.p99_limit) or opt.p99_limit <= 0:
            parser.error('Expected a finite positive limit')
        rows = windows(lines, opt.after_ms)
        missed = sum(row[2] > opt.p99_limit for row in rows)
        print(f'P99 > {opt.p99_limit:g} ms: {missed}/{len(rows)} windows, highest P99={max(r[2] for r in rows):.4f} ms')
        raise SystemExit(int(missed > 0))
