"""FAT12 fixtures for the independent BL. No mounting, physical media or USB."""
import struct

SIZE=4<<20
ROOT=4096
ENTRY=ROOT+64


def put_fat(v,cluster,value):
    for offset in (1024,2560):
        index,shift=offset+cluster*3//2,4*(cluster%2)
        pair=struct.unpack_from('<H',v,index)[0]
        struct.pack_into('<H',v,index,(pair&~(4095<<shift))|(value<<shift))


def build_disk(package,fragmented=False):
    v=bytearray(SIZE)
    v[:11]=b'\xeb\x3c\x90SOLISBL '
    struct.pack_into('<HBHBHHBHHHII',v,11,512,8,2,2,128,8192,248,3,32,4,0,0)
    label=b'SOLIS MSC  '
    v[38]=0x29
    struct.pack_into('<I',v,39,0x314c4253)
    v[43:54]=label
    v[54:62]=b'FAT12   '
    v[510:512]=b'\x55\xaa'
    v[1024:1027]=v[2560:2563]=b'\xf8\xff\xff'
    v[ROOT:ROOT+12]=label+bytes([8])
    alias=b'SOLIS-~1SDE'
    name='SOLIS-B.sdev\0'.encode('utf-16le')
    checksum=0
    for char in alias:
        checksum=(((checksum>>1)|(checksum<<7))+char)&255
    struct.pack_into('<B10sBBB12sH4s',v,ROOT+32,0x41,name[:10],0x0f,0,checksum,name[10:22],0,name[22:])
    v[ENTRY:ENTRY+12]=alias+bytes([32])
    n=(len(package)+4095)//4096
    assert 0<n<=1022 and len(v)==SIZE
    chain=[2+((1021+37*i)%1022 if fragmented else i) for i in range(n)]
    assert len(set(chain))==n
    struct.pack_into('<HI',v,ENTRY+26,chain[0],len(package))
    for i,c in enumerate(chain):
        put_fat(v,c,chain[i+1] if i+1<n else 0xfff)
        start=8192+(c-2)*4096
        v[start:start+4096]=package[i*4096:i*4096+4096].ljust(4096,b'\x00')
    assert len(v)==SIZE
    return v
