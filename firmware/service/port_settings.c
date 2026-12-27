// The GUI publishes values, never callback targets or widget addresses.
// Each port's existing bus owner takes one request and publishes one result.
#include "port_settings.h"
#include "channel_limits.h"
#include "../src/bms_link.h"
#include "dc_ctrl.h"
#include "input_ctrl.h"
#include "sys_config.h"
#include <string.h>
#ifndef SOLIS_SIM
#include "settings_layout.h"
#include "at32f435_437_board.h"
#include "FreeRTOS.h"
#include "task.h"
#define LOCK() taskENTER_CRITICAL()
#define UNLOCK() taskEXIT_CRITICAL()
#else
#define LOCK() ((void)0)
#define UNLOCK() ((void)0)
#endif

typedef struct {
    port_policy delta, saved;
    protocol_view view;
    port_profiles profile;
    port_registers regs;
    volatile bool pending;
} mailbox;
static mailbox boxes[3];

#ifndef SOLIS_SIM
// Aligned and versioned. Preserve V7, limits and BT pairing offsets. Avoid
// implicit struct padding in the checksum or borrowing bytes from the SDK.
#define POLICY_TAG 0x31505253u
typedef struct { uint32_t tag, words[3][3], crc; } policy_image;
_Static_assert(sizeof(policy_image)==POLICY_RECORD && POLICY_RECORD==PHONE_RECORD,"policy storage size");
static uint32_t image_crc(const policy_image *image)
{
    const uint8_t *b=(const uint8_t *)image;
    uint32_t crc=~0u;
    for(unsigned i=0;i<sizeof(*image)-4;i++){
        crc^=b[i];
        for(unsigned j=0;j<8;j++)crc=(crc>>1)^((crc&1)?0xedb88320u:0);
    }
    return ~crc;
}

void protocols_load(void)
{
    policy_image image;
    memcpy(&image,(const void *)POLICY_ADDRESS,sizeof image);
    // The pre-Beta-8 feature preview used the later phone slot. Import
    // only into a blank destination. Persist on the next normal save.
    const uint8_t *raw=(const uint8_t *)&image;
    unsigned n=0;
    while(n<sizeof image && raw[n]==0xff)n++;
    if(n==sizeof image)memcpy(&image,(const void *)PHONE_ADDRESS,sizeof image);
    bool valid=image.tag==POLICY_TAG && image.crc==image_crc(&image);
    for(unsigned i=0;i<3;i++){
        uint32_t *w=image.words[i];
        port_policy p={w[0],w[1],(uint8_t)w[2]};
        if(!valid || w[2]>255 || !policy_valid(p))p=(port_policy){0};
        boxes[i].saved=p;
        boxes[i].view.status=PORT_UNREAD;
        power_policy(i,POLICY_STAGE,&p,NULL);
    }
}

void protocols_store(void)
{
    policy_image image={.tag=POLICY_TAG};
    bool any=false;
    LOCK();
    for(unsigned i=0;i<3;i++){
        port_policy p=boxes[i].saved;
        image.words[i][0]=p.mask;
        image.words[i][1]=p.enabled;
        image.words[i][2]=p.ceiling_v;
        any|=p.mask!=0;
    }
    UNLOCK();
    if(!any)return;
    image.crc=image_crc(&image);
    for(unsigned i=0;i<sizeof image;i+=4){
        uint32_t word;
        memcpy(&word,(uint8_t *)&image+i,4);
        flash_word_program(POLICY_ADDRESS+i,word);
    }
}
#else
static int sim_rc[3];
void protocols_sim_result(unsigned i,int rc){if(i<3)sim_rc[i]=rc;}
#endif

protocol_view protocols_view(unsigned i)
{
    if(i>=3)return (protocol_view){.status=POLICY_INVALID};
    LOCK();
    protocol_view v=boxes[i].view;
#ifndef SOLIS_SIM
    v.restore_error=power_policy(i,POLICY_BOOT_STATUS,NULL,NULL);
#endif
    UNLOCK();
    return v;
}

bool protocols_profiles(unsigned i,port_profiles *copy)
{
    if(i>=3 || !copy)return false;
    LOCK();
    bool valid=boxes[i].view.action==POLICY_PROFILES && boxes[i].view.status==POLICY_OK;
    if(valid)*copy=boxes[i].profile;
    UNLOCK();
    return valid;
}

bool protocols_group(unsigned i,unsigned group,port_registers *out){
    if(!out || i>=3 || group>=REGISTER_GROUPS)return false;
    LOCK();
    mailbox *m=&boxes[i];
    bool ok=!m->pending && m->view.action==POLICY_GROUP+group && m->view.status==POLICY_OK;
    if(ok)*out=m->regs;
    UNLOCK();
    return ok;
}

bool protocols_request(unsigned i,unsigned op,port_policy delta)
{
    if(i>=3 || (op>POLICY_UFCS_REPLAY && op!=POLICY_PROFILES && (op<POLICY_GROUP || op>=POLICY_GROUP+REGISTER_GROUPS)) ||
       (op==POLICY_APPLY && (!policy_valid(delta) || !delta.mask)))return false;
    mailbox *m=&boxes[i];
    LOCK();
    bool available=!m->pending;
    if(available){
        m->delta=delta;
        m->view.status=PORT_SAVING;
        m->view.action=op;
        m->pending=true;
    }
    UNLOCK();
#ifdef SOLIS_SIM
    if(available)protocols_poll(i);
#endif
    return available;
}

static port_policy merge(port_policy old,port_policy edit)
{
    old.mask|=edit.mask;
    old.enabled=(old.enabled&~edit.mask)|edit.enabled;
    if(edit.mask&RULE_BIT(RULE_CEILING))old.ceiling_v=edit.ceiling_v;
    return old;
}

#ifndef SOLIS_SIM
// The bus owner is the sole writer. The caller commits the legacy flags
// and this shadow together, after readback, under the same lock.
port_policy protocols_saved(unsigned i){return boxes[i].saved;}
void protocols_sync_saved(unsigned i,port_policy patch){
    mailbox *m=&boxes[i];
    patch.mask&=m->saved.mask;
    patch.enabled&=patch.mask;
    if(!patch.mask)return;
    m->saved=merge(m->saved,patch);
    power_policy(i,POLICY_STAGE,&m->saved,NULL);
}
#endif

void protocols_poll(unsigned i)
{
    if(i>=3 || !boxes[i].pending)return;
    mailbox *m=&boxes[i];
    LOCK();
    unsigned op=m->view.action;
    port_policy delta=m->delta,chip=m->view.chip;
    UNLOCK();
    int rc=POLICY_OK;
    if(i==USB_3 && (g_dc_output_on || g_dc_in_on || g_mppt_in_on || g_input_apply_req || g_dc_apply_req))
        rc=PORT_SHARED;
    else if(limits_state(i)==LIMIT_WAIT || limits_state(i)==LIMIT_UNKNOWN)
        rc=POLICY_BUSY;
    else{
#ifndef SOLIS_SIM
        rc=port_policy_transfer(i,op,&delta,&chip,&m->profile,&m->regs);
#else
        if(!chip.mask){
            chip.mask=RULE_ALL&~RULE_PPS;
            chip.enabled=chip.mask&~RULE_BIT(RULE_CEILING);
            chip.ceiling_v=20;
        }
        if(op==POLICY_PROFILES){
            m->profile=(port_profiles){.rules=chip,.manual=i?MANUAL_FIXED|MANUAL_PPS|MANUAL_UFCS:0,
                .fixed_ma={3000,3000,3000,3000,5000},.pps_ma={3000,3000,3000,5000},
                .ufcs_ma={3000,3000,3000},.series=6,.cell_mv=4200,.guards=255,
                .pps_min_dv=50,.pps_offset_da=1,.qc2_v=12,.qc3_v=20,.qc3plus_w=27,
                .afc_v=9,.fcp_v=12,.pe_v=9,.sfcp_v=12,.dpdm_w=18,.pd_flags=8};
            if(i){
                m->profile.rules.mask|=RULE_PPS;
                m->profile.rules.enabled|=RULE_PPS;
            }
        }
        if(op>=POLICY_GROUP){
            for(unsigned j=0;j<REGISTER_WIDTH;j++)
                m->regs.bytes[j]=(uint8_t)((op*29+j*151+i*11)&255);
        }
        rc=sim_rc[i];
        sim_rc[i]=0;
        if(!rc && op==POLICY_APPLY){
            if(delta.mask&~chip.mask)rc=POLICY_AUTOMATIC;
            else if((merge(chip,delta).enabled&RULE_BIT(RULE_UFCS)) &&
                !(merge(chip,delta).enabled&RULE_UFCS_LEVELS))rc=POLICY_NO_UFCS;
            else chip=merge(chip,delta);
        }
#endif
    }
    LOCK();
    if(!rc){
        m->view.chip=chip;
        if(op==POLICY_APPLY){
            m->saved=merge(m->saved,delta);
#ifndef SOLIS_SIM
            power_policy(i,POLICY_STAGE,&m->saved,NULL);
#endif
            sys_config_save();
        }
    }
    m->view.status=rc;
    m->view.revision++;
    m->pending=false;
    UNLOCK();
}
