"""The firmware's own BOT callbacks, staged NOR and Ed25519 parser on a Mac.
No USB backend and no device paths."""
from pathlib import Path
HERE=Path(__file__).resolve().parent
SRC=HERE.parent/'src'
FW=HERE.parents[1]/'firmware'
from volume import build_disk,put_fat,SIZE,ENTRY
import ctypes as ct
import struct,random,subprocess as sp
def check(work,arm,mono,a,b):
    version='U02'
    tests=work/'media-tests'
    tests.mkdir()
    for name in ('msc_class.h','msc_diskio.h'):(tests/name).touch()
    (tests/'spi_flash.h').write_text('''
#include <stdint.h>
#define SPI_FLASH_SECTOR_SIZE 4096u
#define SPI_FLASH_MSC_START_ADDR 0x400000u
extern uint32_t g_spi_flash_size; extern uint8_t g_spi_flash_ready;
uint32_t spi_flash_read_id(void);
uint8_t spi_flash_wait_busy(void);
void spi_flash_read(uint32_t,uint8_t *,uint32_t);
void spi_flash_sector_erase(uint32_t);
void spi_flash_write(uint32_t,uint8_t *,uint32_t);
''')
    so=tests/'media.so'
    sp.run(['clang','-O2','-std=c11','-Wall','-Wextra','-Werror','-DU_SIM','-fPIC','-shared',
        *['-I'+str(s) for s in (tests,arm,FW/'loader',SRC,mono,mono/'optional')],
        HERE/'sim.c',SRC/'volume.c',SRC/'package.c',SRC/'disk_source.c',
        mono/'monocypher.c',mono/'optional/monocypher-ed25519.c','-o',so],check=True)
    m=ct.CDLL(str(so))
    m.unit.restype=None
    m.unit()
    print('BOT packet order, stalls, sector bounds, two NOR sizes, short packets, eject ACK, disconnect and media failures passed')
    v=ct.create_string_buffer(SIZE)
    p=ct.create_string_buffer(0x19c000)
    m.start_drive()
    assert not m.blocks_io(0,0,v,8192)
    empty=v.raw
    assert not empty[8192:].strip(b'\0') and empty[43:54]==b'SOLIS '+version.encode()+b'  '
    def fsck(img):
        if not Path('/sbin/fsck_msdos').exists():return
        path=tests/'drive.img'
        path.write_bytes(img)
        proc=sp.run(['/sbin/fsck_msdos','-n',path],capture_output=True,text=True)
        assert proc.returncode==0,(proc.stdout,proc.stderr)
        path.unlink()
    fsck(empty)
    assert not m.inspect_file(p)
    def volume(data,fragmented=False):
        x=build_disk(data,fragmented)
        x[:1024]=empty[:1024]
        x[4096:4128]=empty[4096:4128]
        return x
    normal=volume(b)
    fsck(normal)
    blocks=(len(b)+511)//512
    def apply(img,ok=False,fast=True):
        m.start_drive()
        raw=(ct.c_ubyte*SIZE).from_buffer(img)
        if fast:m.blocks_io(1,0,raw,16+blocks)
        else:
            rng=random.Random(348)
            items=[]
            i=0
            while i<8192:
                n=min(rng.randrange(1,162),8192-i)
                items.append((i,n));i+=n
            rng.shuffle(items)
            for i,n in items:m.blocks_io(1,i,ct.byref(raw,i*512),n)
        m.blocks_io(0,0,v,8192)
        assert v.raw==img
        n=m.inspect_file(p)
        if ok:
            assert n==len(b) and p[:n]==b
            assert not p[n:(n+1023)//1024*1024].strip(b'\xff')
        else:assert n<1,n
    apply(normal,True)
    apply(volume(b,True),True,False)
    apply(volume(a),False,False)
    apply(volume(b[1024:]))
    print('Empty and populated media passed fsck. Same signed B and bytes, contiguous and fragmented, arbitrary USB command boundaries')
    for pos in [11,13,14,16,17,19,21,22,28,32,510,511,1024,2560,ENTRY+20,ENTRY+26,ENTRY+28,
                8192,8192+64,8192+72,8192+76,8192+1024,8192+1030,8192+len(b)-1]:
        x=normal.copy();x[pos]^=2
        apply(x)
    j=ENTRY+32
    x=normal.copy()
    x[j:j+12]=b'SPOTLI~1   '+bytes([0x12])
    struct.pack_into('<H',x,j+26,700)
    put_fat(x,700,0xfff)
    x[j+32:j+44]=b'DS_STO~1   '+bytes([32])
    struct.pack_into('<HI',x,j+32+26,701,119)
    put_fat(x,701,0xfff)
    apply(x,True)
    put_fat(x,701,2);apply(x)
    x=normal.copy()
    x[j:j+32]=x[ENTRY:ENTRY+32];apply(x)
    for idx,val in [(2,2),(2,0xfff),(3,0xff7),(4,0xff0),(700,3),(2,0)]:
        x=normal.copy();put_fat(x,idx,val);apply(x)
    for n in (0,1000,1547,len(b)-512,len(b)+4,0xffffffff):
        x=normal.copy();struct.pack_into('<I',x,ENTRY+28,n);apply(x)
    # Same package already physically in NOR. The bitmap must reject a missing
    # sector or even an entire missing cluster on a new session.
    raw=(ct.c_ubyte*SIZE).from_buffer(normal)
    for hole in (16,17,300,16+blocks-1):
        m.start_drive()
        m.blocks_io(1,0,raw,hole)
        n=16+blocks-hole-1
        if n:m.blocks_io(1,hole+1,ct.byref(raw,(hole+1)*512),n)
        assert m.inspect_file(p)<0
    m.start_drive();m.blocks_io(0,0,v,8192);assert v.raw==empty
    # Cross-sector RMW with overlapping blocks, rewriting zeroes back to ones.
    mirror=bytearray(empty);rng=random.Random(9070)
    for _ in range(130):
        index=rng.randrange(16,8192);n=min(rng.randrange(1,66),8192-index)
        data=rng.randbytes(n*512)
        mirror[index*512:(index+n)*512]=data
        m.blocks_io(1,index,data,n)
    m.blocks_io(0,0,v,8192)
    assert v.raw==mirror
    print('Corrupt signatures, wrong slots, damaged geometry, FAT loops, crosslinks, holes and stale NOR rejected. Metadata and 130 rewrites passed')
