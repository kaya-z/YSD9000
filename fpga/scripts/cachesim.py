#!/usr/bin/env python3
# ============================================================
# YSD9000_poc  fpga/scripts/cachesim.py
# Version : 0.1.0
# Date    : 2026-10-21
# History :
#   0.1.0  2026-10-21  Initial release.
# ============================================================
"""cachesim.py TRACE TOTAL_CLOCKS: what a cache between the CPU and the PSRAM would save (docs/CACHE.md).  TRACE is written by `ysd-sim -mem fpga/timing/tn9k.tim -atrace FILE`
(4 bytes per bus cycle: physical address << 3 | kind), TOTAL_CLOCKS is the length of the run (or of the part that the trace covers) in clocks.  The RAM clocks are those of
fpga/timing/tn9k.tim (read 8, write 5); a hit costs 6 (the time of the boot RAM); a miss costs the 8 of an uncached read and fills a line, each further word 1.5 clocks
(the line is read in the PSRAM clock domain, 18 x the CPU clock).  Write through, no write allocate; reads allocate; LRU."""
import numpy as np, sys
a=np.fromfile(sys.argv[1],dtype=np.uint32)
pa=(a>>3).astype(np.int64); kind=(a&7).astype(np.int8)
ram=pa<0x80000
TOTAL=float(sys.argv[2])               # total clocks of the run (ysd-sim -mem)
pa=pa[ram]; kind=kind[ram]
nrd=int(((kind==0)|(kind==3)).sum()); nwr=int(((kind==1)|(kind==2)).sum()); nf=int((kind==3).sum())
print('RAM bus cycles: %d  (fetch %d, data read %d, write %d)  of %d accesses in all'%(len(pa),nf,nrd-nf,nwr,len(a)))
RD=8; WR=5; HIT=6
base=nrd*RD+nwr*WR
print('RAM clocks now: %d = %.1f%% of the run (%d)'%(base,100*base/TOTAL,TOTAL))
print('ideal cache (every read a hit, writes as now): saves %d = x%.3f'%(nrd*(RD-HIT), TOTAL/(TOTAL-nrd*(RD-HIT))))
def run(size,line,ways,only_fetch=False,f=1.5,posted=False):
    sets=size//(line*ways); words=line//2
    tags=-np.ones((sets,ways),dtype=np.int64); age=np.zeros((sets,ways),dtype=np.int64)
    t=0; saved=0.0; hits=0; reads=0
    L=pa; K=kind
    blk=(L//line); idx=blk%sets; tg=blk//sets
    for i in range(len(L)):
        k=K[i]
        if k==1 or k==2:
            if posted: saved+=1          # a posted write is acknowledged at once (4 instead of 5)
            continue
        if only_fetch and k!=3: continue
        reads+=1
        s=idx[i]; tgi=tg[i]; row=tags[s]
        w=-1
        for j in range(ways):
            if row[j]==tgi: w=j;break
        t+=1
        if w>=0:
            hits+=1; saved+=RD-HIT; age[s,w]=t
        else:
            v=int(np.argmin(age[s])); tags[s,v]=tgi; age[s,v]=t
            saved-= (words-1)*f          # the rest of the line
    return saved,hits/max(reads,1)
cfgs=[(256,8,1),(512,8,1),(512,16,1),(1024,8,1),(1024,16,1),(1024,16,2),(2048,16,1),(2048,16,2),(4096,16,2)]
for only in (False,True):
    print('--- %s cache, write-through, line fill in the PSRAM clock domain (1.5 clocks per extra word)'%('instruction only' if only else 'unified (instruction + data)'))
    for size,line,ways in cfgs:
        sv,hr=run(size,line,ways,only)
        print('  %5d B, %2d B lines, %d-way: hit rate %5.1f%%  saves %9d clocks  speed x%.3f'%(size,line,ways,100*hr,sv,TOTAL/(TOTAL-sv)))
