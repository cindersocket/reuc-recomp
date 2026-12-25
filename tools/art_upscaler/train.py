"""Trains the network on the made-up pictures: train.py seconds out.pt [--channels 48 --blocks 8] [--start other.pt] [--score folder]

--score: a folder with NAME.png and NAME-large.png (four times the size, drawn by hand). They never train the network, they only measure it (1 = no better
than plain enlarging, 0 = the hand-drawn picture) and choose which state of the weights is kept. Without it the last state is kept."""
import argparse,math,pathlib,random,time
import numpy as np,torch,torch.nn.functional as F
from PIL import Image
from damage import degrade,crude,q
D='mps' if torch.backends.mps.is_available() else 'cuda' if torch.cuda.is_available() else 'cpu'
class Block(torch.nn.Module):
    def __init__(s,c): super().__init__(); s.a=torch.nn.Conv2d(c,c,3,padding=1); s.b=torch.nn.Conv2d(c,c,3,padding=1)
    def forward(s,x): return x+s.b(F.relu(s.a(x)))
class EDSR(torch.nn.Module):   # Lim et al. 2017, small, over a bilinear enlargement
    def __init__(s,c,n):
        super().__init__(); s.head=torch.nn.Conv2d(4,c,3,padding=1); s.body=torch.nn.Sequential(*[Block(c) for _ in range(n)]); s.join=torch.nn.Conv2d(c,c,3,padding=1); s.tail=torch.nn.Conv2d(c,64,3,padding=1)
        for b in s.body: b.b.weight.data*=.1; b.b.bias.data.zero_()
    def forward(s,x): y=s.head(x-.5); y=y+s.join(s.body(y)); return F.interpolate(x,scale_factor=4,mode='bilinear',align_corners=False)+F.pixel_shuffle(s.tail(y),4)
def pm(path): a=np.asarray(Image.open(path).convert('RGBA')).astype(np.float32)/255; a[...,:3]*=a[...,3:]; return torch.from_numpy(a.copy()).permute(2,0,1)[None].to(D)
def cases(folder):
    o=[]
    for large in sorted(pathlib.Path(folder).glob('*-large.png')):
        r=pm(large); t=pm(large.with_name(large.name.replace('-large',''))); plain=(F.interpolate(t,scale_factor=4,mode='bicubic',align_corners=False).clamp(0,1)-r)[:,:3].abs().mean().item(); o.append((large.name[:-10],t,r,plain))
    return o
def score(m,C):
    with torch.no_grad(): e={n:(m(t).clamp(0,1)-r)[:,:3].abs().mean().item()/plain for n,t,r,plain in C}
    return sum(e.values())/len(e),e
if __name__=='__main__':
    A=argparse.ArgumentParser(description=__doc__,formatter_class=argparse.RawDescriptionHelpFormatter); A.add_argument('seconds',type=float); A.add_argument('out'); A.add_argument('--channels',type=int,default=48); A.add_argument('--blocks',type=int,default=8); A.add_argument('--start'); A.add_argument('--score'); A=A.parse_args()
    secs,out,c,n=A.seconds,A.out,A.channels,A.blocks; B,P=24,128; marks=24; torch.manual_seed(3); random.seed(3)
    hi=torch.from_numpy(np.load('hi.npy',mmap_mode='r').copy()).permute(0,3,1,2); fh,fl=(torch.from_numpy(np.load(f)).permute(0,3,1,2) for f in('fhi.npy','flo.npy'))
    m=EDSR(c,n).to(D)
    if A.start: m.load_state_dict(torch.load(A.start)[2])
    ema=EDSR(c,n).to(D); ema.load_state_dict(m.state_dict()); o=torch.optim.AdamW(m.parameters(),1e-3,betas=(.9,.99),weight_decay=1e-4); C=cases(A.score) if A.score else []; print('parameters',sum(p.numel() for p in m.parameters()),'on',D,flush=True)
    t0=time.time(); i=0; best=9; nxt=secs/marks
    sob=torch.tensor([[-1.,0,1],[-2,0,2],[-1,0,1]],device=D)/8; K=torch.stack([sob,sob.T])[:,None]
    def edges(x): b,k,h,w=x.shape; return F.conv2d(x.reshape(b*k,1,h,w),K)
    while (el:=time.time()-t0)<secs:
        for g in o.param_groups: g['lr']=(6e-4 if A.start else 1e-3)*min(1,i/500+.02)*(.5+.5*math.cos(math.pi*min(1,el/secs)))+2e-6
        h=[]
        while len(h)<B:
            k,y,x=random.randrange(len(hi)),random.randrange(1024-P),random.randrange(1024-P); w=hi[k,:,y:y+P,x:x+P]
            if w[:, ::4, ::4].float().std((1,2)).max()>6 or random.random()<.04: h.append(w.flip(random.choice([1,2])) if random.random()<.4 else w)
        h=torch.stack(h).to(D).float()/255; G=6; l=torch.cat([(crude if j>=G else degrade)(h[j:j+G]) for j in range(0,B,G)])   # four kinds of damage in every batch
        fy,fx,fk=random.randrange(256-P//4),random.randrange(256-P//4),torch.randint(len(fh),(4,)); H=fh[fk][:,:,fy*4:fy*4+P,fx*4:fx*4+P].to(D).float()/255; L=q(fl[fk][:,:,fy:fy+P//4,fx:fx+P//4].to(D).float()/255,4)
        h=torch.cat([h,H]); l=torch.cat([l,L]); y=m(l); a,b=y[...,8:-8,8:-8],h[...,8:-8,8:-8]; d=a-b
        loss=(d*d+1e-6).sqrt().mean()+(edges(a)-edges(b)).abs().mean()*1.5
        o.zero_grad(); loss.backward(); torch.nn.utils.clip_grad_norm_(m.parameters(),1.); o.step(); i+=1
        with torch.no_grad():
            z=min(.999,i/(i+20)); [e.lerp_(p,1-z) for e,p in zip(ema.parameters(),m.parameters())]
        if el>nxt or el>secs-1 and el>nxt-1:
            nxt+=secs/marks; print(f'{el:5.0f}s step {i} loss {loss.item():.4f}',end=' ' if C else '\n',flush=True)
            if C:
                v,e=score(ema,C); print(f'score {v:.4f}',{k:round(x,3) for k,x in e.items()},flush=True)
                if v<best: best=v; torch.save((c,n,ema.state_dict()),out)
    v=score(ema,C)[0] if C else -1; print('end, step',i,f'score {v:.4f}' if C else '')
    if v<best: torch.save((c,n,ema.state_dict()),out)
