// +55 only. Limit a single gauge telemetry transaction, not the whole poll.
// Never hold the scheduler or disable an interrupt to meet this budget.
#include "bq_deadline.h"
enum { BQ_BUDGET = 50000u * 288u, SDK_END = 1 };
enum { LIMIT=2, NACK, EARLY_STOP, BUS_ERROR, COUNT_LIMIT, LATE_OK };
static i2c_handle_type *timed_dma;

static bool gauge_transfer(i2c_handle_type *h)
{
    return h->i2cx==I2C2 && running==&owners[0] && !__get_IPSR() &&
           bq.active && !bq.invalid && bq.step<BQ_STEPS && bq.mask!=bq.completed;
}

static uint32_t gauge_elapsed(void)
{
    return DWT->CYCCNT-bq.tx[bq.step].start.wall;
}

// Single writer. The USB interrupt can read this page mid-update.
static void gauge_event(unsigned cause,i2c_handle_type *h,uint32_t phase,uint32_t sts)
{
    volatile uint32_t *p=pages[BQ_PAGES];
    p[0]++;
    p[cause]++;
    if(cause>=LIMIT && cause<=COUNT_LIMIT){
        p[8]=bq.step;
        p[9]=phase; // awaited flag, or zero for DMA completion
        p[10]=sts;
        p[11]=gauge_elapsed()/288;
        p[12]=cause;
        p[13]=h->i2cx->ctrl2;
        p[14]=GPIOA->idt&3;
        p[15]=xTaskGetTickCount();
    }
    p[0]++;
}

static bool gauge_expired(void)
{
#ifdef SOLIS_SERVICES
    // A single detail call includes both the command and reply. Leave
    // headroom for DMA abort, recovery and validation on the way out.
    if(bq.step==15 || bq.step==16)
        return DWT->CYCCNT-starts[P_SBS].wall>=22000u*288u;
#endif
    return gauge_elapsed()>=BQ_BUDGET;
}

static unsigned gauge_fault(uint32_t sts,i2c_status_type error)
{
    if((sts&I2C_ACKFAIL_FLAG) || error==I2C_ERR_ACKFAIL)return NACK;
    if(error!=I2C_OK || (sts&(I2C_ARLOST_FLAG|I2C_BUSERR_FLAG|I2C_OUF_FLAG|
                               I2C_PECERR_FLAG|I2C_TMOUT_FLAG)))return BUS_ERROR;
    return 0;
}

static i2c_status_type gauge_result(unsigned cause)
{
    if(cause==NACK)return I2C_ERR_ACKFAIL;
    if(cause==EARLY_STOP)return I2C_ERR_STOP;
    if(cause==BUS_ERROR)return I2C_ERR_INTERRUPT;
    return I2C_ERR_TIMEOUT;
}

i2c_status_type solis_bq_wait_flag(i2c_handle_type *h,uint16_t address,
                                  uint32_t flag,uint32_t check,uint32_t timeout)
{
    if(address!=0x16 || !gauge_transfer(h))return i2c_wait_flag(h,flag,check,timeout);
    bool idle=flag==I2C_BUSYF_FLAG;
    if(idle){
        timed_dma=NULL;
        gauge_event(1,h,flag,0);
    }
    for(;;){
        uint32_t sts=h->i2cx->sts;
        // Before START a STOP can belong to the previous transfer.
        unsigned cause=idle?0:gauge_fault(sts,h->error_code);
        if(!cause && !idle && (sts&I2C_STOPF_FLAG))cause=EARLY_STOP;
        if(!cause && gauge_expired())cause=LIMIT;
        if(!cause){
            if(idle?!(sts&flag):(sts&flag)){
                if(flag==I2C_TDC_FLAG || flag==I2C_TCRLD_FLAG)timed_dma=h;
                return I2C_OK;
            }
            if(timeout--)continue; // fallback if CYCCNT is stopped
            cause=COUNT_LIMIT;
        }
        gauge_event(cause,h,flag,sts);
        if(cause==NACK && (check&I2C_EVENT_CHECK_ACKFAIL))
            i2c_flag_clear(h->i2cx,I2C_ACKFAIL_FLAG);
        h->error_code=gauge_result(cause);
        return h->error_code;
    }
}

bool solis_bq_wait_end(i2c_handle_type *h,uint32_t timeout,i2c_status_type *result)
{
    if(h!=timed_dma || !gauge_transfer(h))return false;
    timed_dma=NULL;
    for(;;){
        // STOP is expected here. Only the SDK IRQ can confirm completion.
        uint32_t sts=h->i2cx->sts;
        unsigned cause=gauge_fault(sts,h->error_code);
        if(!cause && gauge_expired())cause=LIMIT;
        if(!cause && !timeout--)cause=COUNT_LIMIT;
        if(h->status==SDK_END){
            *result=h->error_code;
            if(*result!=I2C_OK)gauge_event(gauge_fault(0,*result),h,0,sts);
            else if(gauge_expired())gauge_event(LATE_OK,h,0,sts);
            return true;
        }
        if(cause){
            gauge_event(cause,h,0,sts);
            *result=gauge_result(cause);
            return true;
        }
    }
}
