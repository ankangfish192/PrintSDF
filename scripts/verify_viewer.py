"""Fail-closed local evidence check. Never infer a review verdict from a build."""
import argparse
import csv
import hashlib
import json
from pathlib import Path
import re
import struct
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT/'exp'))
from bench_viewer import summarize, passes, require

NAMES = 'normal shell safe cup start held refined undo redo reload adding added bridge_top bridge_bottom resize'.split()
TESTS = 'core selftest viewer_state surface_probe heat_render frame_scheduler'.split()
LOGS = ['offline', 'release', 'replay', 'smoke', 'benchmark', 'link', 'copy']


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def git(*args):
    return subprocess.check_output(['git', *args], cwd=ROOT).decode().strip('\n')


def fingerprint():
    paths = set(git('ls-files', '-z', '--cached', '--others', '--exclude-standard').split('\0'))
    paths.update(git('ls-tree', '-rz', '--name-only', 'HEAD').split('\0'))
    paths = sorted(p for p in paths if p.startswith(('include/', 'src/', 'tests/', 'exp/', 'scripts/',
                   '.github/', 'docs/', 'presets/', 'shaders/')) or p in ('CMakeLists.txt', 'CMakePresets.json', 'README.md'))
    files = {p: sha(ROOT/p) if (ROOT/p).is_file() else 'DELETED' for p in paths}
    source = {'head': git('rev-parse','HEAD'), 'files': files}
    source['fingerprint'] = hashlib.sha256(json.dumps(source,sort_keys=True).encode()).hexdigest()
    return source


def payload(root):
    names = ['dist/PrintSDF', 'dist/LICENSE-SDL3.txt', 'dist/Start.command', 'dist/README.zh.md',
             'platforms.json', 'bench/raw.csv', 'bench/summary.json', 'frames/frames.csv', 'frames/drag.csv',
             'frames/scene.json'] + ['logs/'+n+'.log' for n in LOGS]
    names += ['frames/'+n+'.'+ext for n in NAMES for ext in ['ppm','bmp']]
    return {p: sha(root/p) for p in names}


def check_images(folder):
    with (folder/'frames.csv').open() as f:
        rows = {r['name']:r for r in csv.DictReader(f)}
    require(list(rows) == NAMES, 'incomplete replay')
    raw = {}
    for name, row in rows.items():
        w, h = int(row['width']), int(row['height'])
        held = name in ('start', 'held', 'adding')
        require((w,h)==((320,180) if held else (1280,720)) and int(row['painting'])==held, name)
        ppm = (folder/(name+'.ppm')).read_bytes()
        header = f'P6\n{w} {h}\n255\n'.encode()
        rgb = ppm[len(header):]
        require(ppm.startswith(header) and len(rgb)==3*w*h and len(set(rgb))>32, 'bad PPM '+name)
        raw[name] = rgb
        bmp = (folder/(name+'.bmp')).read_bytes()
        size, offset = struct.unpack_from('<I4xI',bmp,2)
        bw,bh,planes,bits = struct.unpack_from('<iiHH',bmp,18)
        require(bmp[:2]==b'BM' and size==len(bmp) and 0<offset<len(bmp) and bits in (24,32)
                and bw>=800 and abs(bh)>=500 and planes==1 and len(bmp)>=offset+bw*abs(bh)*(bits//8)
                and len(set(bmp[offset::37]))>32, 'bad screenshot '+name)
        # Check the actual composited surface against the unadorned renderer, outside HUD/crosshair.
        # The toolbar strip (y 594-666) is HUD, so its rows are excluded from the sample grid.
        if not held and name!='resize' and bw==1280 and bh==720:
            good=0; total=0
            for y in range(100,640,31):
                if 588<=y<668: continue
                for x in range(350,940,37):
                    total+=1
                    i=offset+((719-y if bh>0 else y)*bw+x)*(bits//8)
                    j=(y*w+x)*3
                    good += bmp[i:i+3][::-1]==rgb[j:j+3]
            require(good*10>total*9, 'surface mismatch '+name)
    require({r['mode'] for r in rows.values()}=={'0','1','2'}, 'missing modes')
    for key in ['shell','safe']:
        require(abs(float(rows[key]['value'])-.05)<.0025 and rows[key]['status']=='1', key)
    require(rows['shell']['value']==rows['safe']['value'] and int(rows['shell']['risk'])>int(rows['safe']['risk'])
            and raw['shell']!=raw['safe'], 'threshold response')
    require(float(rows['bridge_top']['value'])<=135<float(rows['bridge_bottom']['value'])
            and rows['bridge_top']['status']==rows['bridge_bottom']['status']=='1', 'bridge')
    require(raw['cup']==raw['undo'] and raw['refined']==raw['redo']!=raw['cup'] and raw['added']!=raw['cup'], 'history')
    require(all(abs(a-b)<=5 for a,b in zip(raw['refined'],raw['reload'])), 'round trip')
    for field in ('eye_x','eye_y','eye_z','scene','mode'):
        require(rows['start'][field]==rows['held'][field], 'camera or mode changed')
    changed=sum(raw['start'][i:i+3]!=raw['held'][i:i+3] for y in range(75,132) for x in range(124,205)
                for i in [(320*y+x)*3])
    require(changed>10 and rows['start']['risk']!=rows['held']['risk'], 'no live brush feedback')
    with (folder/'drag.csv').open() as f:
        samples=list(csv.DictReader(f))
    times=[0]+[float(s['ms']) for s in samples]+[2000]
    require(len(samples)>=4 and all(0<b-a<=500 for a,b in zip(times,times[1:])) and
            all(int(a['version'])<int(b['version']) and int(a['points'])<int(b['points'])
                for a,b in zip(samples,samples[1:])), 'stalled drag')


def check(root, final=False):
    def load(name):
        return json.loads((root/name).read_text())
    manifest=load('manifest.json')
    require(manifest['source']==fingerprint(), 'stale input fingerprint')
    require(manifest['artifacts']==payload(root), 'artifact digest changed')
    require(load('platforms.json')['macOS']=='cocoa/metal arm64', 'macOS not validated')
    logs={name:(root/'logs'/(name+'.log')).read_text() for name in LOGS}
    require(manifest['exit']==dict.fromkeys(LOGS,0), 'nonzero or missing command')
    for name in ('offline','release'):
        for test in TESTS+(['viewer_sdl_smoke'] if name=='release' else []):
            require(re.search(r'Test\s+#\d+: '+test+r'\s+\.+\s+Passed',logs[name]), 'missing test '+test)
        require('100% tests passed' in logs[name],name)
    for name in ('smoke','replay','copy','benchmark'):
        require('video=cocoa renderer=metal' in logs[name],name+' needs a real window')
    require('ACCEPTANCE PASS' in logs['replay'] and 'output=1280x720 threads=8' in logs['benchmark'], 'runtime')
    deps=[line.strip().split()[0] for line in logs['link'].splitlines() if 'compatibility version' in line]
    require(deps and all(d.startswith(('/System/Library/', '/usr/lib/')) for d in deps), 'non-system dylib')
    check_images(root/'frames')
    summary=load('bench/summary.json')
    trials=summarize(root/'bench/raw.csv')
    require(summary['binary']==sha(root/'dist/PrintSDF') and summary['trials']==trials, 'benchmark mismatch')
    require(all(passes(t) for t in trials if not t['native'] and t['mode']), 'engineering floor')
    if final:
        review=load('review.json')
        hub=load('logs/hub-reviewer.json')
        fp=manifest['source']['fingerprint']
        require(review['fingerprint']==fp and review['verdict']=='PASS' and review['id']==hub['id']
                and hub['host']=='local' and hub['role']=='reviewer' and hub['status']=='DONE' and hub['exit']==0
                and fp in hub['reply'] and re.search(r'^PASS\b',hub['reply'],re.M), 'independent review absent')
    print('PASS', 'final' if final else 'local technical checks', manifest['source']['fingerprint'])


if __name__=='__main__':
    p=argparse.ArgumentParser()
    g=p.add_mutually_exclusive_group(required=True)
    g.add_argument('--check-local',type=Path)
    g.add_argument('--check-evidence',type=Path)
    g.add_argument('--fingerprint',action='store_true')
    args=p.parse_args()
    try:
        if args.fingerprint:
            print(fingerprint()['fingerprint'])
        else:
            check(args.check_local or args.check_evidence, bool(args.check_evidence))
    except (ValueError, OSError, KeyError, TypeError, struct.error, IndexError) as e:
        sys.exit('FAIL: '+str(e))
