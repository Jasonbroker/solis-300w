#include "receiver_scan.h"
#include "../sim/ant_frame.h"
#include <cassert>
#include <cstdio>

int main(){
    using namespace ant_rx;
    uint8_t addr[]={57,48,0,4,5,6},id[10]{};
    const uint8_t uart[]={3,3,0xe0,0xff};
    const uint8_t noise[]="\x08\x09" "PLANT01";
    const uint8_t name[]="\x02\x01\x06\x09\x09" "Ant-BMS1";
    const uint8_t bq[]={10,0x16,0xe0,0xff,'S','B',1,0x62,0xb9,0x3a,0x71};
    const uint8_t labms[]="\x12\x09" "LABMS-46343G38065";
    assert(!receiver::identify(uart,sizeof uart,addr,id));
    assert(!receiver::identify(noise,sizeof noise-1,addr,id));
    assert(!receiver::identify(name,sizeof name-2,addr,id));
    assert(receiver::identify(labms,sizeof labms-1,addr,id) && id[0]==BMS_LIAN);
    assert(receiver::identify(bq,sizeof bq,addr,id) && id[0]==BMS_BQ40Z80);
    assert(receiver::identify(name,sizeof name-1,addr,id) && !memcmp(id,ant_report+4,10));

    assert(sim::crc(query+1,5)==sim::u16(query+6));
    sim::VirtualPack pack;
    sim::Reply reply;
    pack.charge=false;
    auto *p=reply.data;
    unsigned len=pack.status(p+6,0);
    for(unsigned i=0;i<6;i++)sim::put16(p+34+2*i,sim::u16(p+34+2*i)-440);
    sim::put16(p+54,2016);sim::put16(p+56,uint16_t(-12));
    sim::put16(p+60,97);p[64]=4;
    reply.finish(0x11,0,len);
    Parser parser;
    uint8_t data[la::size],out[49];
    for(unsigned i=1;i<reply.size;i++){
        assert(!parser.append(p,i,data));
        assert(parser.append(p+i,reply.size-i,data));
        la::packet(out,id,3,7,data);
        assert(!memcmp(out,ant_report,sizeof out));
    }
    assert(!parser.append(p,30,data));
    parser.reset(); // no partial frame across a switch
    assert(!parser.append(p+30,reply.size-30,data));
    p[40]^=1;assert(!parser.append(p,reply.size,data));p[40]^=1;
    auto valid=[&](){reply.finish(0x11,0,len);return parser.append(p,reply.size,data);};
    sim::put16(p+54,1800);assert(!valid());
    sim::put16(p+54,1986);assert(valid());
    sim::put16(p+34,3357);assert(!valid());
    sim::put16(p+54,2016);sim::put16(p+58,101);assert(!valid());
    sim::put16(p+58,72);p[9]=7;assert(!valid());
    p[9]=6;p[8]=9;assert(!valid());
    p[8]=2;p[62]=0;p[63]=1;p[64]=0;
    sim::put16(p+50,uint16_t(-10));assert(valid());
    assert(data[39]==1 && data[40]==246);
    puts("PASS ANT mixed scan, fragmented 6S reply, CRC, switching, delta, MOS and CDG mapping");
}
