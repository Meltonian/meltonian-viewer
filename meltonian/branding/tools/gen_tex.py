from PIL import Image; import glob,colorsys,os
OUT='out/textures'
EXCL={'windows/yellow_gradient.png','windows/login_fs_logo.png','windows/add_payment_image_right.png','windows/add_payment_image_left.png',
 'windows/add_payment_image_center.png','widgets/Linden_Dollar_Alert.png','widgets/Error_Tag_Background.png',
 'bottomtray/NearbyVoice_Lvl3.png','bottomtray/VoicePTT_Lvl3.png','bottomtray/VoicePTT_Lvl3_Dark.png',
 'widgets/track_control_sun_front.png','widgets/track_control_sun_back.png','navbar/Favorite_Star_Over.png','navbar/Favorite_Star_Active.png'}
def warmshift(im):
    im=im.convert('RGBA'); px=im.load(); n=0
    for y in range(im.size[1]):
        for x in range(im.size[0]):
            r,g,b,a=px[x,y]
            if a==0: continue
            h,s,v=colorsys.rgb_to_hsv(r/255,g/255,b/255)
            if s>0.12 and (h<0.17 or h>0.92):
                hh=(h+0.08)%1.0 if h>0.92 else h   # 330..360 -> wrap
                nh=0.548+(0.06-hh)*0.9           # orange->azure, yellow->aqua (keeps gradients)
                r2,g2,b2=colorsys.hsv_to_rgb(nh,min(1,s*1.05),v*0.93)
                px[x,y]=(round(r2*255),round(g2*255),round(b2*255),a); n+=1
    return im,n
def greytint(im):
    im=im.convert('RGBA'); px=im.load()
    for y in range(im.size[1]):
        for x in range(im.size[0]):
            r,g,b,a=px[x,y]
            if a==0: continue
            h,s,v=colorsys.rgb_to_hsv(r/255,g/255,b/255)
            if s<0.08 and 0.03<v<0.85:
                ns=0.20 if v<0.30 else max(0.05,0.20-(v-0.30)*0.30)
                r2,g2,b2=colorsys.hsv_to_rgb(208/360,ns,v)
                px[x,y]=(round(r2*255),round(g2*255),round(b2*255),a)
    return im
cnt=0
for f in sorted(glob.glob('deftex/**/*.png',recursive=True)):
    rel=os.path.relpath(f,'deftex')
    if rel in EXCL: continue
    im,n=warmshift(Image.open(f))
    total=im.size[0]*im.size[1]
    if n>max(3,total*0.03):
        os.makedirs(os.path.dirname(f'{OUT}/{rel}'),exist_ok=True); im.save(f'{OUT}/{rel}'); cnt+=1
# grey-tint the Firestorm skin's window/panel backgrounds (and default no-title windows)
grey=[f for f in glob.glob('skins/firestorm/textures/**/*.png',recursive=True)]
grey+= [f for f in glob.glob('deftex/windows/Window_NoTitle_*.png')]
for f in grey:
    rel=os.path.relpath(f,'skins/firestorm/textures') if 'skins/' in f else os.path.relpath(f,'deftex')
    os.makedirs(os.path.dirname(f'{OUT}/{rel}'),exist_ok=True)
    src=f'{OUT}/{rel}' if os.path.exists(f'{OUT}/{rel}') else f
    greytint(Image.open(src)).save(f'{OUT}/{rel}'); cnt+=1
print(cnt,'textures')
