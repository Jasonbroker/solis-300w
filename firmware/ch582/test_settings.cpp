#include <initializer_list>
#include "lian_settings.h"
#include <cassert>
#include <cstdio>
using namespace la;
static uint8_t id[10]={3,1,2,3,4,5,6,7,8,9};
static unsigned serial;
static void start(Settings &s,uint8_t page,uint8_t word,uint32_t a,uint32_t b,unsigned age=50,unsigned cells=4){
    uint8_t p[LA_CMD]={};
    memcpy(p,id,10);
    put(p+12,++serial);p[14]=page;p[15]=word;
    put(p+16,a>>16);put(p+18,a);put(p+20,b>>16);put(p+22,b);
    const uint8_t pin[]={1,2,3,4};
    if(word!=LA_READ)la_verifier(p+24,p,pin);
    unsigned end=word==LA_READ?LA_SHORT-2:LA_CMD-2;
    put(p+end,crc(p,end));
    assert(s.begin(p,id,serial*20000,cells,age));
}
static void expect(Settings &s,unsigned reg,unsigned words,const uint8_t *data=nullptr,unsigned split=2){
    uint8_t req[20]={},r[40]={};
    s.request(req);unsigned n=s.length();
    assert(s.active && be(req+2)==reg && be(req+4)==words);
    assert(crc(req,n-2)==(req[n-2]|(req[n-1]<<8)));
    memcpy(r,req,4);
    unsigned len;
    if(req[1]==3){
        r[4]=2*words;
        if(data)memcpy(r+5,data,words*2);
        len=5+words*2;
    }else{
        assert(req[1]==16 && n==9+2*words && req[6]==2*words);
        assert(!memcmp(req+7,data,2*words));
        put(r+4,words);len=6;
    }
    uint16_t c=crc(r,len);r[len]=c;r[len+1]=c>>8;
    assert(s.append(r,split)&&s.active);
    assert(s.append(r+split,len+2-split));
}
static void result(const Settings &s,unsigned status){
    assert(!s.active && s.reply[15]==status && be(s.reply+48)==crc(s.reply,48));
    for(auto v:s.buf)assert(!v);
    for(auto v:s.cmd)assert(!v);
}
int main(){
    uint8_t system[32]={0,4,0,1};
    assert(la_allowed(LA_SYSTEM,1,system,0));
    assert(!la_allowed(LA_SYSTEM,1,system,2));
    assert(!la_allowed(LA_SYSTEM,0,system,7));
    uint8_t trim[]={0x3f,0x02,0x8f,0x5c};
    assert(la_allowed(LA_TRIM,0,trim,0x3f051eb8));
    assert(!la_allowed(LA_TRIM,0,trim,0x7fc00000));
    Settings s;
    uint8_t model[28]={},page[32]={},pin[]={1,2,3,4},wrong[]={4,3,2,1};
    memcpy(model+12,"LA-103",6);memcpy(model+20,"B103-30A",8);
    for(unsigned i=0;i<LA_PAGES;i++){
        auto b=la_blocks[i];
        for(unsigned j=1;j<7u+2u*b.words;j++){
            start(s,i,LA_READ,0,0);expect(s,b.start,b.words,page,j);result(s,LA_OK);
        }
    }
    start(s,LA_ID,4,0,1);result(s,LA_UNSUPPORTED);
    start(s,LA_SYSTEM,6,5,6,1201);result(s,LA_FAILED);
    start(s,LA_SYSTEM,0,4,5);result(s,LA_CHANGED);
    start(s,LA_SYSTEM,6,5,6);expect(s,560,14);result(s,LA_UNSUPPORTED);
    put(page,4250);put(page+2,4100);put(page+8,4100);
    for(unsigned v:{4251u,4099u,4240u}){
        start(s,LA_LIMIT,0,4250,v);expect(s,560,14,model);expect(s,528,16,page);
        if(v!=4240){result(s,LA_CHANGED);continue;}
        expect(s,0x603,2,wrong);result(s,LA_BAD_PIN);
    }
    uint8_t proposed[]={0x10,0x90};
    start(s,LA_LIMIT,0,4250,4240);expect(s,560,14,model);expect(s,528,16,page);
    expect(s,0x603,2,pin);expect(s,528,1,proposed);expect(s,528,16,page);
    assert(s.active && s.stage==Settings::Verify && s.delay()==150);
    expect(s,528,16,page);result(s,LA_UNCERTAIN);
    // Only the final, fully sent write can be followed by a read on silence.
    for(int delayed=0;delayed<2;delayed++){
        start(s,LA_LIMIT,0,4250,4240);
        assert(!s.readAfterSilence());
        expect(s,560,14,model);expect(s,528,16,page);expect(s,0x603,2,pin);
        uint8_t request[16];s.request(request);assert(request[1]==16);
        if(delayed){expect(s,528,1,proposed);expect(s,528,16,page);}
        else assert(s.readAfterSilence() && !s.readAfterSilence());
        s.request(request);assert(request[1]==3);
        put(page,4240);expect(s,528,16,page);result(s,LA_OK);put(page,4250);
    }
    uint8_t job[LA_CMD]={};job[15]=LA_READ;
    assert(Settings::refreshFirst(job,651) && !Settings::refreshFirst(job,650));
    job[15]=6;assert(Settings::refreshFirst(job,301) && !Settings::refreshFirst(job,300));
    memset(page,0,sizeof page);put(page+10,10000);
    uint8_t cap[]={0,0,42,248};
    start(s,LA_PACK,4,10000,11000);expect(s,560,14,model);expect(s,1024,8,page);
    expect(s,0x603,2,pin);expect(s,1026,2,cap);
    memcpy(page+4,cap,4);expect(s,1024,8,page);expect(s,1028,2,cap);
    memcpy(page+8,cap,4);expect(s,1024,8,page);result(s,LA_OK);
    // Actual split state: 8 Ah full, 10 Ah design. Never rewrite 1026.
    put(cap+2,8000);
    for(unsigned mode=0;mode<5;mode++){
        put(page+6,mode==0?8000:10000);put(page+10,10000);
        start(s,LA_PACK,4,10000,8000);expect(s,560,14,model);expect(s,1024,8,page);
        expect(s,0x603,2,pin);
        if(mode){
            assert(s.stage==Settings::SetFull);
            if(mode==4){uint8_t unexpected[9]={};assert(s.append(unexpected,9));}
            else assert(s.readAfterSilence());
            assert(s.stage==Settings::CheckFull);
            if(mode!=2)put(page+6,8000);
            if(mode==3)put(page+10,9000);
            expect(s,1024,8,page);
            if(mode==2){result(s,LA_UNCERTAIN);continue;}
            if(mode==3){result(s,LA_CHANGED);continue;}
        }
        expect(s,1028,2,cap);put(page+10,8000);expect(s,1024,8,page);result(s,LA_OK);
    }
    start(s,LA_TEMP,LA_READ,0,0);
    assert(!s.append(page,31));result(s,LA_FAILED);
    puts("PASS LiAn split frames, model, freshness, PIN, thresholds, readback and capacity");
}
