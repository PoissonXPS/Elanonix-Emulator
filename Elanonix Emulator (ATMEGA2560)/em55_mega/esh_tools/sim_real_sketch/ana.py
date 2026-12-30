import sys, os; sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
import numpy as np, eshdec_ref as eshdec
from tab import table
T=table()
fn=sys.argv[1]
b=open(fn,'rb').read(); n=len(b)//5; a=np.frombuffer(b[:n*5],dtype=np.uint8).reshape(-1,5)
t=a[:,:4].copy().view(np.uint32).ravel().astype(np.int64); v=a[:,4]
# usage: ana.py ocr.bin image.bin [start_byte_of_the_eDPCM_section]
m=eshdec.load(sys.argv[2]); sec=int(sys.argv[3],0) if len(sys.argv)>3 else 0xa40
out,_,_=eshdec.Dec(m,T).decode(sec,max_samples=200000,max_blocks=10000); ref=(out>>2).astype(np.uint8)
start=next(i for i in range(len(v)-64) if np.array_equal(v[i:i+32],ref[:32]))
k=min(len(v)-start,len(ref)); seg=v[start:start+k]
bad=np.nonzero(seg!=ref[:k])[0]
print('mismatches vs PC decode:',len(bad),'of',k,'first',bad[:3])
dt=np.diff(t[start:start+k]); off=t[start:start+k]-np.arange(k)*1152; off-=int(np.median(off))
print('write jitter std %.1f us p-p %.1f us ; intervals >1352: %d  <952: %d'%(off.std()/16,(off.max()-off.min())/16,(dt>1352).sum(),(dt<952).sum()))
