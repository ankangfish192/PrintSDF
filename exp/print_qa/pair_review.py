"""Compare two existing G-code files from the same PrusaSlicer review profile at matching Z.
Only reads G-code. X/Y positions are bed coordinates. Identical segment order is NOT
a measure of repair quality. This deliberately makes no automatic quality judgement.
"""
from pathlib import Path
from paths import parse
import json,hashlib,csv,sys,re,html,argparse,math
parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument("before",type=Path)
parser.add_argument("after",type=Path)
parser.add_argument("out",type=Path)
parser.add_argument("--label",required=True)
parser.add_argument("--scale",required=True,type=float)
parser.add_argument("--xdeg",required=True,type=float)
args=parser.parse_args()
if sys.flags.optimize:raise SystemExit('Use normal Python so all checks are enabled')
if not (args.scale>0 and math.isfinite(args.scale) and math.isfinite(args.xdeg)):raise ValueError('invalid transformation')
def config(path):
    text=path.read_text(encoding='utf-8-sig')
    return re.search(r'; prusaslicer_config = begin\n(.*?); prusaslicer_config = end',text,re.S).group(1)
cfg=config(args.before)
if cfg!=config(args.after):raise ValueError("Slicer configurations differ. Re-slice the pair with identical settings.")
def load(f):
    layers,t,mm,cc=parse(f)
    return {round(l['z'],3):l for l in layers},dict(name=f.name,layers=len(layers),active=sum(l['segments']>0 for l in layers),filament_mm=mm,volume_cm3=cc,estimate=t,sha256=hashlib.sha256(f.read_bytes()).hexdigest())
a,m1=load(args.before)
b,m2=load(args.after)
z=sorted(a.keys()|b.keys())
keys=['segments','wall','fill','mm']
meta={'label':args.label,'declared_scale':args.scale,'declared_X_deg':args.xdeg,'before':m1,'after':m2,'config_sha256':hashlib.sha256(cfg.encode()).hexdigest(),'same_path_records':sum(a[i]['paths']==b[i]['paths'] for i in z if i in a and i in b)}
args.out.mkdir(parents=True,exist_ok=True)
(args.out/'pair.json').write_text(json.dumps(meta,ensure_ascii=False,indent=2),encoding='utf8')
with open(args.out/'z.csv','w',encoding='utf-8-sig',newline='') as h:
    w=csv.writer(h)
    w.writerow(['z_mm','before_segments','before_walls','before_fills','before_XY_E_mm','after_segments','after_walls','after_fills','after_XY_E_mm','same_coordinates_roles_order'])
    for i in z:
        w.writerow([i]+[round(d[i][k],5) if i in d else '' for d in [a,b] for k in keys]+[a[i]['paths']==b[i]['paths'] if i in a and i in b else 'unpaired'])
draw=Path(__file__).with_name('draw.js').read_text(encoding='utf8')
page="""<!doctype html><html lang="zh-CN"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>PrintSDF 同层对照</title>
<style>body{margin:4vw auto;max-width:1040px;color:#173537;background:#f4f5f1;font:16px/1.6 Microsoft YaHei,sans-serif;padding:0 16px}b{color:#08776c}h1{font-size:clamp(20px,3.4vw,32px)}article{display:grid;grid-template-columns:1fr 1fr;gap:16px}div{min-width:0}canvas{width:100%;border-radius:9px}input{width:100%;accent-color:#15766b}button{padding:6px 13px;margin-left:7px;color:#145a53;background:white;border-radius:4px;border:1px solid #c7d4d2}header{display:flex;justify-content:space-between;align-items:center;flex-wrap:wrap}p{font-size:14px;color:#496060}small{overflow-wrap:anywhere}h3{margin-bottom:4px}#note{padding:12px;background:#e6ede8;border-left:3px solid #14786b}@media(max-width:600px){article{grid-template-columns:1fr}}</style>
<b>PrintSDF　 /　 同高度路径对照</b><h1>@TITLE@</h1>
<p id="note">切片配置逐项文本一致，支撑关闭。记录的共同缩放为 ×@S@，绕 X 轴 @D@°。方向与缩放由实验者填写，需核对两个模型的实际摆放和基准点。坐标采用切片器的打印床坐标。</p>
<article><div><h3>对照组</h3><small id="l0"></small><canvas id="a" width="940" height="670"></canvas><b id="s0"></b></div>
<div><h3>试验组</h3><small id="l1"></small><canvas id="b" width="940" height="670"></canvas><b id="s1"></b></div></article>
<input type="range" id="idx" min="0" aria-label="同步调整高度"><header><b id="lab"></b><span><button id="start">首层</button><button id="mid">中层</button><button id="end">末层</button><button id="next">下一处差异</button></span></header>
<p>绿色表示轮廓，黄色表示填充，珊瑚色表示悬垂或桥接。已排除空移和裙边。路径顺序或坐标差异只用于定位变化，不能直接据此判断薄壁是否修复。</p>
<script>const pathData=@PATHS@,z=@ZS@,m=@MS@,$=id=>document.getElementById(id),el=$('idx');
@DRAW@
el.max=z.length-1;
const delta=i=>JSON.stringify(pathData.a[i]?.paths)!==JSON.stringify(pathData.b[i]?.paths);
function show(i){el.value=i;for(let j=0;j<2;j++){let k='ab'[j],l=pathData[k][i],cv=$(k);$('l'+j).textContent=m[j].name+' · '+m[j].layers+' 层 · '+m[j].estimate+' · '+m[j].filament_mm+' mm';if(l)render(cv,k,i);else cv.getContext('2d').clearRect(0,0,940,670);$('s'+j).textContent=l?l.segments+' 段挤出　/　'+l.wall+' 段轮廓':'此高度无对应层'}$('lab').textContent='Z = '+z[i].toFixed(2)+' mm　'+(delta(i)?'路径记录不同':'路径记录相同')}
el.oninput=()=>show(+el.value);$('start').onclick=()=>show(0);$('mid').onclick=()=>show(Math.floor((z.length-1)/2));$('end').onclick=()=>show(z.length-1);
$('next').onclick=()=>{for(let k=1;k<=z.length;k++){let i=(+el.value+k)%z.length;if(delta(i))return show(i)}$('lab').textContent='所有层的路径记录相同'};show(Math.floor((z.length-1)/2))</script></html>"""
def safe(d):return json.dumps(d,separators=(',',':')).replace('<','\\u003c')
span=max([42.0]+[2.25*abs(v-100) for d in (a,b) for L in d.values() for line in L['paths'] for v in line[1:]])
draw=draw.replace('@SPAN@',str(span))
for k,val in {'DRAW':draw,'ZS':safe(z),'MS':safe([m1,m2]),'S':str(args.scale),'D':str(args.xdeg),'PATHS':safe({n:[d.get(i) for i in z] for n,d in [('a',a),('b',b)]}),'TITLE':html.escape(args.label)}.items():
    page=page.replace('@'+k+'@',val)
(args.out/'compare.html').write_text(page,encoding='utf8')
print(len(z),'heights;',meta['same_path_records'],'identical ordered paths; saved to',args.out)
