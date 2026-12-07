from PIL import Image, ImageDraw, ImageFont, ImageFilter
import math
S=2048  # supersample
def lerp(a,b,t): return tuple(int(a[i]+(b[i]-a[i])*t) for i in range(len(a)))
def logo(S=S, with_text=True):
    im=Image.new('RGBA',(S,S),(0,0,0,0))
    # disc with deep-ocean vertical gradient
    grad=Image.new('RGBA',(S,S))
    gd=ImageDraw.Draw(grad)
    top=(26,110,160,255); bot=(7,30,52,255)
    for y in range(S): gd.line([(0,y),(S,y)],fill=lerp(top,bot,y/S))
    mask=Image.new('L',(S,S),0); ImageDraw.Draw(mask).ellipse([S*0.03,S*0.03,S*0.97,S*0.97],fill=255)
    im.paste(grad,(0,0),mask)
    # letter M
    if with_text:
        f=ImageFont.truetype('/usr/share/fonts/opentype/inter/Inter-ExtraBold.otf',int(S*0.50))
        d=ImageDraw.Draw(im)
        bb=d.textbbox((0,0),'M',font=f); w=bb[2]-bb[0]; h=bb[3]-bb[1]
        d.text(((S-w)/2-bb[0], S*0.46-h/2-bb[1]),'M',font=f,fill=(236,250,252,255))
    # waves: layered sine bands, clipped to disc
    waves=Image.new('RGBA',(S,S),(0,0,0,0)); wd=ImageDraw.Draw(waves)
    layers=[(0.60,(64,196,214,255),0.035),(0.70,(30,140,190,255),0.030),(0.80,(12,82,128,255),0.026)]
    for base,col,amp in layers:
        pts=[(x, S*base + S*amp*math.sin(x/S*2*math.pi*2.0 + base*9)) for x in range(0,S+8,8)]
        wd.polygon(pts+[(S,S),(0,S)],fill=col)
        # foam crest line
        wd.line(pts,fill=(214,244,248,255),width=int(S*0.012))
    clip=Image.new('RGBA',(S,S),(0,0,0,0)); clip.paste(waves,(0,0),mask)
    im.alpha_composite(clip)
    # rim
    ImageDraw.Draw(im).ellipse([S*0.03,S*0.03,S*0.97,S*0.97],outline=(150,220,235,255),width=int(S*0.018))
    return im
big=logo()
import os; os.makedirs('out/icons',exist_ok=True)
for sz in (512,256,128,48,32,16):
    big.resize((sz,sz),Image.LANCZOS).save(f'out/icons/firestorm_{sz}.png')
big.resize((1024,1024),Image.LANCZOS).save('out/icons/meltonian_logo_1024.png')
