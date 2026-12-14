"""Measure actual presented versions. Run from a graphical session, not dummy SDL."""
import argparse
import bisect
import csv
import hashlib
import itertools
import json
import math
from pathlib import Path
import subprocess


def require(value, detail):
    if not value:
        raise ValueError(detail)


def pct(values, p):
    return sorted(values)[math.ceil(len(values) * p / 100) - 1]


def group(row):
    return tuple(int(row[k]) for k in ('native', 'scene', 'mode', 'trial'))


def summarize(path):
    trials = []
    with path.open() as data:
        for key, rows in itertools.groupby(csv.DictReader(data), group):
            native, scene, mode, trial = key
            inputs, frames, refined = {}, [], []
            for row in rows:
                seq, t = int(row['seq']), float(row['ms'])
                require(math.isfinite(t) and t >= 0, 'bad clock')
                if row['kind'] == 'input':
                    require(seq not in inputs and t < 12000, 'duplicate or late input')
                    inputs[seq] = t
                    continue
                hits = int(row['hits'])
                unknown = int(row['unknown'])
                require(hits > 0 and 0 <= unknown < hits and float(row['cpu_ms']) > 0, 'empty frame')
                if row['kind'] == 'refined':
                    require(int(row['width']) == 1280 and t >= 149, 'missing refinement')
                    refined.append(t)
                    continue
                require(row['kind'] == 'frame' and seq in inputs and t >= inputs[seq], 'missing input')
                require(int(row['width']) == (1280 if native else 320), 'resolution mismatch')
                require(not frames or (seq > frames[-1][0] and t > frames[-1][1]), 'stale frame')
                frames.append((seq, t, unknown, hits))
            require(len(refined) == 1 and min(inputs.values()) < 100 and max(inputs.values()) >= 11900,
                    'incomplete 2+10s trial')
            active = [(s,t,u,h) for s,t,u,h in frames if inputs[s] >= 2000 and t < 12000]
            ids = [s for s, *_ in active]
            times = [t for _, t, *_ in active]
            require(len(times) >= 2, 'too few presentations')
            gaps = [b-a for a,b in zip(times, times[1:])]
            sent = {s:t for s,t in inputs.items() if t >= 2000}
            # Also charge merged inputs until the next version that supersedes them.
            # Unpresented tail waits through release + first refinement.
            latency = [(times[i] if i < len(times) else 12000+refined[0])-t
                       for s,t in sent.items() for i in [bisect.bisect_left(ids,s)]]
            trials.append(dict(scene=scene, mode=mode, native=native, trial=trial,
                               inputs=len(sent), frames=len(times), dropped=len(sent)-len(times),
                               fps=len(times)/10, p50=pct(gaps,50), p95=pct(gaps,95),
                               worst_gap=max(gaps+[times[0]-2000,12000-times[-1]]),
                               exact_p95=pct([t-inputs[s] for s,t,*_ in active],95),
                               input_p95=pct(latency,95), slowest=max(latency), refine=refined[0],
                               unknown=sum(x[2] for x in active)/sum(x[3] for x in active)))
    require([group(t) for t in trials] == list(itertools.product(range(2),range(4,7),range(3),range(1,4))),
            'expected 54 independent samples')
    return trials


def passes(t):
    return t['fps'] >= 15 and max(t['exact_p95'], t['input_p95']) <= 150 and t['worst_gap'] <= 500 and t['refine'] <= 2000


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--viewer', type=Path, required=True)
    p.add_argument('--output', type=Path, required=True)
    a = p.parse_args()
    a.output.mkdir(parents=True, exist_ok=True)
    binary = a.viewer.resolve()
    digest = hashlib.sha256(binary.read_bytes()).hexdigest()
    subprocess.run([str(binary), '--benchmark', '--output', str(a.output.resolve())], check=True, timeout=1200)
    trials = summarize(a.output/'raw.csv')
    result = dict(binary=digest, trials=trials, native30=all(t['fps']>=30 for t in trials if t['native']),
                  floor=all(passes(t) for t in trials if not t['native'] and t['mode']))
    (a.output/'summary.json').write_text(json.dumps(result, indent=2, allow_nan=False)+'\n')
    print('floor:', result['floor'], 'native30:', result['native30'])
    require(result['floor'], 'interaction floor failed')


if __name__ == '__main__':
    main()
