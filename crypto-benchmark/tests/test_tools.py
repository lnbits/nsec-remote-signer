import csv
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib

ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'scripts'))
from verify import selftest, verify

class VerificationTests(unittest.TestCase):
    def test_signature_vectors(self):
        selftest()
        self.assertFalse(verify('','',''))

    def test_summary_rejects_failed_warmup_and_missing_samples(self):
        with tempfile.TemporaryDirectory() as temp:
            root=Path(temp)
            with (root/'samples.csv').open('w',newline='') as f:
                w=csv.writer(f);w.writerow(['boot','case','bytes','iteration','us','heap_before','heap_after','valid'])
                for name in ['good','bad_first','bad_warmup','bad_sample','incomplete']:
                    for i in range(-6,100 if name!='incomplete' else 99):
                        valid=not ((name=='bad_first' and i==-6) or (name=='bad_warmup' and i==-1) or (name=='bad_sample' and i==23))
                        w.writerow([1,name,256,i,100+i,400000,399000,int(valid)])
            subprocess.run([sys.executable,str(ROOT/'scripts/summarize.py'),temp],check=True,capture_output=True)
            with (root/'summary.csv').open() as summaries:
                rows={r['case']:r for r in csv.DictReader(summaries)}
            self.assertEqual(rows['good']['median_us'],'149.5')
            self.assertEqual(rows['good']['p95_us'],'194')
            for name in ['bad_first','bad_warmup','bad_sample','incomplete']:
                self.assertEqual(rows[name]['status'],'INVALID')
                self.assertEqual(rows[name]['median_us'],'')

class FlashSafetyTests(unittest.TestCase):
    def simulate(self,invalid_crc=False,oversize=False,invalid_table=False,baud=921600):
        with tempfile.TemporaryDirectory() as temp:
            root=Path(temp)
            # Real board partition table, which contains no key/settings contents.
            (root/'partitions.bin').write_bytes((ROOT/'results/device-partitions.bin').read_bytes())
            if invalid_table:
                b=bytearray((root/'partitions.bin').read_bytes());b[16]^=1
                (root/'partitions.bin').write_bytes(b)
            ota=bytearray(b'\xff'*8192)
            struct.pack_into('<I',ota,0,1)
            struct.pack_into('<II',ota,24,2,0 if invalid_crc else zlib.crc32(ota[:4],0xffffffff))
            (root/'ota.bin').write_bytes(ota)
            image=root/'image.bin';image.write_bytes(b'\xe9'+b'\x00'*(0x200001 if oversize else 4095))
            (root/'baud.txt').write_text(str(baud))
            fake=root/'fake_esptool.py'
            fake.write_text('''import pathlib,sys,json
r=pathlib.Path(__file__).parent
a=sys.argv[1:]
assert a[a.index("--baud")+1] == (r/"baud.txt").read_text(), "wrong upload speed"
if "read_flash" in a:
 i=a.index("read_flash");address=int(a[i+1],0)
 assert address in (0x8000,0xe000), "must never read NVS"
 pathlib.Path(a[i+3]).write_bytes((r/("partitions.bin" if address==0x8000 else "ota.bin")).read_bytes())
elif "write_flash" in a:
 i=a.index("write_flash")
 (r/"write.json").write_text(json.dumps(a[i+1:]))
else:raise RuntimeError("Unexpected operation")
''')
            result=subprocess.run([sys.executable,str(ROOT/'scripts/flash_app.py'),str(image),'--esptool',str(fake)]+(['--baud',str(baud)] if baud!=921600 else []),capture_output=True,text=True)
            wrote=(root/'write.json').exists()
            if invalid_crc or oversize or invalid_table:
                self.assertNotEqual(result.returncode,0)
                self.assertFalse(wrote)
            else:
                self.assertEqual(result.returncode,0,result.stderr)
                self.assertEqual(json.loads((root/'write.json').read_text()),['0x10000',str(image)])

    def test_only_selected_app_is_written(self):self.simulate()
    def test_configured_baud_is_used_for_all_flash_operations(self):self.simulate(baud=115200)
    def test_invalid_partition_checksum_refuses_write(self):self.simulate(invalid_table=True)
    def test_invalid_ota_crc_refuses_write(self):self.simulate(invalid_crc=True)
    def test_oversized_image_refuses_write(self):self.simulate(oversize=True)

if __name__=='__main__':unittest.main()
