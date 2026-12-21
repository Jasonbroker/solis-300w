#define BQ_LIVE 1
#include "ant/AntProtocol.h"
#include <cassert>
#include <cstdio>
using namespace sim;
int main() {
    Protocol b;
    Reply r;
    auto issue=[&](uint8_t cmd,uint16_t a,uint8_t n,uint32_t t=123) {
        Reply q; q.finish(cmd,a,n);
        if(cmd<16) {
            q.size=10;
            put16(q.data+6,crc(q.data+1,5)); q.data[8]=170; q.data[9]=85;
        }
        unsigned count=0;
        for(size_t i=0;i<q.size;i++) count+=b.push(q.data[i],t,r);
        assert(count==1);
        return r.size;
    };
    assert(!issue(1,0,245));
    auto &s=b.pack.sample;
    s.mv=11320; s.cell[0]=3787; s.cell[1]=3777; s.cell[2]=3756;
    s.temp=3039; s.soc=53; s.op=0x307; s.design=1333; s.full=3080; s.left=1629;
    assert(!s.validate());
    s.scale=3; assert(s.validate());
    b.pack.valid=true; b.pack.captured=100;
    assert(issue(1,0,245)==124);
    assert(r.data[6]==1 && r.data[9]==3 && u16(r.data+46)==1132 && u16(r.data+50)==53);
    assert(r.data[54]==1 && r.data[55]==1 && u32(r.data+58)==9240000 && u32(r.data+62)==4887000);
    assert(issue(2,152,146)==156 && u16(r.data+8)==3 && u32(r.data+16)==3999000);
    assert(issue(2,0,56)==66 && u16(r.data+6)==65535);
    assert(!issue(0x22,162,4) && !issue(0x22,0,2));
    for(int i=0;i<20;i++) assert(!issue(0x51,i,0));
    assert(issue(0x23,330,8)==12 && u16(r.data+6)==1);
    assert(!issue(1,0,245,1600));
    s.cell[1]=0; assert(!s.validate());
    s.cell[0]=3908; s.cell[1]=3908; s.cell[2]=3897; s.mv=11712;
    s.soc=85; s.soh=80; s.scale=3; s.design=4000; s.full=3119; s.left=2662; s.df=true;
    assert(s.validate());
    for(int i=0;i<5;i++) put16(s.voltage+10+2*i,4250);
    put16(s.voltage,2700); put16(s.current,3333); put16(s.current+9,-26666);
    assert(issue(2,0,56)==66 && u16(r.data+6)==4250 && u16(r.data+18)==2700);
    put16(s.voltage+10,4200);
    assert(issue(2,0,56)==66 && u16(r.data+6)==65535);
    assert(issue(2,104,32)==42 && u16(r.data+6)==100 && u16(r.data+10)==800);
    assert(issue(2,152,146)==156 && u32(r.data+16)==12000000);
    assert(issue(1,0,245)==124 && u32(r.data+58)==9357000 && u32(r.data+62)==7986000);
    puts("PASS live: profile, units, pack sum, read-only, stale/offline");
}
