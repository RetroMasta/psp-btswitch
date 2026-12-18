from PIL import Image, ImageDraw, ImageFont
K=8  # supersampling
FR='Inter-Regular.otf'  # chemin de la police Inter
def icon_hp(d,x,y,s,col):
    w=max(2,int(s*0.13)); d.arc([x,y,x+s,y+s],180,360,fill=col,width=w); r=s*0.22
    d.rounded_rectangle([x,y+s*0.48,x+r,y+s*0.95],radius=int(r/3),fill=col)
    d.rounded_rectangle([x+s-r,y+s*0.48,x+s,y+s*0.95],radius=int(r/3),fill=col)
def icon_spk(d,x,y,s,col):
    d.rectangle([x,y+s*0.33,x+s*0.25,y+s*0.67],fill=col)
    d.polygon([(x+s*0.25,y+s*0.33),(x+s*0.55,y+s*0.08),(x+s*0.55,y+s*0.92),(x+s*0.25,y+s*0.67)],fill=col)
    w=max(2,int(s*0.09))
    d.arc([x+s*0.45,y+s*0.25,x+s*0.8,y+s*0.75],-50,50,fill=col,width=w)
    d.arc([x+s*0.5,y+s*0.05,x+s*1.02,y+s*0.95],-50,50,fill=col,width=w)
def icon_off(d,x,y,s,col):
    icon_hp(d,x,y,s,col); w=max(2,int(s*0.13))
    d.line([(x-s*0.05,y+s*0.05),(x+s*1.05,y+s*0.98)],fill=(235,70,70,255),width=w)
def icon_warn(d,x,y,s,col):
    d.polygon([(x+s/2,y),(x+s,y+s*0.95),(x,y+s*0.95)],fill=col)
    d.rectangle([x+s*0.46,y+s*0.32,x+s*0.54,y+s*0.65],fill=(30,30,30,255))
    d.rectangle([x+s*0.46,y+s*0.73,x+s*0.54,y+s*0.82],fill=(30,30,30,255))
IS=12
def mkicon(fn,col):
    im=Image.new('RGBA',(IS*K,IS*K),(0,0,0,0)); fn(ImageDraw.Draw(im),0,0,IS*K-1,col)
    return im.resize((IS,IS),Image.LANCZOS)
TH=16
def mktext(s):
    f=ImageFont.truetype(FR,12*K); w=int(ImageDraw.Draw(Image.new('L',(1,1))).textlength(s,font=f)/K)+2
    im=Image.new('L',(w*K,TH*K),0); ImageDraw.Draw(im).text((K,TH*K//2),s,font=f,fill=255,anchor='lm')
    return im.resize((w,TH),Image.LANCZOS)
# v7.15 : icones BT, HP et alerte en blanc (teintees par le plugin selon couleur_bt/hp/alerte) ; OFF garde ses couleurs
B=[('BT',icon_hp,(255,255,255),"Bluetooth"),('HP',icon_spk,(255,255,255),"Haut-parleurs"),
   ('OFF',icon_off,(175,175,175),"BT éteint - allumer le module"),('WARN',icon_warn,(255,255,255),"Bluetooth alimenté")]
EN={'BT':"Bluetooth",'HP':"Speakers",'OFF':"BT off - turn the module on",'WARN':"Bluetooth powered"}
o=["/* genere par gen.py : badges style XMB (pastille translucide, texte lisse) */"]
o.append(f"#define BADGE_IS {IS}\n#define BADGE_TH {TH}\n#define BADGE_H 22")
# cap coverage table (radius 11, height 22) for left half, 0..255
import math
cap=[]
for y in range(22):
    row=[]
    for x in range(11):
        c=0
        for sy in range(4):
            for sx in range(4):
                px=x+(sx+0.5)/4; py=y+(sy+0.5)/4
                if (px-11)**2+(py-11)**2<=121: c+=1
        row.append(c*255//16)
    cap.append(row)
o.append("static const unsigned char BADGE_CAP[22][11] = {"+",".join("{"+",".join(map(str,r))+"}" for r in cap)+"};")
for name,fn,col,txt in B:
    ic=mkicon(fn,col+(255,)); px=list(ic.getdata())
    o.append(f"static const unsigned int ICO_{name}[{IS*IS}] = {{"+",".join("0x%08X"%((a<<24)|(b<<16)|(g<<8)|r) for r,g,b,a in px)+"};")
    t=mktext(txt); w=t.size[0]; d=list(t.getdata())
    pk=[]
    for i in range(0,len(d),2):
        a=d[i]>>4; b=(d[i+1]>>4) if i+1<len(d) else 0
        pk.append(a|(b<<4))
    o.append(f"#define TXTW_{name} {w}\nstatic const unsigned char TXT_{name}[{len(pk)}] = {{"+",".join(map(str,pk))+"};")
    t=mktext(EN[name]); w=t.size[0]; d=list(t.getdata()); pk=[]
    for i in range(0,len(d),2):
        a=d[i]>>4; b=(d[i+1]>>4) if i+1<len(d) else 0
        pk.append(a|(b<<4))
    o.append(f"#define TXTW_{name}_EN {w}\nstatic const unsigned char TXT_{name}_EN[{len(pk)}] = {{"+",".join(map(str,pk))+"};")
open('badges.h','w').write("\n".join(o)+"\n")
print("ok", [mktext(t).size for _,_,_,t in B])
