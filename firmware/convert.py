import zlib,struct
from pathlib import Path

def chunk(k,b):
 return struct.pack('>I',len(b))+k+b+struct.pack('>I',zlib.crc32(k+b))

def encode(pixels,stride):
 return zlib.compress(b''.join(b'\0'+pixels[i:i+stride] for i in range(0,len(pixels),stride)))

def animation(screen,raw):
 # The first APNG frame fills the screen. Later frames replace only moving rows.
 header,raw=raw.split(b'\n',1)
 left,top,width,height=map(int,header.split())
 assert 0<=left<left+width<=480 and 0<=top<top+height<=320
 stride=width*3
 size=stride*height
 assert len(raw)==60*size
 frames=[raw[i:i+size] for i in range(0,len(raw),size)]
 assert len(set(frames))>30, 'water timer stopped'
 changed=[y for y in range(height) if any(
     f[y*stride:(y+1)*stride]!=frames[0][y*stride:(y+1)*stride] for f in frames[1:])]
 start,end=min(changed),max(changed)+1
 assert end-start<=10, 'unexpected redraw outside wave band'
 def control(seq,w,h,x,y):
  return chunk(b'fcTL',struct.pack('>IIIIIHHBB',seq,w,h,x,y,60,1000,0,0))
 base=bytearray(screen)
 for y in range(height):
  offset=((top+y)*480+left)*3
  base[offset:offset+stride]=frames[0][y*stride:(y+1)*stride]
 yield chunk(b'acTL',struct.pack('>II',60,0))
 yield control(0,480,320,0,0)
 yield chunk(b'IDAT',encode(base,1440))
 for i,frame in enumerate(frames[1:],1):
  yield control(2*i-1,width,end-start,left,top+start)
  yield chunk(b'fdAT',struct.pack('>I',2*i)+encode(frame[start*stride:end*stride],stride))

for f in (Path(__file__).parent/'preview').glob('*.ppm'):
 pixels=f.read_bytes().split(b'\n',3)[3]
 assert len(pixels)==480*320*3
 raw=f.with_suffix('.rgb')
 data=b''.join(animation(pixels,raw.read_bytes())) if raw.exists() else chunk(b'IDAT',encode(pixels,1440))
 header=chunk(b'IHDR',struct.pack('>IIBBBBB',480,320,8,2,0,0,0))
 f.with_suffix('.png').write_bytes(b'\x89PNG\r\n\x1a\n'+header+data+chunk(b'IEND',b''))
 f.unlink()
 raw.unlink(missing_ok=True)
