# NOTE (2026-12-26): this tool restarts idx at 0 for every block, which is the bug that caused the ~105-count block-boundary error.
# The real decoder carries the index across blocks (see eshdec_ref.py); the objective below is kept for reference only.
import sys; sys.path.insert(0,'/tmp/esh_new')
import eshdec, numpy as np
from tab import table
T=table()
def tokens(m,addr):
    """framing only (law independent): list of blocks (abs,hdr,cap,[(code,ext)...]) for consecutive full blocks"""
    pos=addr; cnt=0; blocks=[]; cur=None
    def fetch():
        nonlocal pos,cnt
        w0=eshdec.word(m,pos)
        if cnt<=1: c=(w0&15) if cnt==0 else ((w0>>4)&15)
        else:
            w1=eshdec.word(m,pos+2)
            c=(w1&15) if cnt==2 else ((w1>>4)&15) if cnt==3 else (((w0>>8)&3)|(((w1>>8)&3)<<2))
        cnt+=1
        if cnt==5: cnt=0; pos+=4
        return c
    newb=True
    while pos+8<len(m):
        if newb:
            h=eshdec.word(m,pos+2); a=eshdec.unscramble(eshdec.word(m,pos))
            cap=((h>>4)&15)|((h>>5)&16)
            cur=dict(abs=a,hdr=h,cap=cap,tok=[],clean=True); blocks.append(cur)
            pos+=4;cnt=0;newb=False; continue
        c=fetch()
        if c==8:
            cmd=fetch()
            if cmd==0: break
            if cmd==8:
                if 0<cnt<=2: pos+=2
                elif cnt>=3: pos+=4
                cnt=0; newb=True; continue
            cur['clean']=False
            if cmd in(5,6,7,0xE,0xF): fetch()
            if cmd in (0xE,0xF): continue
            newb=True if False else False
            continue
        if c in(7,15): cur['tok'].append((c,fetch()))
        else: cur['tok'].append((c,0))
    return blocks
def run(blocks,law):
    errs=[]
    for k in range(len(blocks)-1):
        b=blocks[k]; n=blocks[k+1]
        if not b['clean'] or len(b['tok'])<200: continue
        end=law(b); errs.append(end-n['abs'])
    return np.array(errs)
def law_ref(b):
    cur=b['abs']; idx=0; cap=b['cap']
    for c,e in b['tok']:
        mag=7+e if c in(7,15) else c&7
        d=mag*(idx+1); cur=cur-d if c&8 else cur+d
        cur=min(1023,max(0,cur)); idx=min(T[idx][min(mag,7)],cap)
    return cur
if __name__=='__main__':
    files=[('Kesha','0179afec-Kesha_Shaking_Reaper.BIN',0xa40),('Club','bec2afc0-Grave_Ravers_-_Club_Cant_Handle_Me_Skeleton_1.bin',0x1040)]
    for nm,fn,a in files:
        m=eshdec.load('/mnt/user-data/uploads/'+fn); B=tokens(m,a)
        print(nm,'blocks',len(B),'clean',sum(b['clean'] for b in B),'toks per block',np.mean([len(b['tok']) for b in B]))
        e=run(B,law_ref); print(' ref law: mean|err| %.1f median %.1f p90 %.1f'%(np.abs(e).mean(),np.median(np.abs(e)),np.percentile(np.abs(e),90)))
