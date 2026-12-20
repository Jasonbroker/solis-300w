from pathlib import Path
import struct,hashlib
from elftools.elf.elffile import ELFFile
import sys
if not __debug__: raise RuntimeError("Verification requires assertions")
out=Path(sys.argv[1])
data=(out/'app.bin').read_bytes()
elf=ELFFile(open(out/'app.elf','rb'))
slot=sys.argv[2] if len(sys.argv)>2 else None
base={None:0x08020000, 'A':0x08040400, 'B':0x08200400}[slot]
limit=base+0x19bc00 if slot else 0x0839c000
assert elf.get_section_by_name('.isr_vector')['sh_addr']==base
assert len(data)<limit-base
def table(b):
 v=struct.unpack_from('<131I',b)
 assert 0x20000000<v[0]<=0x20060000 and v[0]%8==0
 assert all(x==0 or (x&1 and base<=x<base+len(b)) for x in v[1:])
 default=max(set(v),key=v.count)
 return v,{i for i,x in enumerate(v) if x and x!=default}
v,active=table(data)
# V7 application vector layout; no original binary required.
needed=set([0, 1, 2, 3, 4, 5, 6, 11, 12, 14, 15, 19, 25, 44, 47, 48, 49, 50, 57, 58, 72, 74, 75, 76, 83, 84, 85, 88, 89, 124, 125])
print(len(data),hex(v[0]),hex(v[1]),'missing interrupts',needed-active,'extra',active-needed)
assert v[1]==elf.header.e_entry and not needed-active
assert [i for i,x in enumerate(v) if not x]==[7, 8, 9, 10, 13, 86, 90, 91, 95, 96, 101, 102, 103, 104, 105, 106, 109, 111, 112, 113, 114, 115, 116, 117]
for s in elf.iter_segments():
 if s['p_type']!='PT_LOAD':continue
 assert s['p_flags'] & 3 != 3, 'Writable executable segment'
 if s['p_vaddr'] < 0x20000000:
  assert not s['p_flags'] & 2, 'Writable flash segment'
 print(hex(s['p_paddr']),hex(s['p_vaddr']),s['p_filesz'],s['p_memsz'])
 if s['p_filesz']:
  k=s['p_paddr']-base
  assert k>=0 and data[k:k+s['p_filesz']]==s.data()
 if s['p_vaddr']>=0x20000000:assert s['p_vaddr']+s['p_memsz']<=0x20060000
print(hashlib.sha256(data).hexdigest())
