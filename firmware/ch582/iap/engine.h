#pragma once
#include "wire.h"
#include "optional/monocypher-ed25519.h"
#include "identity.h"

namespace update {
// Platform storage must verify every write. No command carries a physical address.
const uint8_t *readAt(uint32_t address);
bool erase(uint32_t address,unsigned n);
bool program(uint32_t address,const void *data,unsigned n);
struct Manifest {
    uint8_t tag[8],uid[8];
    uint32_t start,length,version,abi;
    uint8_t digest[64],signature[64];
};
struct Record { uint8_t tag[4];uint32_t slot,version;uint8_t digest[64];uint32_t crc; };
static_assert(sizeof(Manifest)==160 && sizeof(Record)==80);
inline bool trusted(const Manifest &h,unsigned slot,uint32_t floor){
    return slot<2 && h.start==base[slot] && h.length && !(h.length&3) && h.length<=cap &&
        h.version>floor && h.abi==1 && !memcmp(h.tag,"S582RX01",8) && !memcmp(h.uid,uid,8) &&
        !crypto_ed25519_check(h.signature,signer,reinterpret_cast<const uint8_t*>(&h),96);
}
inline bool matches(const Manifest &h){
    uint8_t hash[64];
    crypto_sha512(hash,readAt(h.start),h.length);
    return !memcmp(hash,h.digest,64);
}
inline Record seal(const Manifest &h,unsigned slot){
    Record r={{'O','K','0','1'},slot,h.version,{},0};
    memcpy(r.digest,h.digest,64);
    r.crc=crc(&r,76);
    return r;
}
inline uint32_t inspect(unsigned slot,bool confirming){
    Manifest h;
    memcpy(&h,readAt(base[slot]+cap),sizeof h);
    Record r=seal(h,slot);
    if(!confirming && memcmp(readAt(record[slot]),&r,sizeof r))return 0;
    if(!trusted(h,slot,0) || !matches(h))return 0;
    if(confirming && (!program(record[slot],&r,76) || !program(record[slot]+76,&r.crc,4)))return 0;
    return h.version;
}
enum Action { Stay, Jump, Restart };
struct Engine {
    Status s;
    Manifest image;
    alignas(4) uint8_t page[256];
    Packet last;
    void boot(int confirm=-1){
        memset(this,0,sizeof *this);
        s.tag[0]='S';s.tag[1]='R';s.protocol=1;s.abi=1;s.mode=Loader;s.active=255;
        memcpy(s.uid,uid,8);
        for(unsigned i=0;i<2;i++){
            uint32_t v=inspect(i,false);
            if(v>s.version){s.active=i;s.version=v;}
        }
        s.target=s.active==0?1:0;
        if(confirm==s.target){
            Manifest h;
            memcpy(&h,readAt(base[confirm]+cap),sizeof h);
            if(h.version>s.version && inspect(confirm,true)){
                s.active=confirm;s.target=1-confirm;s.version=h.version;
            }
        }
    }
    Action fail(uint32_t code){s.flags=8;s.error=code;return Stay;}
    Action process(const Packet &p){
        if(!valid(p))return fail(1);
        if(!memcmp(&p,&last,sizeof p))return Stay;
        if(s.session && p.session==s.session && p.op==Cancel && !p.index && zero(p.data,32))
            return Restart;
        if(s.error)return Stay;
        const unsigned slot=s.target;
        if(slot>1 || slot==s.active)return fail(2);
        if(p.op==Open){
            if(s.session || !addressed(p,s))return fail(3);
            s.session=p.session;
        }else if(p.session!=s.session)return fail(4);
        else if(p.op==Header && s.mode==Loader && p.index==s.next && p.index<5){
            memcpy(reinterpret_cast<uint8_t*>(&image)+32*p.index,p.data,32);
            if(++s.next==5){
                if(!trusted(image,slot,s.version))return fail(5);
                if(!erase(record[slot],4096) || !erase(base[slot],bank))return fail(6);
                s.next=0;s.mode=Receiving;
            }
        }else if(p.op==Data && s.mode==Receiving && p.index==s.next && p.index<(image.length+31)/32){
            const unsigned off=p.index*32;
            if(!(off%256))memset(page,0xff,sizeof page);
            for(unsigned i=0;i<32;i++)if(off+i>=image.length && p.data[i]!=0xff)return fail(7);
            memcpy(page+off%256,p.data,32);
            if(off%256==224 || off+32>=image.length){
                if(!program(base[slot]+(off&~255u),page,256))return fail(8);
            }
            ++s.next;
        }else if(p.op==Try && !p.index && zero(p.data,32) && s.mode==Receiving &&
                 s.next==(image.length+31)/32){
            if(!trusted(image,slot,s.version) || !matches(image))return fail(9);
            if(!program(base[slot]+cap,&image,sizeof image))return fail(10);
            s.mode=Trial;s.running=image.version;s.next=0;
            return Jump;
        }else return fail(11);
        last=p;
        return Stay;
    }
};
}
