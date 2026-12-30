import sys; sys.path.insert(0,'.')
import eshdec_ref as eshdec
REG1A={0:'A,STATUS',1:'A,P1',2:'A,P2',3:'A,P3',4:'A,P4',5:'A,VOL',7:'A,MARK',8:'TDAOPT',10:'RLCA',11:'RRCA',12:'INCDP',13:'A,DATAL',14:'A,DATAM',15:'A,DATAH'}
REG1B={0:'TIMER,A',1:'CFLAG,A',2:'P2,A',3:'P3,A',4:'P4,A',5:'P5,A',6:'PVO,A',7:'TMODE,A',8:'FMODE,A',9:'AMODE,A',10:'P2S,A',11:'P3S,A',12:'P4S,A',13:'RATEH,A',14:'RATEL,A',15:'VOL,A'}
def dis(m, a):
    """returns (text, length_in_words)"""
    op=int(m[a]); x=int(m[a+1]); hi=x>=16; n=x&15
    if op<=7: return ('JMP page-short 0x%02x'%(((op&7)<<5)|x),1)
    if op in (8,9,10):
        w2=eshdec.word(m,a+2); dest=((x&15)<<10)|w2
        return (['JMP','CJC','CJP'][op-8]+' 0x%04x'%dest,2)
    if op==0x0D:
        w2=eshdec.word(m,a+2); return ('PLAY 0x%x  (byte 0x%x)'%((w2<<5)|x,((w2<<5)|x)*64),2)
    if 0x10<=op<=0x17: return ('MOV M%d,#%d'%(n,((op&7)<<1)|(1 if hi else 0)),1)
    if op==0x18:
        if not hi: return ({0:'NOP',2:'RET',3:'PAUSE',4:'CALL',7:'END',9:'STOP',10:'RSTTF',11:'RSTCF'}.get(x,'?18.%02x'%x),1)
        return ('AND A,M%d'%n,1)
    if op==0x19: return (('XOR' if hi else 'OR')+' A,M%d'%n,1)
    if op==0x1A:
        if hi: return ('PAGE%d'%(x-16) if x<=0x17 else '?1A.%02x'%x,1)
        return ('MOV '+REG1A.get(x,'?%02x'%x),1)
    if op==0x1B:
        if hi: return ('MOV M%d,A'%n,1)
        return ('MOV '+REG1B.get(x,'?%02x'%x),1)
    if op==0x1C: return (('MOV A,#%d' if hi else 'CAJE-cmp A,#%d')%n,1)
    if op==0x1D: return (('SUB A,#%d' if hi else 'ADD A,#%d')%n,1)
    if op==0x1E: return (('MOV A,M%d' if hi else 'CAJE-cmp A,M%d')%n,1)
    if op==0x1F: return (('SUB A,M%d' if hi else 'ADD A,M%d')%n,1)
    return ('?',1)
if __name__=="__main__":
    m=eshdec.load(sys.argv[1]); a=int(sys.argv[2],0); n=int(sys.argv[3],0)
    for _ in range(n):
        t,l=dis(m,a); print('%05x(w%04x): %s  %s'%(a,a//2,' '.join('%03x'%eshdec.word(m,a+2*i) for i in range(l)),t)); a+=2*l
