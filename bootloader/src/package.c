/* Scan only after an explicit eject and a successful flush. No host name,
 * file extension, volume label or timestamp serves as proof of authenticity. */
#include "unified.h"
#include "signer.h"
#include "monocypher.h"
#include "monocypher-ed25519.h"
#include <string.h>
#ifndef U_SIM
#include "at32f435_437_board.h"
#else
extern void wdt_counter_reload(void);
#endif

static unsigned get16(const uint8_t *p){return p[0]+((unsigned)p[1]<<8);}
static uint32_t get32(const uint8_t *p){return get16(p)|((uint32_t)get16(p+2)<<16);}
static unsigned successor(const uint8_t *fat,unsigned c){
    return (get16(fat+c*3/2)>>(4*(c&1)))&0xfff;
}
static bool claim(uint8_t *used,unsigned c){
    if(c<2 || c>=1024 || (used[c/8]&(1u<<(c&7))))return false;
    used[c/8]|=1u<<(c&7);
    return true;
}
static bool seen(const uint8_t *used,unsigned c){
    return c>=2 && c<1024 && (used[c/8]&(1u<<(c&7)));
}
static bool vectors(const uint8_t *v,unsigned n){
    uint32_t sp=get32(v);
    if((sp&7) || sp<=0x20000000 || sp>0x20060000)return false;
    for(unsigned i=1;i<131;++i){
        uint32_t a=get32(v+4*i);
        if(i>1 && a==0)continue;
        if(!(a&1) || a<SLOT_B+HEADER+524 || a>=SLOT_B+n)return false;
    }
    return true;
}
static bool authenticate(const disk_source *f){
    /* Monocypher 4.0.3 crypto_ed25519_check, streamed over the original
     * signature domain R || A || M. No alternate hash or Ed25519ph format. */
    crypto_sha512_ctx ctx;
    uint8_t buf[FRAME],sig[64],hash[64],reduced[32];
    if(!disk_frame(f,0,buf) || memcmp(buf+64,"SLV7BL2\1",8) ||
       get32(buf+72)!=SLOT_B || get32(buf+76)!=f->length)return false;
    memcpy(sig,buf,64);
    crypto_sha512_init(&ctx);
    crypto_sha512_update(&ctx,sig,32);
    crypto_sha512_update(&ctx,signer,32);
    crypto_sha512_update(&ctx,buf+64,FRAME-64);
    for(unsigned off=FRAME;off<f->length;off+=FRAME){
        wdt_counter_reload();
        if(!disk_frame(f,off/FRAME,buf) || (off==HEADER && !vectors(buf,f->length)))return false;
        unsigned n=f->length-off;
        crypto_sha512_update(&ctx,buf,n<FRAME?n:FRAME);
    }
    crypto_sha512_final(&ctx,hash);
    crypto_eddsa_reduce(reduced,hash);
    return crypto_eddsa_check_equation(sig,signer,reduced)==0;
}

static enum pack_state directory(disk_source *f){
    uint8_t fat[1536],tmp[1536],used[128]={0},payload[128]={0};
    if(!u_read(NULL,0,tmp,512) || get16(tmp+510)!=0xaa55 || get16(tmp+11)!=512 ||
       tmp[13]!=8 || get16(tmp+14)!=2 || tmp[16]!=2 || get16(tmp+17)!=128 ||
       get16(tmp+19)!=8192 || tmp[21]!=0xf8 || get16(tmp+22)!=3 ||
       get32(tmp+28) || get32(tmp+32))return U_INVALID;
    if(!u_read(NULL,1024,fat,sizeof fat) || !u_read(NULL,2560,tmp,sizeof fat) ||
       memcmp(tmp,fat,sizeof fat) || memcmp(fat,"\xf8\xff\xff",3))return U_INVALID;
    for(unsigned pos=4096;pos<DATA_START;pos+=32){
        if(!u_read(NULL,pos,tmp,32))return U_INVALID;
        if(!tmp[0])break;
        unsigned attr=tmp[11];
        if(tmp[0]==0xe5 || attr==0x0f || attr==8)continue;
        if((attr&0xc8) || get16(tmp+20))return U_INVALID;
        unsigned c=get16(tmp+26),n=get32(tmp+28);
        bool dir=attr&16;
        /* macOS/Windows may add hidden files and index directories. Never
         * recurse, follow a directory as firmware, or allow a second payload.
         * A hidden .sdev is an error, as is any other visible root file. */
        bool aux=dir || (attr&6) || tmp[0]=='.' || !memcmp(tmp,"DS_STO",6) ||
                 !memcmp(tmp,"_DS_ST",6) || !memcmp(tmp,"__MACOS",7);
        if(dir && n)return U_INVALID;
        if(aux && !dir && (!memcmp(tmp+8,"SDE",3) || n>=HEADER+524)){
            if(c<2 || c>=1024 || !u_read(NULL,DATA_START+(c-2)*CLUSTER,tmp+64,80) ||
               !memcmp(tmp+128,"SLV7BL2\1",8))return U_INVALID;
        }
        if(!aux){
            if(f->length || n<HEADER+524 || n>SLOT_LEN || (n&3))return U_INVALID;
            f->length=n;
        }
        if(!dir && !n && !c)continue;
        if(n>DISK_BYTES-DATA_START)return U_INVALID;
        unsigned need=(n+CLUSTER-1)/CLUSTER, count=0;
        do{
            if(!claim(used,c))return U_INVALID;
            if(!aux){
                if(count>=MAX_CHAIN || !claim(payload,c))return U_INVALID;
                f->chain[count]=c;
            }
            ++count;
            c=successor(fat,c);
        }while(c<0xff8);
        if(!dir && count!=need)return U_INVALID;
    }
    if(!f->length)return U_EMPTY;
    /* Also reject links into the payload from orphan/subdirectory chains. */
    for(unsigned c=2;c<1024;c++)
        if(!seen(payload,c) && seen(payload,successor(fat,c)))return U_INVALID;
    return authenticate(f)?U_SIGNED:U_INVALID;
}
enum pack_state u_check(disk_source *f){
    if(!f)return U_INVALID;
    *f=(disk_source){.read=u_read,.ctx=f};
    enum pack_state result=u_flush()?directory(f):U_INVALID;
    if(result!=U_SIGNED)*f=(disk_source){0};
    return result;
}
