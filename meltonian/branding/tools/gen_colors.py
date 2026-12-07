import re,colorsys
src=open('skins/firestorm/colors.xml').read()
WATER_H=208/360
palette={
 'EmphasisColor':(0.18,0.42,0.56),'SchemeLightest':(0.49,0.72,0.80),'SchemeLightest_35':(0.49,0.72,0.80),
 'SchemeDark':(0.15,0.33,0.45),'EmphasisColor_13':(0.17,0.62,0.85),'EmphasisColor_35':(0.17,0.62,0.85),
 'AccentColor':(0.55,0.88,0.90),
}
def tint(r,g,b):
    h,s,v=colorsys.rgb_to_hsv(r,g,b)
    if s>0.06 or v<0.04 or v>0.80: return None
    ns=0.20 if v<0.30 else max(0.05,0.20-(v-0.30)*0.30)
    return colorsys.hsv_to_rgb(WATER_H,ns,v)
out=[];seen=set()
for m in re.finditer(r'<color\s+name="([^"]+)"\s+value="([^"]+)"\s*/>',src):
    n,v=m.groups()
    if n in seen: continue
    try: p=[float(x) for x in v.split()]
    except: continue
    a=p[3] if len(p)>3 else 1.0
    if n in palette: rgb=palette[n]
    else:
        rgb=tint(*p[:3])
        if rgb is None: continue
    seen.add(n)
    out.append(f'\t<color\n\t name="{n}"\n\t value="{rgb[0]:.3f} {rgb[1]:.3f} {rgb[2]:.3f} {a:g}" />')
hdr='''<?xml version="1.0" encoding="utf-8" standalone="yes" ?>
<!-- Meltonian Viewer "Water" theme: deep-sea slate greys, ocean blue emphasis,
     seafoam accents. Overrides only; everything else comes from the Firestorm skin. -->
<colors>
'''
open('out/colors.xml','w').write(hdr+'\n'.join(out)+'\n</colors>\n')
print(len(out),'colors')
