"""Independent eSH eDPCM decoder (written from documented facts, host-side reference)."""
import numpy as np

def load(path):
    return np.frombuffer(open(path,'rb').read(), dtype=np.uint8) & 0x1F

def word(m, a):
    return (int(m[a]) << 5) | int(m[a+1])

def unscramble(d):
    return (d & 0xF) | ((d & 0x100) >> 4) | ((d & 0xF0) << 1) | (d & 0x200)

# adaptive-step transition: derived below / filled by fit
def make_table():
    T = []
    return T

class Dec:
    def __init__(self, mem, table, trace=False):
        self.m = mem; self.T = table
        self.trace = trace
    def decode(self, addr, max_samples=10**7, max_blocks=10**6):
        m, T = self.m, self.T
        out = []; blocks = []
        pos = addr; cnt = 0
        idx = 0; cur = 512; cap = 0
        newblock = True
        events = []
        def fetch():
            nonlocal pos, cnt
            w0 = word(m, pos)
            if cnt <= 1:
                c = (w0 & 0xF) if cnt == 0 else ((w0 >> 4) & 0xF)
            else:
                w1 = word(m, pos+2)
                if cnt == 2: c = w1 & 0xF
                elif cnt == 3: c = (w1 >> 4) & 0xF
                else: c = ((w0 >> 8) & 3) | (((w1 >> 8) & 3) << 2)
            cnt += 1
            if cnt == 5:
                cnt = 0; pos += 4
            return c
        nblk = 0
        while len(out) < max_samples and nblk < max_blocks and pos + 4 < len(m):
            if newblock:
                hdr = word(m, pos+2)
                cur = unscramble(word(m, pos))
                cap = ((hdr >> 4) & 0xF) | ((hdr >> 5) & 0x10)
                # idx is NOT reset at a block start: it carries over from the previous block
                pos += 4; cnt = 0; newblock = False
                blocks.append((len(out), pos, hdr & 0xF, cap))
                out.append(cur); nblk += 1
                continue
            c = fetch()
            if c == 8:
                cmd = fetch()
                if cmd == 0:
                    events.append((len(out), 'stop')); break
                elif cmd in (4,5,6,7):
                    arg = fetch() if cmd != 4 else None
                    events.append((len(out), 'sil%d' % cmd, arg))
                    out.extend([512]*256); cur = 512; idx = 0
                elif cmd == 8:
                    if 0 < cnt <= 2: pos += 2
                    elif cnt >= 3: pos += 4
                    cnt = 0; newblock = True
                elif cmd in (0xE, 0xF):
                    arg = fetch(); events.append((len(out), 'port%d' % (3 if cmd==0xE else 4), arg))
                else:
                    events.append((len(out), 'unk%x' % cmd))
                continue
            ext = 0
            if c in (7, 15): ext = fetch()
            mag = 7 + ext if c in (7, 15) else (c & 7)
            d = mag * (idx + 1)
            cur = cur - d if c & 8 else cur + d
            cur = min(1023, max(0, cur))
            idx = min(T[idx][min(mag, 7)], cap)
            out.append(cur)
        return np.array(out, dtype=np.int32), blocks, events

def decode_pcm(m, addr, max_samples=10**7):
    """PCM section: 4-byte start (first sample + header), then one 10-bit sample per word;
    word 0 introduces a control word (low nibble = command, next nibble = argument)."""
    out = []; ev = []
    pos = addr
    hdr = word(m, pos+2)
    out.append(unscramble(word(m, pos))); pos += 4
    while len(out) < max_samples and pos + 4 < len(m):
        w = word(m, pos)
        if w == 0:
            c = word(m, pos+2); cmd = c & 0xF; arg = (c >> 4) & 0xF
            pos += 4
            if cmd == 0: ev.append((len(out), 'stop')); break
            if cmd in (4,5,6,7): out.extend([512]*256); ev.append((len(out), 'sil%d' % cmd, arg))
            elif cmd in (9,0xA,0xB,0xE,0xF): ev.append((len(out), 'port%x' % cmd, arg))
            else: ev.append((len(out), 'unk%x' % cmd))
        else:
            out.append(unscramble(w)); pos += 2
    return np.array(out, dtype=np.int32), ev

def section_type(m, addr):
    return 'pcm' if (int(m[addr+2]) & 0x08) else 'edpcm'
