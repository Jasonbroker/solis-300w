#pragma once
#include "lian.h"
#include "lian_auth.h"
namespace la {
// One local transaction between telemetry pairs. No arbitrary register access.
// Authentication data never appears in a reply, log, or phone notification.
struct Settings {
    enum Stage { Read, Model, Before, Authorize, SetFull, CheckFull, Set, Verify };
    Stage stage=Read;
    uint8_t cmd[LA_CMD]{},reply[LA_REPLY]{},buf[40]{};
    unsigned used=0;
    uint32_t lastWrite=0,blockedAt=0;
    bool active=false,limited=false,checkedAgain=false,fullMatches=false;
    // A long sequence of reads must leave time for a complete telemetry pair.
    // Defer before begin(), while no BLE command has been sent.
    static bool refreshFirst(const uint8_t *input,uint32_t age){
        return age>(input[15]==LA_READ?650u:300u);
    }
    unsigned delay() const{return (stage==Verify || stage==CheckFull)?(checkedAgain?150:90):60;}
    unsigned timeout() const{return active && writing()?400:1200;}
    // A silent or non-standard write reply never authorizes another write.
    // Only a fresh, CRC-checked read of the expected block can do so.
    bool readAfterSilence(){
        if(!active || !writing())return false;
        stage=stage==SetFull?CheckFull:Verify;
        used=0;
        return true;
    }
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
    bool begin(const uint8_t *input,const uint8_t *id,uint32_t now,unsigned liveCells,unsigned age){
        const unsigned end=input[15]==LA_READ?LA_SHORT-2:LA_CMD-2;
        if(active || id[0]!=3 || memcmp(input,id,10) || input[14]>=LA_PAGES ||
           be(input+end)!=crc(input,end))return false;
        memcpy(cmd,input,end+2);
        used=0;active=true;checkedAgain=false;stage=Read;
        if(word()==LA_READ)return true;
        const uint32_t serial=wide(cmd+10);
        if(!width()){finish(LA_UNSUPPORTED);return true;}
        if(!serial || serial==lastWrite || (limited && now-blockedAt<10000)){
            finish(LA_WAIT);return true;
        }
        if(age>1200){finish(LA_FAILED);return true;}
        if(page()==LA_SYSTEM && word()==0 && wide(cmd+20)!=liveCells){
            finish(LA_CHANGED);return true;
        }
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
        if(!n || n>len-used){
            if(readAfterSilence())return true;
            finish(LA_FAILED);return false;
        }
        memcpy(buf+used,p,n);used+=n;
        if(used<len)return true;
        used=0;
        if(buf[0]!=22 || buf[1]!=(writing()?16:3) || be(buf+2)!=b.start ||
           (writing()?be(buf+4)!=b.words:buf[4]!=len-7) ||
           crc(buf,len-2)!=(buf[len-2]|(buf[len-1]<<8))){
            if(readAfterSilence())return true;
            finish(LA_FAILED);return false;
        }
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
            fullMatches=page()==LA_PACK && wide(v+4)==wide(cmd+20);
            if(prev!=wide(cmd+16) || prev==wide(cmd+20) ||
               !la_allowed(page(),word(),v,wide(cmd+20)))finish(LA_CHANGED);
            else stage=Authorize;
            break;
        }
        case Authorize:{
            uint8_t actual[LA_TOKEN];
            la_verifier(actual,cmd,v);
            int different=crypto_verify16(actual,cmd+24);
            crypto_wipe(actual,sizeof actual);
            crypto_wipe(buf,sizeof buf);crypto_wipe(cmd+24,LA_TOKEN);
            if(different)finish(LA_BAD_PIN);
            else {limited=false;stage=page()==LA_PACK && !fullMatches?SetFull:Set;}
            break;
        }
        case SetFull:stage=CheckFull;break;
        case CheckFull:
            // Recheck both values after updating full capacity. Some boards
            // mirror both. A partial operation can resume on a new confirmation.
            if(wide(v+4)!=wide(cmd+20))finish(LA_UNCERTAIN);
            else if(wide(v+8)==wide(cmd+20))finish(LA_OK);
            else if(wide(v+8)!=wide(cmd+16))finish(LA_CHANGED);
            else stage=Set;
            break;
        case Set:stage=Verify;break;
        case Verify:
            if(!memcmp(v+2*word(),cmd+24-2*width(),2*width()) &&
               (page()!=LA_PACK || wide(v+4)==wide(cmd+20)))finish(LA_OK);
            else if(!checkedAgain)checkedAgain=true;
            else finish(LA_UNCERTAIN);
            break;
        }
        return true;
    }
};
}
