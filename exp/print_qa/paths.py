"""Read review-only PrusaSlicer 2.9.7 baseline toolpaths in absolute mode."""
import re,math
from collections import Counter
def parse(path):
    text=path.read_text(encoding='utf-8-sig')
    assert 'PrusaSlicer 2.9.7' in text
    for key,value in [('support_material','0'),('fill_density','20%'),('layer_height','0.3'),('first_layer_height','0.35'),('nozzle_diameter','0.4'),('bed_temperature','0'),('perimeters','3')]:
        assert f'; {key} = {value}\n' in text,(path,key)
    assert not re.search(r'^(G91|G2|G3|G20|M83|T[1-9])\b',text,re.M)
    assert 'M82' in text and 'G90' in text and 'G21' in text
    x=y=z=e=0.; layers=[];kind='';counts=Counter()
    for s in text.splitlines():
        # TYPE is modal. PrusaSlicer omits it when the next layer starts in the same role.
        if s==';LAYER_CHANGE': layers.append({'z':None,'segments':0,'mm':0,'wall':0,'fill':0,'paths':[]});continue
        if s.startswith(';Z:'): layers[-1]['z']=float(s[3:]);continue
        if s.startswith(';TYPE:'): kind=s[6:];continue
        if not s.startswith(('G0 ','G1 ','G92 ')): continue
        arg={v[0]:float(v[1:]) for v in s.split(';')[0].split()[1:] if v[0] in 'XYZE'}
        if s.startswith('G92 '):
            assert set(arg)=={'E'};e=arg['E'];continue
        xx,yy,zz,ee=[arg.get(k,a) for k,a in zip('XYZE',(x,y,z,e))]
        assert 0<=xx<=200 and 0<=yy<=200 and 0<=zz<=200
        if math.hypot(xx-x,yy-y)>0 and ee>e and layers and kind not in ['Skirt/Brim','Custom']:
            cat={'External perimeter':0,'Perimeter':0,'Overhang perimeter':2,'Internal infill':1,'Top solid infill':1,'Solid infill':1,'Bridge infill':2}[kind]
            L=layers[-1];counts[kind]+=1
            L['segments']+=1; L['mm']+=ee-e
            if 'perimeter' in kind.lower():L['wall']+=1
            else:L['fill']+=1
            assert abs(zz-L['z'])<0.002
            if not L['paths'] or L['paths'][-1][0]!=cat or L['paths'][-1][-2:]!=[x,y]:
                L['paths'].append([cat,x,y])
            L['paths'][-1].extend((xx,yy))
        x,y,z,e=xx,yy,zz,ee
    assert layers
    for i,L in enumerate(layers):assert abs(L['z']-(.35+.3*i))<.002
    def value(key):return re.search(r'^; '+re.escape(key)+r' = (.+)$',text,re.M).group(1)
    return layers,value('estimated printing time (normal mode)'),float(value('filament used [mm]')),float(value('filament used [cm3]'))
