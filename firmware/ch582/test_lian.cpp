#include "lian.h"
#include <cassert>
#include <cstdio>
static unsigned unpack(const char *s,uint8_t *p) {
    unsigned n=0;
    while(*s) { unsigned v;assert(sscanf(s,"%2x",&v)==1);p[n++]=v;s+=2; }
    return n;
}
int main(){
    uint8_t addr[6]={1,2,3,4,5,6},id[10],b[69],v[15],q[8];
    const uint8_t ad[]="\x12\x09" "LABMS-46343G38065";
    assert(la::identify(ad,sizeof ad-1,addr,id) && id[0]==3 && la::be(id+8)==38065);
    assert(!la::identify(ad,sizeof ad-2,addr,id));
    const uint8_t padded[]="\x02\x01\x06\x13\x09" "LABMS-46343G38065";
    assert(la::identify(padded,sizeof padded,addr,id) && la::be(id+8)==38065);
    const uint8_t shortened[]="\x12\x08" "LABMS-46343G38110";
    assert(la::identify(shortened,sizeof shortened-1,addr,id) && la::be(id+8)==38110);
    const uint8_t incomplete[]="\x07\x08" "LABMS-";
    assert(!la::identify(incomplete,sizeof incomplete-1,addr,id));
    const uint8_t vendor[]="\x0a\xff\xff\xff" "Nations";
    assert(!la::identify(vendor,sizeof vendor-1,addr,id));
    const uint8_t extra[]="\x13\x09" "LABMS-46343G38065X";
    assert(!la::identify(extra,sizeof extra-1,addr,id));
    assert(la::identify(ad,sizeof ad-1,addr,id));
    la::query(q,0);assert(la::be(q+6)==0x699a);
    la::query(q,4);assert(la::be(q+6)==0xf5bf);
    assert(unpack("160300003e0be00be10bdd0ba500003dc600000000000025950000000000030000000000031ee800000bb904046461040c1517293b04010300000103e803e800480000d070",b)==69);
    assert(unpack("16030020080f6e0f6d0f7e0f6d9593",v)==15);
    uint8_t state[32];
    memcpy(state,b+25,sizeof state);
    la::put(state+10,0x1103);
    for(unsigned sw=0;sw<4;sw++){
        la::put(state+4,sw|0x80);
        assert(la_status(state,4)==(0xac|sw));
        la::put(state+4,sw);
        assert(la_status(state,4)==(0xbc|sw));
    }
    la::put(state+4,0xffff);
    assert(!la_status(state,4));
    la::put(state+4,0x83);
    la::put(state+10,0xffff);
    assert(!la_status(state,4));
    for(int split=1;split<69;split++) {
        la::Pair r;
        assert(r.append(b,split)==la::Pair::More);
        assert(r.append(b+split,69-split)==la::Pair::Summary);
        assert(r.cells==4 && r.data[0]==0xbf);
        assert(!la_status(b+25,6));
        assert(r.append(v,15)==la::Pair::Complete);
        uint8_t p[la::report];
        la::packet(p,id,3,5,r.data);
        assert(la::be(p+47)==la::crc(p,47) && p[15]==4 && p[16]==97);
        assert(la::be(p+17)==15814 && la::wide(p+23)==9621 && la::be(p+27)==1000);
        assert(la::be(p+31)==3950 && la::be(p+35)==3966 && la::be(p+43)==3040 && la::be(p+45)==3037);
        if(split==1){FILE *f=fopen("build/lian-frame.bin","wb");assert(f);fwrite(p,1,sizeof p,f);fclose(f);}
    }
    la::Pair bad;
    assert(bad.append(b,69)==la::Pair::Summary);
    v[8]^=1;assert(bad.append(v,15)==la::Pair::Error);
    puts("PASS LABMS telemetry, every split, query CRC, corrupt cells, host report");
}
