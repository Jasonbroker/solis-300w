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
static void la_start(uint8_t page,uint8_t word,uint32_t before,uint32_t after,const uint8_t *pin,uint32_t now){
    uint8_t *c=job.command;
    memcpy(c,&latest.id,10);
    if(!job.serial)job.serial=now;
    la_put(c+10,++job.serial);c[14]=page;c[15]=word;
    la_put(c+16,before);la_put(c+20,after);
    if(pin)memcpy(c+24,pin,4);else memset(c+24,0xff,4);
    uint16_t check=crc(c,28);c[28]=check>>8;c[29]=check;
    job.sent=false;job.started=now;job.state=LA_PENDING;job.generation=epoch;
}
static bool la_profile(unsigned page,unsigned word,uint32_t after){
    if(page!=LA_SYSTEM || word>1)return true;
    if(g_sys_config.cell_count!=latest.cells)return false;
    if(word==0)return after==latest.cells;
    unsigned profile=g_sys_config.batt_type_idx;
    if(after==1)return profile==0;
    if(after!=0 || (profile!=5 && profile!=6))return false;
    for(unsigned i=0;i<latest.cells;i++)if(latest.cell[i]>3650)return false;
    return true;
}
void bt_la_cancel(void){
    taskENTER_CRITICAL();
    if(!job.debug && (job.command[15]==LA_READ || !job.sent || job.state!=LA_PENDING)){
        memset(job.command,0,sizeof job.command);job.state=0;
    }
    taskEXIT_CRITICAL();
}
bool bt_la_start(const bms_id *id,uint8_t page,uint8_t word,uint32_t before,uint32_t after,const uint8_t *pin){
    taskENTER_CRITICAL();
    uint32_t now=xTaskGetTickCount();
    bool can=page<LA_PAGES && la_live(now) && la_profile(page,word,after) && !memcmp(&latest.id,id,10) &&
        (job.state!=LA_PENDING || now-job.started>4000);
    if(can){la_start(page,word,before,after,pin,now);job.debug=false;}
    taskEXIT_CRITICAL();
    return can;
}
uint8_t bt_la_result(uint8_t *out){
    taskENTER_CRITICAL();
    uint32_t now=xTaskGetTickCount();
    if(job.generation!=epoch || !la_live(now) || (job.state==LA_PENDING && now-job.started>4000))
        job.state=LA_FAILED;
    uint8_t state=job.debug?LA_FAILED:job.state;
    if(state==LA_OK)memcpy(out,job.data,32);
    if(state!=LA_PENDING && !job.debug){memset(job.command+24,0,4);job.state=0;}
    taskEXIT_CRITICAL();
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
    if(page<LA_PAGES && debug_reply[0]==page+1){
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
    bool valid=la_live(now) && la_profile(c[14],c[15],wide(c+20)) && job.generation==epoch && !memcmp(c,&latest.id,10) &&
        now-job.started<3800 && (!send || now-job.started<800);
    job.sent=true;memset(job.command+24,0,4);
    taskEXIT_CRITICAL();
    unsigned state=LA_PENDING;
    if(!valid){memset(c+24,0,4);state=LA_FAILED;}
    else if(send){
        if(I2C2_WriteBytes(0x58,0xa7,c,sizeof c))state=LA_FAILED;
        memset(c+24,0,4);
    }else{
        memset(r,0,sizeof r);
        if(!I2C2_ReadBytes(0x58,0xa8,r,sizeof r) && !DMA1_CHANNEL5->dtcnt_bit.cnt &&
           !memcmp(c,r,15) && be(r+48)==crc(r,48) && r[15]>=LA_OK && r[15]<=LA_UNSUPPORTED)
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
