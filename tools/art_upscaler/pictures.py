"""Draws the training pictures into the current folder (hi.npy, fhi.npy, flo.npy) from its fonts/ and icons/: pictures.py count

Made-up logos with the outlines, fills, stripes and small print that logos have, and sheets of small letters. Nothing from a game or a company."""
import glob,math,random,sys
import numpy as np
from PIL import Image,ImageDraw,ImageFont,ImageChops,ImageFilter
from fontTools.ttLib import TTFont
from shapes import colour,sheet as shapes
N=1024; SS=2; n=N*SS
def cmap(f): return [chr(c) for c in TTFont(f,fontNumber=0,lazy=True).getBestCmap()]
TEXT=sorted(glob.glob('fonts/*.ttf')); ICON=sorted(glob.glob('icons/*.?tf'))
SYM={f:[c for c in cmap(f) if ord(c)>0x20 and not c.isalnum() and not(0xE0000<=ord(c)<0xF0000)] for f in ICON}
W='north river atlas delta copper lantern signal velvet orbit granite maple tundra ember quartz harbor falcon meadow cobalt zenith willow prairie anchor summit cedar comet drift glacier hollow indigo juniper kestrel lumen mosaic nectar opal pepper quiver raven saffron thistle umber vertex wander yarrow zephyr studio works systems media labs audio games motion digital sound film press'.split()
def word(r,small=False):
    k=r.random()
    t=r.choice(W) if k<.65 else ''.join(r.choice('ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789&!?.-') for _ in range(r.randint(2,9)))
    if small and r.random()<.5: t+=' '+r.choice(W)
    return r.choice([t.upper(),t.upper(),t.title(),t])+(r.choice(['™','®','©']) if r.random()<.15 else '')
def fnt(f,s):
    F=ImageFont.truetype(f,int(s))
    try:
        ax=F.get_variation_axes(); F.set_variation_by_axes([random.uniform(a['minimum'],a['maximum']) for a in ax])
    except Exception: pass
    return F
def glyph(r,t,f,s,stroke=0):
    F=fnt(f,s); b=F.getbbox(t,stroke_width=stroke); w,h=b[2]-b[0]+8,b[3]-b[1]+8
    if w<12 or h<12 or w>2*n or h>n: return None
    m=Image.new('L',(w,h)); ImageDraw.Draw(m).text((4-b[0],4-b[1]),t,font=F,fill=255,stroke_width=stroke); return m
def fill(r,size):
    w,h=size; k=r.random()
    if k<.6: return Image.new('RGB',size,colour(r))
    a,b=np.array(colour(r),float),np.array(colour(r),float); g=np.linspace(0,1,h)[:,None,None] if r.random()<.7 else np.linspace(0,1,w)[None,:,None]
    c=np.broadcast_to(a+(b-a)*g,(h,w,3)).copy()
    if k>.85:   # worn, blotched paint
        q=np.random.default_rng(r.randrange(1<<30)); z=Image.fromarray((q.random((max(2,h//r.randint(14,60)),max(2,w//r.randint(14,60))))*255).astype('uint8')).resize(size,Image.BICUBIC); c[np.asarray(z)>r.randint(130,190)]=colour(r)
    return Image.fromarray(c.clip(0,255).astype('uint8'))
def grow(m,k):   # an outline: the mask made k pixels wider
    p=Image.new('L',(m.width+2*k,m.height+2*k)); p.paste(m,(k,k)); d=p.filter(ImageFilter.GaussianBlur(k)); return d.point(lambda v:max(0,min(255,(v-34)*max(12,k))))   # a hard edge
def logo(seed):
    r=random.Random(seed); random.seed(seed); opaque=r.random()<.65
    im=Image.new('RGBA',(n,n),(*r.choice([(0,0,0),(0,0,0),(0,0,0),(255,255,255),(255,255,255),colour(r)]),255) if opaque else (0,0,0,0))
    def put(m,x,y):
        if m is None: return
        if r.random()<.4: m=m.resize((max(8,int(m.width*r.uniform(.55,1.45))),m.height),Image.LANCZOS)
        if r.random()<.15: m=m.rotate(r.uniform(-30,30),Image.BICUBIC,expand=True)
        if r.random()<.15: m=ImageChops.multiply(m,stripes(m.size))
        ks=sorted((int(r.uniform(5,34)) for _ in range(r.choice([0,0,0,1,1,2]))),reverse=True)
        for k in ks: g=grow(m,k); c=fill(r,g.size).convert('RGBA'); c.putalpha(g); im.alpha_composite(c,(max(0,x-k),max(0,y-k))) if x>=k and y>=k else None
        c=fill(r,m.size).convert('RGBA'); c.putalpha(m); im.alpha_composite(c,(x,y))
    def stripes(size):
        w,h=size; p=r.uniform(16,70); a=r.uniform(0,math.pi); y,x=np.mgrid[0:h,0:w]; v=(x*math.cos(a)+y*math.sin(a)+r.uniform(-9,9)*np.sin(x/r.uniform(30,120)))%p; e=np.minimum(v,p-v)-p*r.uniform(.12,.3)
        return Image.fromarray((e.clip(-1,1)*127+128).astype('uint8'))
    for gy in range(3):
        for gx in range(2):
            x,y=gx*n//2+r.randint(0,90)+40,gy*n//3+r.randint(0,90)+40; f=r.choice(ICON); s=math.exp(r.uniform(math.log(70),math.log(520)))
            k=r.random()
            if k<.72: g=glyph(r,r.choice(SYM[f]),f,s); put(g,x,y)
            else: g=None
            tx=x+(g.width+20 if g and r.random()<.6 else 0); T=r.choice(TEXT); put(glyph(r,word(r),T,math.exp(r.uniform(math.log(60),math.log(330)))),min(tx,n-60),y+r.randint(0,160))
            put(glyph(r,word(r,True),r.choice(TEXT),math.exp(r.uniform(math.log(44),math.log(120)))),x,min(n-150,y+r.randint(330,520)))
    a=np.asarray(im).astype(np.float32); a[...,:3]*=a[...,3:]/255; return a.reshape(N,SS,N,SS,4).mean((1,3)).round().astype(np.uint8)
def make(i):
    return shapes(i) if i%4==0 else logo(i)
def small(seed):   # a font sheet: letters rendered by FreeType at their small size, with a black border, beside the same letters at four times the size
    r=random.Random(seed); hi=np.zeros((N,N,4),np.uint8); lo=np.zeros((N//4,N//4,4),np.uint8); f=r.choice(TEXT); s=r.randint(13,30); k=r.choice([0,1,2,2,2]); random.seed(seed)
    out=[]
    for z in (1,4):
        F=ImageFont.truetype(f,s*z); a=Image.new('L',(N//4*z,)*2); b=a.copy(); q=random.Random(seed)
        for y in range(4,240,int(s*1.5)+4):
            x=4
            while x<240: t=q.choice('ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789&?!'); ImageDraw.Draw(a).text((x*z,y*z),t,font=F,fill=255); ImageDraw.Draw(b).text((x*z,y*z),t,font=F,fill=255,stroke_width=k*z); x+=int(s*1.0)+3
        A,B=np.asarray(a),np.maximum(np.asarray(a),np.asarray(b)); out.append(np.dstack([A,A,A,B]))
    return out[1],out[0]
if __name__=='__main__':
    from multiprocessing import Pool
    c=int(sys.argv[1]); o=np.lib.format.open_memmap('hi.npy','w+',np.uint8,(c,N,N,4))
    with Pool(12) as p:
        for i,a in enumerate(p.imap(make,range(c),chunksize=4)): o[i]=a
        P=p.map(small,range(c//8),chunksize=2)
    np.save('fhi.npy',np.stack([a for a,_ in P])); np.save('flo.npy',np.stack([b for _,b in P]))
    print(o.shape,len(TEXT),'text fonts',sum(map(len,SYM.values())),'symbols')
