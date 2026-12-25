"""Random shapes and words of many scripts at four times the final size: 1024x1024 RGBA, colour multiplied by alpha."""
import glob,math,random
import numpy as np
from PIL import Image,ImageDraw,ImageFont
from fontTools.ttLib import TTFont
F=sorted(glob.glob('fonts/*.ttf'))
def chars(f):
    l=[chr(x) for x in TTFont(f,fontNumber=0,lazy=True).getBestCmap() if chr(x).isalnum()]; a=[ch for ch in l if ch.isascii()]; return a if len(a)>50 else l[:400]
CH={f:chars(f) for f in F}; F=[f for f in F if CH[f]]; LATIN=[f for f in F if 'A' in CH[f]]
SS=2; N=1024
def colour(r):
    k=r.random()
    if k<.3: return (255,255,255)
    if k<.42: return (0,0,0)
    if k<.55: v=r.randrange(256); return (v,v,v)
    return tuple(int(255*min(1,max(0,r.gauss(m,.35)))) for m in r.choice([(.9,.1,.1),(.1,.3,.8),(.95,.85,.1),(.5,.5,.5),(.1,.6,.2),(.4,.1,.5)]))
def sheet(seed):
    r=random.Random(seed); n=N*SS; opaque=r.random()<.65
    im=Image.new('RGBA',(n,n),(*(r.choice([(0,0,0),(0,0,0),(255,255,255),colour(r)])),255) if opaque else (0,0,0,0))
    def layer(draw,box=None):
        l=Image.new('L',(n,n)); draw(ImageDraw.Draw(l)); a=r.uniform(-45,45) if r.random()<.45 else 0
        if a: l=l.rotate(a,Image.BICUBIC,center=(r.randrange(n),r.randrange(n)))
        return l
    def paint(mask):
        if r.random()<.2:   # a gradient
            g=np.linspace(0,1,n)[None,:,None]; g=g if r.random()<.5 else g.transpose(1,0,2); a,b=np.array(colour(r)),np.array(colour(r)); c=Image.fromarray(np.broadcast_to(a+(b-a)*g,(n,n,3)).astype('uint8')).convert('RGBA')
        else: c=Image.new('RGBA',(n,n),(*colour(r),255))
        if r.random()<.12: mask=mask.point(lambda v,o=r.uniform(.3,.9):int(v*o))
        c.putalpha(mask); im.alpha_composite(c)
    for _ in range(r.randint(9,16)):
        k=r.random(); x,y=r.randrange(n),r.randrange(n); s=int(n*r.uniform(.02,.25))
        if k<.42:   # words, sometimes outlined, squeezed or slanted
            fn=r.choice(LATIN) if r.random()<.6 else r.choice(F); f=ImageFont.truetype(fn,max(24,int(n*math.exp(r.uniform(math.log(.018),math.log(.22)))))); t=''.join(r.choice(CH[fn]+[' ']) for _ in range(r.randint(1,14))); w=r.randint(4,40) if r.random()<.35 else 0; fat=r.randint(0,6)
            pos=(x-n//3,y); sq=r.uniform(.5,1.4); sl=r.choice([0,0,r.uniform(-.4,.4)])
            def go(sw):
                m=Image.new('L',(n,n)); ImageDraw.Draw(m).text(pos,t,font=f,fill=255,stroke_width=sw); return m.transform((n,n),Image.AFFINE,(1/sq,sl,(1-1/sq)*pos[0]-sl*pos[1],0,1,0),Image.BICUBIC)
            if w: paint(go(w+fat))
            paint(go(fat))
        elif k<.62:   # stripes and fans
            p=int(r.uniform(2.2,9)*4*SS); w=p*r.uniform(.25,.75); bx=(x,y,x+3*s,y+3*s); lean=r.uniform(-1.5,1.5); fan=r.uniform(-.25,.25) if r.random()<.4 else 0; curve=r.uniform(-.0012,.0012) if r.random()<.5 else 0
            def d(g):
                for i in range(int(3*s/p)+1):
                    pts=[(bx[0]+i*p+(lean+fan*i/8)*q+curve*q*q,bx[1]+q) for q in range(0,3*s,max(8,s//12))]
                    if len(pts)>1: g.line(pts,fill=255,width=int(w),joint='curve')
            paint(layer(d))
        elif k<.74:
            e=(x,y,x+s*r.uniform(.3,2),y+s*r.uniform(.3,2)); w=int(r.uniform(4,60)); o=r.random()<.5; paint(layer(lambda g:g.ellipse(e,fill=None if o else 255,outline=255,width=w)))
        elif k<.86:
            e=(x,y,x+s*r.uniform(.5,3),y+s*r.uniform(.5,3)); q=r.uniform(0,.3)*s; w=int(r.uniform(6,40)); o=r.random()<.5; paint(layer(lambda g:g.rounded_rectangle(e,q,fill=None if o else 255,outline=255,width=w)))
        elif k<.95:
            c=[(x+s*math.cos(t)*u,y+s*math.sin(t)*u) for t,u in ((i*2*math.pi/9,r.uniform(.3,1.2)) for i in range(9))][:r.choice([3,4,5,9])]; paint(layer(lambda g:g.polygon(c,fill=255)))
        else:   # small dots
            q=s/8; paint(layer(lambda g:[g.ellipse((x+i*3*q,y+j*3*q,x+i*3*q+q*(1+i/6),y+j*3*q+q*1.3),fill=255) for i in range(6) for j in range(6)]))
    a=np.asarray(im).astype(np.float32); a[...,:3]*=a[...,3:]/255; a=a.reshape(N,SS,N,SS,4).mean((1,3))   # premultiplied
    return a.round().astype(np.uint8)
