#include "loader.h"
#include <string.h>
#include "monocypher-ed25519.h"
#include "signer.h"
#ifdef BL2_FIRST_A
#include "first_a.h"
// Reuse Ed25519's SHA-512. Only this pre-journal path stages grouped frames.
static uint8_t staging[FIRST_BLOCK] __attribute__((aligned(4)));
_Static_assert(FIRST_BLOCK%PAGE==0 && FIRST_BLOCK%FRAME==0,"erase boundaries");
_Static_assert(sizeof first_hashes==64*((FIRST_A_LENGTH+FIRST_BLOCK-1)/FIRST_BLOCK),"manifest");
const uint8_t *first_image_id(void){return first_prefix;}
bool first_available(const boot_state *s){
    if(s->sequence || s->slot || s->phase!=STABLE)return false;
    const uint8_t *a=slot_data(0);
    if(memcmp(a,first_prefix,sizeof first_prefix)){
        for(unsigned i=0;i<HEADER;i++)if(a[i]!=255)return false;
    }
    return first_storage_empty();
}
#endif

static uint32_t le32(const uint8_t *p){
    return p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);
}
// 64-byte signature covers all remaining bytes including the slot, length,
// format and MCU family. Slot images cannot be interchanged or relocated.
static uint32_t image_length(unsigned slot,const uint8_t *data){
    uint32_t len=le32(data+76);
    if(slot>1 || memcmp(data+64,"SLV7BL2\1",8) ||
       le32(data+72)!=slot_base(slot) || len<HEADER+524 || len>SLOT_LEN || len%4)
        return 0;
    return len;
}
bool image_valid(unsigned slot){
    if(slot>1)return false;
    const uint8_t *d=slot_data(slot);
    unsigned n=image_length(slot,d);
    if(!n)return false;
    uint32_t sp=le32(d+HEADER),base=slot_base(slot);
    if((sp&7) || sp<=0x20000000 || sp>0x20060000)return false;
    for(unsigned i=1;i<131;i++){
        uint32_t v=le32(d+HEADER+4*i);
        if(!v && i>1)continue;
        if(!(v&1) || v<base+HEADER+524 || v>=base+n)return false;
    }
    return crypto_ed25519_check(d,signer,d+64,n-64)==0;
}
bool receive_frame(receiver *r,uint32_t index,const uint8_t *frame){
    if(r->status>=COMMITTED)return false;
    r->status=REJECTED;
    r->error=RX_PACKET;
    if(r->state.slot>1 || r->offset>=SLOT_LEN || index!=r->offset/FRAME || !frame)return false;
    if(r->rewrite && r->first)return false;
    unsigned target=r->state.slot^1;
    if(r->rewrite && !r->offset)target=r->state.slot;
    if(r->first){
#ifdef BL2_FIRST_A
        if(r->state.sequence || r->state.slot || r->state.phase!=STABLE ||
           r->offset>=FIRST_A_LENGTH)return false;
        target=0;
#else
        return false;
#endif
    }else if(r->state.phase!=TRANSFER)return false;
    if(!r->offset){
        r->length=image_length(target,frame);
        // A selection alone (or a package for another slot) never mutates flash.
        if(r->length && r->rewrite){
            if(!image_valid(target^1)){r->error=RX_VERIFY;return false;}
            // Persist a signed fallback before unlocking the previous slot.
            if(!state_save(&r->state,TRANSFER,target^1)){r->error=RX_JOURNAL;return false;}
            slot_guard(target);
        }
    }
    if(r->length<=r->offset || r->length>SLOT_LEN){r->error=RX_HEADER;return false;}
#ifdef BL2_FIRST_A
    if(r->first){
        if(r->length!=FIRST_A_LENGTH){r->error=RX_HEADER;return false;}
        uint32_t pos=r->offset%FIRST_BLOCK, start=r->offset-pos;
        memcpy(staging+pos,frame,FRAME);
        r->offset+=FRAME;
        r->buffered=pos+FRAME;
        if(r->buffered==FIRST_BLOCK || r->offset>=r->length){
            uint8_t hash[64];
            crypto_sha512(hash,staging,r->buffered);
            if(memcmp(hash,first_hashes+64*(start/FIRST_BLOCK),64)){
                r->error=RX_VERIFY;return false;
            }
            for(unsigned i=0;i<r->buffered;i+=FRAME){
                if(!slot_write(target,start+i,staging+i)){r->error=RX_STORAGE;return false;}
            }
            r->buffered=0;
        }
    }else
#endif
    {
        if(!slot_write(target,r->offset,frame)){r->error=RX_STORAGE;return false;}
        r->offset+=FRAME;
    }
    if(r->offset<r->length){r->status=RECEIVING;return true;}
    if(r->before_verify)r->before_verify(r->length);
    if(!image_valid(target)){r->error=RX_VERIFY;return false;}
    if(!state_save(&r->state,r->first?STABLE:PENDING,r->state.slot)){r->error=RX_JOURNAL;return false;}
    r->status=COMMITTED;
    return true;
}
// A pending image gets one trial only. Persist the rollback choice BEFORE
// jumping to the new vector table. The app promotes itself after a healthy boot.
int choose_image(boot_state *s){
    if(s->slot>1)return -1;
    unsigned previous=s->slot;
    if(s->phase==PENDING && image_valid(previous^1) && state_save(s,TRIAL,previous))
        return (int)(previous^1);
    if(s->phase!=STABLE)state_save(s,STABLE,previous);
    return image_valid(previous)?(int)previous:-1;
}
