#pragma once
#include "app.h"
#include "ble_boot.h"
#include "monocypher.h"

// Only linked into opt-in A/B applications. No BLE packet carries a write
// address. The existing bootloader remains the sole writer of OK01 records.
namespace update::air {
enum State:uint8_t { Idle, Input, Reboot, Failed, Testing, Working };
enum Error:uint8_t { BadImage=1, Erase, Write, Digest, Window, Timeout, LoaderMismatch, Layout };
constexpr unsigned header=160, pageSize=128;
constexpr uint32_t ticket=0x31544253; // SBT1
struct Request { uint32_t tag,version,blank; };
struct Report {
    uint8_t tag[3],state,error,armed,active,reserved;
    uint32_t version,offset,profile;
};
static_assert(sizeof(Report)==20);
static State state;
static uint8_t error;
static bool online,verified,usedWindow,rolledBack;
static uint32_t opened,activity,offset,committed;
static uint32_t manifest[header/4],page[pageSize/4];
static_assert(header+sizeof(Request)+4<=256 && 4096%pageSize==0);
static uint32_t start(){return base[app.target];}
static uint32_t meta(){return start()+cap;}
static bool busy(){return state==Input || state==Working || state==Reboot;}
static bool armed(uint32_t now){return verified && online && !usedWindow && app.mode==App && app.flags==1 && now-opened<180000;}
static void fail(uint8_t e){state=Failed;error=e;}
static void stop(){
    if(verified && (state==Input || state==Working || state==Failed)){
        offset=error=0;state=Idle;
    }
}
static bool checkBoot(){
    // The fixed loader already contains the Ed25519 and SHA-512 verification
    // routines. Call only the exact immutable binary used to link this APP.
    uintptr_t addr=0;
    asm volatile("" : "+r"(addr));
    uint8_t digest[32];
    crypto_blake2b(digest,sizeof digest,reinterpret_cast<const uint8_t*>(addr),bootLength);
    return !memcmp(digest,bootHash,sizeof digest);
}
static bool trusted(){
    using Check=bool (*)(const void*,unsigned,uint32_t);
    return verified && reinterpret_cast<Check>(bootTrusted)(manifest,app.target,app.version);
}
static bool matches(){
    using Check=bool (*)(const void*);
    return verified && reinterpret_cast<Check>(bootMatches)(manifest);
}
static bool flash(unsigned cmd,uint32_t addr,void *src,unsigned size){
    if(!verified || app.mode!=App || app.active>1 || app.target!=1-app.active ||
       !size || ((addr|size)&3) || !((addr>=start() && addr<start()+bank && size<=start()+bank-addr) ||
       (cmd==CMD_FLASH_ROM_ERASE && addr==record[app.target] && size==4096)))return false;
    if(cmd==CMD_FLASH_ROM_ERASE && (size!=4096 || (addr&4095)))return false;
    // The WCH ROM driver runs from RAM. Keep callbacks out of flash while busy.
    uint32_t irq;
    SYS_DisableAllIrq(&irq);
    bool listening=R16_I2C_CTRL1&RB_I2C_PE;
    if(listening)R16_I2C_CTRL1&=~RB_I2C_PE;
    auto rc=FLASH_EEPROM_CMD(cmd,addr,src,size);
    if(listening){
        R16_I2C_CTRL1|=RB_I2C_PE;
        R16_I2C_CTRL1|=RB_I2C_ACK;
    }
    SYS_RecoverIrq(irq);
    if(rc)return false;
    if(cmd==CMD_FLASH_ROM_WRITE)return !memcmp(reinterpret_cast<const void*>(addr),src,size);
    auto p=reinterpret_cast<const volatile uint32_t*>(addr);
    uint32_t blank=*reinterpret_cast<const volatile uint32_t*>(record[app.target]);
    for(unsigned i=0;i<size/4;++i)if(p[i]!=blank)return false;
    return true;
}
static bool eraseBlock(uint32_t addr){return flash(CMD_FLASH_ROM_ERASE,addr,nullptr,4096);}
static bool program(uint32_t addr,void *src,unsigned size){return flash(CMD_FLASH_ROM_WRITE,addr,src,size);}

// Run after a clean reset, before BLE or USB is initialized. Consume a
// one-shot ticket in the spare manifest page BEFORE attempting a trial.
// Scrambled blank flash is not necessarily FF. An interrupted trial cannot
// loop, and a normal USB/I2C trial never carries this handoff marker.
static __attribute__((noinline)) bool prepareTrial(){
    if(!verified || app.mode!=App)return false;
    auto r=reinterpret_cast<const volatile Request*>(meta()+header);
    if(r->tag!=ticket || r->version<=app.version)return false;
    auto used=reinterpret_cast<const volatile uint32_t*>(meta()+header+sizeof(Request));
    if(*used!=r->blank){rolledBack=true;return false;}
    uint32_t consume=~r->blank;
    if(!program(meta()+header+sizeof(Request),&consume,4))return false;
    memcpy(manifest,reinterpret_cast<const void*>(meta()),header);
    if(manifest[6]!=r->version || !trusted() || !matches())return false;
    Status next=app;
    next.mode=Trial;next.running=manifest[6];next.flags=0;
    next.reserved=ticket;next.session=ticket;next.crc=crc(&next,44);
    *handoff()=next;
    return true;
}
static void init(){
    if(app.mode==Trial){
        if(app.target>1 || !checkBoot())reset(0);
        state=Testing;return;
    }
    if(app.active>1 || app.target!=1-app.active || app.running!=app.version ||
       app.abi!=1 || app.session || reinterpret_cast<uintptr_t>(&init)<base[app.active] ||
       reinterpret_cast<uintptr_t>(&init)>=base[app.active]+cap){fail(Layout);return;}
    if(!checkBoot()){fail(LoaderMismatch);return;}
    verified=true;
    if(prepareTrial()){
        WWDG_SetCounter(0);WWDG_ResetCfg(ENABLE);
        asm volatile("jr %0"::"r"(start()):"memory");
        __builtin_unreachable();
    }
}
static Report status(uint32_t now){
    return {{'S','R',1},state,error,uint8_t(armed(now)),app.active,uint8_t(rolledBack),app.running,offset,bootProfile};
}
static __attribute__((noinline)) void packet(const uint8_t *v,unsigned n,uint32_t now){
    if(n<4 || n>68 || !verified || (state!=Idle && state!=Input))return;
    uint32_t pos;
    memcpy(&pos,v,4);v+=4;n-=4;
    if(pos==0xfffffffe && !n && state==Input && offset==header+manifest[5]){
        state=Working;activity=now;return;
    }
    if(pos!=offset || !n)return;
    if(state==Idle){
        if(!armed(now)){fail(Window);return;}
        state=Input;
    }
    const bool first=offset<header;
    const unsigned index=first?offset:(offset-header)%pageSize;
    const unsigned room=first?header-index:pageSize-index;
    if(n>room || (!first && n>header+manifest[5]-offset))return;
    if(!first && !index)memset(page,0xff,sizeof page);
    memcpy(reinterpret_cast<uint8_t*>(first?manifest:page)+index,v,n);
    offset+=n;activity=now;
    if(n==room || (!first && offset==header+manifest[5]))state=Working;
}
static void work(){
    if(offset==header){
        // The distribution file omits the device UID. Restore it locally
        // before checking the original unmodified S582RX01 signature.
        if(manifest[2] || manifest[3]){fail(BadImage);return;}
        memcpy(manifest+2,app.uid,8);
        if(!trusted()){fail(BadImage);return;}
        // One authenticated erase attempt per physical sharing window.
        usedWindow=true;
        if(!eraseBlock(record[app.target]) || !eraseBlock(meta()&~4095u)){fail(Erase);return;}
    }else if(offset==header+manifest[5] && committed==offset){
        if(!trusted() || !matches()){fail(Digest);return;}
        if(!program(meta(),manifest,header)){fail(Write);return;}
        Request r={ticket,manifest[6],*reinterpret_cast<const volatile uint32_t*>(meta()+header+sizeof(Request))};
        if(!program(meta()+header,&r,sizeof r)){fail(Write);return;}
        state=Reboot;
        return;
    }else{
        uint32_t addr=start()+((offset-header-1)&~(pageSize-1));
        if(!(addr&4095) && addr!=(meta()&~4095u) && !eraseBlock(addr)){fail(Erase);return;}
        if(!program(addr,page,pageSize)){fail(Write);return;}
    }
    committed=offset;
    state=Input;
}
static __attribute__((noinline)) void tick(uint32_t now,bool sharing,bool subscribed){
    if(sharing && !online){opened=now;usedWindow=false;}
    online=sharing;
    if(state==Reboot){if(now-activity>2000)reset(0);return;}
    if(!sharing || !subscribed){stop();return;}
    if(state==Working)work();
    if(state==Input && now-activity>20000)fail(Timeout);
}
}
