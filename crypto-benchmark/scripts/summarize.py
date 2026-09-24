#!/usr/bin/env python3
"""Exclude an entire boot/case if ANY first, warmup, or measured operation fails."""
import csv
import math
from pathlib import Path
import statistics
import sys
root=Path(sys.argv[1] if len(sys.argv)>1 else 'results')
groups={}
with (root/'samples.csv').open() as f:
    for row in csv.DictReader(f):
        key=(int(row['boot']),row['case'],int(row['bytes']))
        groups.setdefault(key,[]).append({k:int(row[k]) for k in ['iteration','us','heap_before','heap_after','valid']})
with (root/'summary.csv').open('w',newline='') as f:
    w=csv.writer(f);w.writerow(['boot','case','bytes','status','first_us','median_us','p95_us','min_us','max_us','ops_per_second','bytes_per_second','min_heap','heap_delta'])
    for (boot,name,n),rows in groups.items():
        good=all(r['valid'] for r in rows) and sorted(r['iteration'] for r in rows)==list(range(-6,100))
        first=next((r['us'] for r in rows if r['iteration']==-6),'')
        times=sorted(r['us'] for r in rows if r['iteration']>=0)
        med=statistics.median(times) if good else 0
        w.writerow([boot,name,n,'PASS' if good else 'INVALID',first,
                    med if good else '',times[math.ceil(.95*len(times))-1] if good else '',
                    min(times) if good else '',max(times) if good else '',
                    round(1e6/med,2) if med else '',round(n*1e6/med,2) if med and n else '',
                    min(r['heap_after'] for r in rows),rows[-1]['heap_before']-rows[0]['heap_before']])
print(f'Wrote {len(groups)} summaries to {root / "summary.csv"}')
