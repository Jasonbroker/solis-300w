// The only stored authorization belongs to the remembered BLE identity.
// Never export the verifier, even to the developer read-only USB interface.
#define LA_TAG 0x31414c53u
static bool la_matches(const bms_id *id){
    bms_id saved=bt_saved();
    return id->brand==3 && !memcmp(id,&saved,sizeof saved);
}
bool bt_la_saved(const bms_id *id){
    taskENTER_CRITICAL();
    bool ok=binding.tag==LA_TAG && la_matches(id) && !memcmp(id,&binding.id,sizeof *id);
    taskEXIT_CRITICAL();
    return ok;
}
void bt_la_clear(void){
    taskENTER_CRITICAL();
    bool dirty=binding.tag!=0;
    crypto_wipe(&binding,sizeof binding);
    taskEXIT_CRITICAL();
    if(dirty)sys_config_save();
}
void bt_la_load(const void *record){
    la_binding r;
    memcpy(&r,record,sizeof r);
    crypto_wipe(&binding,sizeof binding);
    if(r.tag==LA_TAG && r.crc==crc(record,LA_RECORD-2) && la_matches(&r.id))
        binding=r;
#if defined(LA_LOCAL_BINDING) && defined(SOLIS_DEV_SLOT) && SOLIS_DEV_SLOT==1
    // Apply once to an existing pairing, never while selecting another pack.
    static const uint8_t seed[]=LA_LOCAL_BINDING;
    bms_id saved=bt_saved();
    uint8_t erased[LA_RECORD];memset(erased,0xff,sizeof erased);
    if(saved.brand==3 && !memcmp(saved.number,seed,3) && !memcmp(record,erased,sizeof erased)){
        binding.tag=LA_TAG;binding.id=saved;
        memcpy(binding.token,seed+3,LA_TOKEN);
        sys_config_save();
    }
#endif
    crypto_wipe(&r,sizeof r);
}
void bt_la_store(void *record){
    la_binding r=binding;
    if(!la_matches(&r.id))memset(&r,0,sizeof r);
    r.crc=crc((const uint8_t *)&r,LA_RECORD-2);
    memcpy(record,&r,sizeof r);
    crypto_wipe(&r,sizeof r);
}

// The GUI submits a single job. Only bt_poll may touch I2C2. No write
// retries, including after a partial transfer, page change or reconnect.
static struct {
    uint8_t command[LA_CMD],data[32],state;
    uint32_t started,serial,generation;
    bool sent,debug;
} job;
static void la_put(uint8_t *p,uint32_t x){
    p[0]=x>>24;p[1]=x>>16;p[2]=x>>8;p[3]=x;
}
static bool la_live(uint32_t now){
    bms_id saved=bt_saved();
    return bt_mode() && !choosing && !browsing && saved.brand==3 &&
        latest.state==BMS_LIVE && !memcmp(&latest.id,&saved,10) &&
        now-received<=1600 && now-changed<=2200;
}
static void la_start(uint8_t page,uint8_t word,uint32_t before,uint32_t after,const uint8_t *token,uint32_t now){
    uint8_t *c=job.command;
    memcpy(c,&latest.id,10);
    if(!job.serial)job.serial=now;
    la_put(c+10,++job.serial);c[14]=page;c[15]=word;
    la_put(c+16,before);la_put(c+20,after);
    unsigned end=word==LA_READ?LA_SHORT-2:LA_CMD-2;
    if(word==LA_READ)memset(c+24,0xff,4);
    else memcpy(c+24,token,LA_TOKEN);
    uint16_t check=crc(c,end);c[end]=check>>8;c[end+1]=check;
    job.sent=false;job.started=now;job.state=LA_PENDING;job.generation=epoch;
}
static bool la_profile(unsigned page,unsigned word,uint32_t after){
    if(page!=LA_SYSTEM || word>1)return true;
    if(g_sys_config.cell_count!=latest.cells)return false;
    if(word==0)return after==latest.cells;
    unsigned profile=g_sys_config.batt_type_idx;
    if(after==1)return profile==0;
    return after==0 && (profile==5 || profile==6);
}
void bt_la_cancel(void){
    taskENTER_CRITICAL();
    if(!job.debug && (job.command[15]==LA_READ || !job.sent || job.state!=LA_PENDING)){
        memset(job.command,0,sizeof job.command);job.state=0;
    }
    taskEXIT_CRITICAL();
}
uint8_t bt_la_submit(const bms_id *id,uint8_t page,uint8_t word,uint32_t before,uint32_t after,const uint8_t *pin){
    uint8_t verifier[LA_TOKEN];
    if(word!=LA_READ && pin){
        for(int i=0;i<4;i++)if(pin[i]>9)return LA_BAD_PIN;
        la_verifier(verifier,(const uint8_t *)id,pin);
    }
    taskENTER_CRITICAL();
    uint32_t now=xTaskGetTickCount();
    unsigned reason=LA_PENDING;
    if(page>=LA_PAGES)reason=LA_UNSUPPORTED;
    else if(!la_live(now) || memcmp(&latest.id,id,10))reason=LA_LINK_LOST;
    else if(!la_profile(page,word,after))reason=LA_PROFILE;
    else if(job.state==LA_PENDING && now-job.started<=4000)reason=LA_BUSY;
    else if(word!=LA_READ && !pin && (binding.tag!=LA_TAG || memcmp(&binding.id,id,sizeof *id)))reason=LA_BAD_PIN;
    else {la_start(page,word,before,after,pin?verifier:binding.token,now);job.debug=false;}
    taskEXIT_CRITICAL();
    crypto_wipe(verifier,sizeof verifier);
    return reason;
}
bool bt_la_start(const bms_id *id,uint8_t page,uint8_t word,uint32_t before,uint32_t after,const uint8_t *pin){
    return bt_la_submit(id,page,word,before,after,pin)==LA_PENDING;
}
uint8_t bt_la_result(uint8_t *out){
    taskENTER_CRITICAL();
    uint32_t now=xTaskGetTickCount();
    if(job.generation!=epoch || !la_live(now))job.state=LA_LINK_LOST;
    else if(job.state==LA_PENDING && now-job.started>4000)job.state=job.sent?LA_NO_REPLY:LA_BUS;
    uint8_t state=job.debug?LA_FAILED:job.state;
    bool dirty=false;
    uint8_t *c=job.command;
    if(state==LA_OK && c[15]!=LA_READ){
        unsigned n=la_width(c[14],c[15]);
        if(!n || memcmp(job.data+2*c[15],c+24-2*n,2*n) ||
           (c[14]==LA_PACK && memcmp(job.data+4,c+20,4)))state=LA_UNCERTAIN;
        else if(binding.tag!=LA_TAG || memcmp(&binding.id,c,10) || crypto_verify16(binding.token,c+24)){
            binding.tag=LA_TAG;memcpy(&binding.id,c,10);memcpy(binding.token,c+24,LA_TOKEN);
            dirty=true;
        }
    }
    if(state==LA_BAD_PIN && binding.tag==LA_TAG && !memcmp(&binding.id,c,10)){
        crypto_wipe(&binding,sizeof binding);dirty=true;
    }
    if(state==LA_OK)memcpy(out,job.data,32);
    if(state!=LA_PENDING && !job.debug){crypto_wipe(c+24,LA_TOKEN);job.state=0;}
    taskEXIT_CRITICAL();
    if(dirty)sys_config_save();
    return state;
}
#if defined(SOLIS_DEV_SLOT) && !defined(SOLIS_SIM)
// Read-only maintenance request. IRQ sets a page number. No raw BLE writes
// or access to the GUI's drafts, and no I2C or RTOS calls from EP0.
static volatile uint8_t debug_page;
static uint8_t debug_reply[36] __attribute__((aligned(4)));
uint8_t *bt_la_debug(unsigned page){
    static uint8_t copy[36] __attribute__((aligned(4)));
    memset(copy,0,sizeof copy);
    // One local presence bit, no verifier, address or authentication data.
    if(page==LA_PAGES){
        copy[0]=LA_PAGES+1;copy[1]=LA_OK;
        copy[2]=binding.tag==LA_TAG && la_matches(&binding.id);
        uint16_t sum=crc(copy+1,33);
        copy[34]=sum>>8;copy[35]=sum;
    }else if(page<LA_PAGES && debug_reply[0]==page+1){
        memcpy(copy,debug_reply,sizeof copy);debug_reply[0]=0;
    }else if(page<LA_PAGES)debug_page=page+1;
    return copy;
}
#endif
static void la_reset(void){
    job.state=0;memset(job.command,0,sizeof job.command);
#if defined(SOLIS_DEV_SLOT) && !defined(SOLIS_SIM)
    debug_page=0;debug_reply[0]=0;
#endif
}
#ifndef SOLIS_SIM
static void la_service(void){
    static uint8_t c[LA_CMD],r[LA_REPLY];
    taskENTER_CRITICAL();
    uint32_t now=xTaskGetTickCount();
#if defined(SOLIS_DEV_SLOT)
    if(!la_live(now)){debug_page=0;debug_reply[0]=0;}
    if(debug_page && !job.state && la_live(now)){
        la_start(debug_page-1,LA_READ,0,0,NULL,now);job.debug=true;debug_page=0;
    }
#endif
    if(job.state!=LA_PENDING){taskEXIT_CRITICAL();return;}
    bool send=!job.sent;
    uint32_t serial=job.serial;
    memcpy(c,job.command,sizeof c);
    unsigned state=LA_PENDING;
    if(!la_live(now) || job.generation!=epoch || memcmp(c,&latest.id,10))state=LA_LINK_LOST;
    else if(!la_profile(c[14],c[15],wide(c+20)))state=LA_PROFILE;
    else if(send && now-job.started>=800)state=LA_BUS;
    else if(now-job.started>=3800)state=LA_NO_REPLY;
    job.sent=true;
    taskEXIT_CRITICAL();
    if(state!=LA_PENDING)crypto_wipe(c+24,LA_TOKEN);
    else if(send){
        if(I2C2_WriteBytes(0x58,0xa7,c,c[15]==LA_READ?LA_SHORT:LA_CMD))state=LA_BUS;
        crypto_wipe(c+24,LA_TOKEN);
    }else{
        crypto_wipe(c+24,LA_TOKEN);
        memset(r,0,sizeof r);
        if(!I2C2_ReadBytes(0x58,0xa8,r,sizeof r) && !DMA1_CHANNEL5->dtcnt_bit.cnt &&
           !memcmp(c,r,15) && be(r+48)==crc(r,48) && r[15]>=LA_OK && r[15]<=LA_WAIT)
            state=r[15];
    }
    taskENTER_CRITICAL();
    if(serial==job.serial && job.state==LA_PENDING && state!=LA_PENDING){
        if(epoch!=job.generation)state=LA_FAILED;
        job.state=state;
        if(state==LA_OK)memcpy(job.data,r+16,32);
#if defined(SOLIS_DEV_SLOT)
        if(job.debug){
            debug_page=0;debug_reply[0]=0;
            debug_reply[1]=state;
            memset(debug_reply+2,0,32);
            if(state==LA_OK)memcpy(debug_reply+2,job.data,32);
            uint16_t sum=crc(debug_reply+1,33);
            debug_reply[34]=sum>>8;debug_reply[35]=sum;
            debug_reply[0]=c[14]+1;job.state=0;
        }
#endif
    }
    taskEXIT_CRITICAL();
}
#endif
