#include <cassert>
#include <cstdio>
#include "gauge.h"
using namespace bridge;

static uint8_t referencePec(uint8_t reg,const uint8_t *p,int n) {
    uint8_t bytes[40]={0x16,reg,0x17};
    memcpy(bytes+3,p,n);
    unsigned c=0;
    for(int i=0;i<n+3;i++) {
        c^=bytes[i];
        for(int j=0;j<8;j++) c=(c&128)?(c<<1)^0x107:c<<1;
    }
    return c;
}
// Reconstruct raw frames from the 3S BQ bench sample, then vary cell count and current.
Data sample(int cells,int rawMa=0,int sec=2) {
    gauge::Reader r;
    const uint16_t mv[]={3913,3913,3902,3907,3911,3903};
    unsigned sum=0;
    for(int i=0;i<cells;i++) sum+=mv[i];
    while(!r.done()) {
        auto q=gauge::plan[r.index];
        uint8_t buf[36]={},*p=buf;
        unsigned n=q.bytes?q.bytes+4:3;
        if(q.bytes) {
            buf[0]=q.bytes+2; put16(buf+1,q.reg); p+=3;
        }
        switch(q.reg) {
        case 1:put16(p,0x4800);break;
        case 3:put16(p,0x6001);break;
        case 8:put16(p,3020);break;
        case 9:put16(p,sum-1);break;
        case 10:put16(p,rawMa);break;
        case 13:put16(p,85);break;
        case 15:put16(p,2662);break;
        case 16:put16(p,3119);break;
        case 18:case 19:put16(p,65535);break;
        case 24:put16(p,4000);break;
        case 25:put16(p,10800);break;
        case 0x4f:put16(p,80);break;
        case 0x54:put32(p,0x87|(sec<<8));break;
        case 0x71:for(int i=0;i<4&&i<cells;i++) put16(p+2*i,mv[i]);break;
        case 0x7b:for(int i=4;i<cells;i++) put16(p+6*(i-4),mv[i]);break;
        case 0x72:put16(p+12,3031);break;
        case 0x4ae8:p[0]=3;break;
        case 0x4d05:p[0]=cells;break;
        }
        assert(!r.consume(buf,n-1));
        buf[n-1]=referencePec(q.bytes?0x44:q.reg,buf,n-1);
        buf[n-1]^=1; assert(!r.consume(buf,n)); buf[n-1]^=1;
        if(q.reg==0x72 && sec==3 && !SEALED_SCALE) {
            assert(!r.consume(buf,n)); return {};
        }
        assert(r.consume(buf,n));
    }
    return r.next;
}
static void profiles() {
    Proxy proxy;
    uint8_t pkt[size],p[36];
    auto d=sample(3);
    encode(d,pkt);
    assert(!proxy.reply(BMS_PROFILE_CMD,p,0));
    assert(proxy.accept(pkt,size,10));
    assert(proxy.reply(BMS_PROFILE_CMD,p,10)==BMS_PROFILE_SIZE);
    assert(p[12]==referencePec(BMS_PROFILE_CMD,p,12));
    bms_profile v{};
    assert(bms_profile_decode(&v,p,13));
    assert(v.board==BMS_BQ40Z80 && v.cells==3 && v.scale==3 && v.session==1);
    assert(bms_details_page(v)==BMS_BQ_DETAILS && !bms_settings_available(v));
    assert(!(v.capabilities&(BMS_SETTINGS_READ|BMS_SETTINGS_WRITE)));
    const unsigned ids[]={BMS_ANT,BMS_LIAN,99};
    for(unsigned id:ids) {
        auto other=v;
        other.board=id;
        other.capabilities|=BMS_SETTINGS_READ|BMS_SETTINGS_WRITE;
        bms_profile_encode(p,other);
        bms_profile parsed{};
        assert(bms_profile_decode(&parsed,p,13));
        assert(bms_details_page(parsed)==BMS_OVERVIEW_ONLY && !bms_settings_available(parsed));
    }
    p[12]^=1;
    assert(!bms_profile_decode(&v,p,13) && v.board==BMS_UNKNOWN);
    assert(bms_details_page(v)==BMS_OVERVIEW_ONLY);
    assert(!proxy.reply(BMS_PROFILE_CMD,p,1810));
    proxy.clear();
    assert(proxy.accept(pkt,size,2000) && proxy.session==2);
    d.seq++; encode(d,pkt);
    assert(proxy.accept(pkt,size,2100) && proxy.session==2);
    d.s.scale=2; d.seq++; encode(d,pkt);
    assert(proxy.accept(pkt,size,2200) && proxy.session==3);
    puts("PASS identity, profile isolation, read-only fallback, session changes");
}
static void replay(int cells,int ma) {
    Data d=sample(cells,ma);
    assert(d.s.cells==cells && d.s.scale==3);
    d.seq=65535;
    uint8_t pkt[size],p[36]={};
    encode(d,pkt);
    Proxy b;
    uint32_t t=UINT32_MAX-500;
    assert(!b.reply(9,p,t));
    for(unsigned i=0;i<size;i++) {
        assert(!b.accept(pkt,i,t));
        pkt[i]^=1; assert(!b.accept(pkt,size,t)); pkt[i]^=1;
    }
    assert(b.accept(pkt,size,t));
    auto word=[&](int reg) {
        assert(b.reply(reg,p,t)==3 && p[2]==referencePec(reg,p,2));
        return u16(p);
    };
    assert(word(9)==d.s.mv && int16_t(word(10))==ma*3 && word(13)==85);
    assert(word(15)*3==7986 && word(16)*3==9357 && word(24)*3==12000);
    auto block=[&](uint8_t cmd) {
        uint8_t w[]={0,cmd,0},reg=0x44;
        b.select(w,3); b.select(&reg,1);
        unsigned n=b.reply(reg,p,t);
        if(n) assert(n==p[0]+2u && u16(p+1)==cmd && p[n-1]==referencePec(reg,p,n-1));
        return n;
    };
    assert(block(0x71)==12);
    for(int i=0;i<4;i++) assert(u16(p+3+i*2)==d.s.cell[i]);
    assert(block(0x7b)==12 && u16(p+3)==d.s.cell[4] && u16(p+9)==d.s.cell[5]);
    assert(block(0x54)==8 && (u32(p+3)&0x300)==0x300);
    assert(block(0x72)==20 && u16(p+15)==3031);
    assert(!block(0x22) && !b.reply(0,p,t));
    assert(!b.accept(pkt,size,t+1400) && !b.reply(9,p,t+1800));
    d.seq=0; encode(d,pkt); assert(b.accept(pkt,size,t+1900));
    b.clear(); assert(!b.reply(9,p,t+1901));
    put16(pkt+30,0); put16(pkt+74,sim::crc(pkt,74)); assert(!b.accept(pkt,size,t));
    sim::Protocol phone;
    phone.pack.sample=d.s; phone.pack.valid=true; phone.pack.captured=t;
    uint8_t q[]={0x7e,0xa1,1,0,0,245,0,0,0xaa,0x55};
    put16(q+6,sim::crc(q+1,5));
    sim::Reply reply;
    for(auto c:q) phone.push(c,t+50,reply);
    assert(reply.size==118u+2*cells && reply.data[9]==cells);
    for(int i=0;i<cells;i++) assert(u16(reply.data+34+2*i)==d.s.cell[i]);
    printf("PASS %dS %u mV %+d mA, ANT + BLE + PD SBS/PEC\n",cells,d.s.mv,ma*3);
}
int main() {
    profiles();
    uint8_t adv[sizeof(tag)+2]={sizeof(tag)+1,0x16};
    memcpy(adv+2,tag,sizeof tag);
    assert(matches(adv,sizeof adv));
    for(unsigned n=0;n<sizeof adv;n++) assert(!matches(adv,n));
    adv[5]^=1; assert(!matches(adv,sizeof adv));
    replay(3,0); replay(6,-970); replay(4,760); replay(2,10); replay(5,-10);
    Data d=sample(3,11000);
    uint8_t pkt[size];
    encode(d,pkt);
    Proxy b;
    assert(!b.accept(pkt,sizeof pkt,0));
    auto sealed=sample(3,0,3);
    assert(sealed.s.scale==SEALED_SCALE && !sealed.s.df);
    puts("PASS scan, CRC, stale, rollover, disconnect, overflow, sealed policy");
}
