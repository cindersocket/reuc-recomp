"""What the way into a small game texture does to a picture: shrinking with little smoothing, sharpening, the CMPR and RGB5A3 formats."""
import random
import torch,torch.nn.functional as F
def q(x,bits): m=2**bits-1; return (x*m).round()/m
def bc1(x):   # n,3,h,w: each 4x4 block gets two 565 colours and two between them, as the game's CMPR textures
    n,c,h,w=x.shape; b=F.unfold(x,4,stride=4).view(n,3,16,-1).permute(0,3,2,1).reshape(-1,16,3); m=b.mean(1,keepdim=True); d=b-m; v=(b.amax(1)-b.amin(1)+1e-4)[:,:,None]; cov=d.transpose(1,2)@d
    for _ in range(4): v=cov@v; v=v/(v.norm(dim=1,keepdim=True)+1e-8)
    p=(d@v)[...,0]; e0=m[:,0]+p.amax(1,keepdim=True)*v[...,0]; e1=m[:,0]+p.amin(1,keepdim=True)*v[...,0]
    l=torch.tensor([31.,63,31],device=x.device); e0=(e0.clamp(0,1)*l).round()/l; e1=(e1.clamp(0,1)*l).round()/l
    pal=torch.stack([e0,e1,e0*.625+e1*.375,e0*.375+e1*.625],1); i=((b[:,:,None]-pal[:,None])**2).sum(-1).argmin(-1); o=torch.gather(pal,1,i[...,None].expand(-1,-1,3))
    return F.fold(o.view(n,-1,16,3).permute(0,3,2,1).reshape(n,48,-1),(h,w),4,stride=4)
def degrade(h):   # what an artist's export to a small texture does
    r=random.random(); s=random.choice([0,0,0,.6,1.2,2.0])
    if s: t=torch.arange(-6,7,device=h.device)*1.; g=torch.exp(-t*t/2/s/s); g=(g/g.sum()); h=F.conv2d(F.conv2d(F.pad(h,(6,)*4,mode='replicate').flatten(0,1)[:,None],g[None,None,None]),g[None,None,:,None]).view(h.shape[0],4,h.shape[2],h.shape[3])
    if r<.5:   # shrunk with little or no smoothing: stair-steps, then perhaps a slight blur
        k=random.choice([1,1,2,2,3]); y,x=((1,1) if k==2 else (random.choice([1,2]),random.choice([1,2])) if k==1 else (random.choice([0,1]),random.choice([0,1]))); g=F.pad(F.avg_pool2d(h,k,1),(0,k-1,0,k-1),mode='replicate') if k>1 else h; l=g[...,y::4,x::4]
        m=random.choice([0,0,.15,.3]); l=l*(1-m)+m*F.avg_pool2d(F.pad(l,(1,)*4,mode='replicate'),3,1)
    else: l=F.avg_pool2d(h,4) if r<.75 else F.interpolate(h,scale_factor=.25,mode='bicubic',align_corners=False,antialias=False) if r<.83 else F.interpolate(F.avg_pool2d(h,2),scale_factor=.5,mode='bicubic',align_corners=False)
    return finish(h,l)
def crude(h):   # the start-up screens' look: hardly any smoothing left at an edge, and often resized a second time
    P=h.shape[-1]
    if random.random()<.35:
        a=F.avg_pool2d(h,2) if random.random()<.6 else h; m=F.interpolate(a,size=(int(P/4*random.uniform(.8,2)),int(P/4*random.uniform(.8,2))),mode='bilinear',align_corners=False); l=F.interpolate(m,size=P//4,mode=random.choice(['bilinear','bicubic']),align_corners=False)
    else: l=F.avg_pool2d(h,4)
    if random.random()<.7:   # fewer shades between the two sides of an edge
        p=F.pad(l,(1,)*4,mode='replicate'); hi=F.max_pool2d(p,3,1); lo=-F.max_pool2d(-p,3,1); g=random.uniform(1.3,4); l=lo+(hi-lo)*(((l-lo)/(hi-lo+1e-4)-random.uniform(.42,.58))*g+.5).clamp(0,1)
    return finish(h,l)
def finish(h,l):
    if random.random()<.3: l=l+random.uniform(.1,.5)*(l-F.avg_pool2d(F.pad(l,(1,)*4,mode='replicate'),3,1))   # sharpened, with its halo
    l=l.clamp(0,1); op=(h[:,3:].amin((1,2,3))>.99); a=l[:,3:]
    c=bc1(l[:,:3]); k=random.random(); opaque=torch.cat([c if k<.85 else l[:,:3],torch.ones_like(a)],1)
    A=q(a,3); s_=torch.where(a>.01,l[:,:3]/a.clamp(min=.01),l[:,:3]).clamp(0,1); tr=torch.cat([torch.where(A>.99,q(s_,5),q(s_,4))*A,A],1)
    return torch.where(op[:,None,None,None],opaque,tr)
