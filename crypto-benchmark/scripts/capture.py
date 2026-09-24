#!/usr/bin/env python3
"""Capture three suites, requesting a real ESP.restart between suites."""
import argparse
import csv
import json
from pathlib import Path
import time
import serial
from verify import verify, selftest
selftest()

p=argparse.ArgumentParser()
p.add_argument('--port', default='/dev/cu.usbmodem1101')
p.add_argument('--smoke',action='store_true')
p.add_argument('--boots', type=int, default=3)
p.add_argument('--output', type=Path, default=Path('results'))
p.add_argument('--timeout',type=float,default=7200)
a=p.parse_args(); a.output.mkdir(parents=True,exist_ok=True)
with (a.output/'samples.csv').open('w',newline='') as f, (a.output/'serial.log').open('w') as log:
    writer=csv.writer(f);writer.writerow(['boot','case','bytes','iteration','us','heap_before','heap_after','valid'])
    metadata={}
    for boot in range(1,a.boots+1):
        # Reopen after reboot because USB CDC may disappear briefly.
        deadline=time.monotonic()+30
        while True:
            try:
                ser=serial.Serial(a.port,115200,timeout=1);break
            except serial.SerialException:
                if time.monotonic()>deadline:raise
                time.sleep(.5)
        time.sleep(2)
        if boot==1:
            ser.write(b'R');ser.flush();time.sleep(.3);ser.close();time.sleep(3)
            ser=serial.Serial(a.port,115200,timeout=1);time.sleep(1)
        ser.reset_input_buffer();ser.write(b'T' if a.smoke else b'G');ser.flush()
        deadline=time.monotonic()+a.timeout
        metadata[str(boot)]={}; complete=False; samples={}
        while time.monotonic()<deadline:
            line=ser.readline().decode('utf-8',errors='replace').strip()
            if not line:continue
            log.write(f'{boot}:{line}\n');log.flush()
            if line.startswith('VERIFY,'):
                _,pub,msg,sig=line.split(',')
                ok=verify(pub,msg,sig)
                ser.write(b'Y' if ok else b'N');ser.flush()
                if not ok:print(f'Failed signature validation on boot {boot}',flush=True)
            elif line.startswith('META,'):
                _,key,value=line.split(',',2);metadata[str(boot)][key]=value
            elif line.startswith('SAMPLE,'):
                row=line.split(',')[1:]
                if len(row)!=7:raise RuntimeError('Malformed sample')
                key=(row[0],int(row[1]),int(row[2]))
                if key in samples:raise RuntimeError(f'Duplicate sample: {key}')
                samples[key]=int(row[-1])
                writer.writerow([boot,*row]);f.flush()
            elif line.startswith('CASE,'):
                print(f'boot {boot}: {line}',flush=True)
            elif line.startswith('FATAL,') or 'Guru Meditation' in line or 'assert failed' in line:
                raise RuntimeError(line)
            elif line.startswith('DONE,'):
                metadata[str(boot)]['failed_operations']=int(line.split(',')[1]);complete=True
                print(f'boot {boot}: {line}',flush=True);break
        if not complete:raise RuntimeError(f'Boot {boot} did not complete')
        expected=set(range(-6,1 if a.smoke else 100))
        cases={(name,n) for name,n,i in samples}
        incomplete={str(case): sorted(expected-{i for name,n,i in samples if (name,n)==case}) for case in cases}
        incomplete={case: missing for case,missing in incomplete.items() if missing}
        if len(cases)!=67 or incomplete:
            raise RuntimeError(f'Incomplete serial capture on boot {boot}: {len(cases)} cases; missing {incomplete}. Raw files are preserved; repeat this pass.')
        if sum(value==0 for value in samples.values())!=metadata[str(boot)]['failed_operations']:
            raise RuntimeError('Device/host failure counts disagree')
        (a.output/'device.json').write_text(json.dumps(metadata,indent=2)+'\n')
        if boot<a.boots:
            ser.write(b'R');ser.flush();time.sleep(.3)
        ser.close()
        if boot<a.boots:time.sleep(3)
