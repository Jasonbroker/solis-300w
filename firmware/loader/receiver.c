#include "loader.h"
#include <string.h>
#include "monocypher-ed25519.h"
#include "signer.h"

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
    if(r->state.phase!=TRANSFER || r->state.slot>1 || r->offset>=SLOT_LEN ||
       index!=r->offset/FRAME || !frame)return false;
    unsigned target=r->state.slot^1;
    if(!r->offset)r->length=image_length(target,frame);
    if(r->length<=r->offset || r->length>SLOT_LEN){r->error=RX_HEADER;return false;}
    if(!slot_write(target,r->offset,frame)){r->error=RX_STORAGE;return false;}
    r->offset+=FRAME;
    if(r->offset<r->length){r->status=RECEIVING;return true;}
    if(r->before_verify)r->before_verify(r->length);
    if(!image_valid(target)){r->error=RX_VERIFY;return false;}
    if(!state_save(&r->state,PENDING,r->state.slot)){r->error=RX_JOURNAL;return false;}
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
