// Diagnostic build only. Reuse the I2C2 owner's clock from bus_profile.c.
// solis_bq_trace:1 carries only a register/command ID or a driver status.
enum { BQ_READ=1, BQ_WRITE, BQ_SETUP, BQ_WAIT, BQ_END, BQ_SHORT, BQ_PEC, BQ_HEADER, BQ_COMMAND };
enum { BQ_SUMMARY=BASE_PROFILE_PAGES+BQ_STEPS };
typedef struct {
    stamp start, setup, wait, end;
    unsigned result;
} bq_transfer;
static struct {
    bool active, invalid;
    unsigned cmd, step, mask, completed;
    TickType_t tick;
    bq_transfer tx[BQ_STEPS];
} bq;

static void bq_begin(void)
{
    bq.tick=xTaskGetTickCount();
    bq.invalid=false;
    bq.mask=bq.completed=bq.cmd=0;
    bq.step=BQ_STEPS;
    bq.active=true;
}

static unsigned bq_step(unsigned event,unsigned reg)
{
    static const uint8_t words[]={0x0d,0x0f,0x10,0x17,0x12,0x13,0x0a,0x4f};
#ifdef SOLIS_SERVICES
    if(event==BQ_READ && reg==9)return 14;
    if(event==BQ_READ && (reg==0x18 || reg==0x0c))return 16;
    if(bq.cmd && bq.cmd!=0x54 && bq.cmd!=0x71 && bq.cmd!=0x7b)return 15+(event==BQ_READ);
#endif
    if(event==BQ_READ && reg!=0x44){
        for(unsigned i=0;i<sizeof words;i++)if(reg==words[i])return i;
        return BQ_STEPS;
    }
    if(event==BQ_WRITE && reg!=0)return BQ_STEPS;
    unsigned pair=bq.cmd==0x54?8:bq.cmd==0x71?10:bq.cmd==0x7b?12:BQ_STEPS;
    return pair+(event==BQ_READ);
}

void solis_bq_trace(unsigned event,unsigned value)
{
    if(!bq.active || running!=&owners[0] || __get_IPSR())return;
    if(event==BQ_COMMAND){bq.cmd=value;return;}
    stamp now=sample(P_SBS);
    if(event==BQ_READ || event==BQ_WRITE){
        unsigned i=bq.step=bq_step(event,value);
        if(i>=BQ_STEPS || (bq.mask & (1u<<i)) || bq.mask!=bq.completed){
            bq.invalid=true;
            return;
        }
        bq.mask|=1u<<i;
        bq.tx[i].start=now;
        return;
    }
    if(bq.step>=BQ_STEPS){bq.invalid=true;return;}
    bq_transfer *t=&bq.tx[bq.step];
    switch(event){
    case BQ_SETUP: t->setup=t->wait=now; break; // No wait after failed setup
    case BQ_WAIT: t->wait=now; break;
    case BQ_END:
        t->end=now;
        t->result=value;
        bq.completed|=1u<<bq.step;
        break;
    case BQ_SHORT: case BQ_PEC: case BQ_HEADER:
        if(!t->result)t->result=256+event-BQ_SHORT; // Driver failure takes priority
        break;
    default: bq.invalid=true;
    }
}

// Publish after the timed section. USB reads a generation before and after
// the set. No mutex, IRQ masking, extra bus access or retries in the task.
static bool bq_finish(uint32_t wall,uint32_t run)
{
    bq.active=false;
    volatile uint32_t *s=pages[BQ_SUMMARY];
    s[0]++;
    // CYCCNT wraps every 14.91 s at 288 MHz. Drop ambiguous samples.
    if(bq.invalid || bq.mask!=bq.completed || run>wall ||
       xTaskGetTickCount()-bq.tick>=pdMS_TO_TICKS(14000)){
        s[2]++;
        s[0]++;
        return false;
    }
    bool longest=!s[1] || wall>s[4];
    s[1]++;
    if(longest){
        s[3]=s[1];s[4]=wall;s[5]=run;s[6]=bq.mask;s[7]=bq.tick;
    }
    for(unsigned i=0;i<BQ_STEPS;i++){
        if(!(bq.mask & (1u<<i)))continue;
        volatile uint32_t *p=pages[BASE_PROFILE_PAGES+i];
        const bq_transfer *t=&bq.tx[i];
        uint32_t elapsed=(t->end.wall-t->start.wall)/288;
        uint32_t on=(t->end.run-t->start.run)/288;
        if(t->result==I2C_ERR_ACKFAIL)s[9]++;
        else if(t->result==I2C_ERR_TIMEOUT)s[10]++;
        else if(t->result && t->result<256)s[11]++;
        else if(t->result>=256 && t->result<=258)s[12+t->result-256]++;
        if(p[3]<=UINT32_MAX-elapsed && p[4]<=UINT32_MAX-on){
            p[0]++;
            p[1]+=t->result>0 && t->result<256;
            p[2]+=t->result>=256;
            p[3]+=elapsed;p[4]+=on;
            if(elapsed>p[5]){p[5]=elapsed;p[6]=on;}
            p[7]+=elapsed>=50000;
            p[15]+=elapsed>=200000;
        }else s[8]++;
        if(longest){
            // Always the same round. Cumulative boundaries avoid rounding
            // drift. Unused rows from older rounds are excluded by mask.
            p[8]=t->result;
            p[9]=(t->setup.wall-t->start.wall)/288;
            p[10]=(t->wait.wall-t->start.wall)/288;
            p[11]=elapsed;
            p[12]=(t->setup.run-t->start.run)/288;
            p[13]=(t->wait.run-t->start.run)/288;
            p[14]=on;
        }
    }
    s[0]++;
    return true;
}
