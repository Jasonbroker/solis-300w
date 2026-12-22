#pragma once
#include "lian.h"
#include "lian_pages.h"
namespace la {
// One local transaction between telemetry pairs. No arbitrary register access.
// Authentication data never appears in a reply, log, or phone notification.
struct Settings {
    enum Stage { Read, Model, Before, Authorize, SetFull, Set, Verify };
    Stage stage=Read;
    uint8_t cmd[LA_CMD]{},reply[LA_REPLY]{},buf[40]{};
    unsigned used=0;
    uint32_t lastWrite=0,blockedAt=0;
    bool active=false,limited=false;
    unsigned page() const{return cmd[14];}
    unsigned word() const{return cmd[15];}
    bool writing() const{return stage==SetFull || stage==Set;}
    unsigned width() const{return la_width(page(),word());}
    unsigned length() const{return writing()?9+2*width():8;}
    void finish(uint8_t result){
        active=false;used=0;
        memset(reply,0,sizeof reply);
        memcpy(reply,cmd,15);reply[15]=result;
        if(result==LA_OK)memcpy(reply+16,buf+5,2*la_blocks[page()].words);
        put(reply+48,crc(reply,48));
        memset(buf,0,sizeof buf);memset(cmd,0,sizeof cmd);
    }
    bool begin(const uint8_t *input,const uint8_t *id,uint32_t now,bool idle){
        if(active || id[0]!=3 || memcmp(input,id,10) || input[14]>=LA_PAGES ||
           be(input+28)!=crc(input,28))return false;
        memcpy(cmd,input,LA_CMD);
        used=0;active=true;stage=Read;
        if(word()==LA_READ)return true;
        const uint32_t serial=wide(cmd+10);
        if(!idle || !width() || !serial || serial==lastWrite ||
           (limited && now-blockedAt<10000)){finish(LA_LOCKED);return true;}
        for(int i=24;i<28;i++)if(cmd[i]>9){finish(LA_LOCKED);return true;}
        lastWrite=serial;blockedAt=now;limited=true;stage=Model;
        return true;
    }
    la_block range() const{
        if(stage==Model)return la_blocks[LA_ID];
        if(stage==Authorize)return {0x603,2};
        if(stage==SetFull)return {1026,2};
        if(stage==Set)return {uint16_t(la_blocks[page()].start+word()),uint8_t(width())};
        return la_blocks[page()];
    }
    void request(uint8_t *p) const{
        auto b=range();
        p[0]=22;p[1]=writing()?16:3;put(p+2,b.start);put(p+4,b.words);
        if(writing()){p[6]=2*b.words;memcpy(p+7,cmd+24-p[6],p[6]);}
        unsigned n=length()-2;
        uint16_t c=crc(p,n);p[n]=c;p[n+1]=c>>8;
    }
    bool append(const uint8_t *p,unsigned n){
        const auto b=range();
        const unsigned len=writing()?8:7+2*b.words;
        if(!n || n>len-used){finish(LA_FAILED);return false;}
        memcpy(buf+used,p,n);used+=n;
        if(used<len)return true;
        used=0;
        if(buf[0]!=22 || buf[1]!=(writing()?16:3) || be(buf+2)!=b.start ||
           (writing()?be(buf+4)!=b.words:buf[4]!=len-7) ||
           crc(buf,len-2)!=(buf[len-2]|(buf[len-1]<<8))){finish(LA_FAILED);return false;}
        const uint8_t *v=buf+5;
        switch(stage){
        case Read: finish(LA_OK);break;
        case Model:
            if(memcmp(v+12,"LA-103",6) || memcmp(v+20,"B103-30A",8))finish(LA_UNSUPPORTED);
            else stage=Before;
            break;
        case Before:{
            const uint8_t *old=v+2*word();
            uint32_t prev=width()==2?wide(old):be(old);
            if(prev!=wide(cmd+16) || prev==wide(cmd+20) ||
               !la_allowed(page(),word(),v,wide(cmd+20)))finish(LA_CHANGED);
            else stage=Authorize;
            break;
        }
        case Authorize:{
            unsigned different=0;
            for(int i=0;i<4;i++)different|=v[i]^cmd[24+i];
            memset(buf,0,sizeof buf);memset(cmd+24,0,4);
            if(different)finish(LA_LOCKED);
            else {limited=false;stage=page()==LA_PACK?SetFull:Set;}
            break;
        }
        case SetFull:stage=Set;break;
        case Set:stage=Verify;break;
        case Verify:
            finish(!memcmp(v+2*word(),cmd+24-2*width(),2*width()) &&
                   (page()!=LA_PACK || wide(v+4)==wide(cmd+20))?LA_OK:LA_UNCERTAIN);
            break;
        }
        return true;
    }
};
}
