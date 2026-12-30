#include "energy_log.h"
#include <string.h>
#if defined(SOLIS_SERVICES) && !defined(ENERGY_TEST) && !defined(SOLIS_SIM)
#include "FreeRTOS.h"
#include "task.h"
#define LOCK() taskENTER_CRITICAL()
#define UNLOCK() taskEXIT_CRITICAL()
#else
#define LOCK() ((void)0)
#define UNLOCK() ((void)0)
#endif
#ifdef SOLIS_PORT_ALLOWANCE
#include "allowance_session.h"
static port_allowance reminder;
bool energy_allowance_begin(unsigned port,unsigned unit,uint32_t target,uint32_t now){
    LOCK();
    bool ok=allowance_start(&reminder,port,unit,target,now);
    UNLOCK();
    return ok;
}
void energy_allowance_read(port_allowance *out,uint32_t now){
    LOCK();
    allowance_tick(&reminder,now);
    *out=reminder;
    UNLOCK();
}
void energy_allowance_cancel(void){
    LOCK();
    allowance_cancel(&reminder);
    UNLOCK();
}
void energy_allowance_dismiss(void){
    LOCK();
    if(reminder.state!=ALLOW_RUNNING)reminder=(port_allowance){0};
    UNLOCK();
}
#endif
enum { HOLD_MS=2000, BUS_MS=900, MIN_START=90, MIN_DROP=60, MAX_END=30 };
typedef struct {
    energy_event row;
    uint32_t rem,last,ma,mw;
    bool valid;
} run;
typedef struct {
    run active,candidate;
    uint32_t changed;
    bool changing;
    energy_lane sample;
    uint32_t sampled;
} path;
static struct {
    uint32_t tick,wall,seconds,rem,dirty,flushed,saved,round_id;
    bool clock_set;
    unsigned pending_rounds;
    path inputs[4];
    energy_event rows[ENERGY_HISTORY];
    unsigned write,n,unsent;
    energy_round pack,rounds[PACK_HISTORY];
    unsigned history,profile;
    uint32_t last,ma_mv,live_mv;
    int32_t ma;
    bool valid,started;
    uint8_t live_soc;
    uint64_t covered_ms,missing_ms;
    struct {
        uint64_t base,paid,loss;
        int from,lowest;
        bool tracking;
    } learn;
    uint32_t bt_session;
    uint8_t bt_seq;
    bool bt_ok;
} book;

// The GUI can be preempted between sampling the clock and entering the
// critical section. A newer bus sample is not a 49-day communications gap.
static uint32_t elapsed(uint32_t now,uint32_t last){
    uint32_t d=now-last;
    return d>0x7fffffffu?0:d;
}
static unsigned lane(unsigned port){
    return port==E_INTERNAL?3:port==E_DC || port==E_MPPT?2:port;
}
uint32_t energy_stamp(uint32_t now,bool *dated){
    *dated=book.wall!=0;
    uint32_t since=elapsed(now,book.tick);
    return (*dated?book.wall:book.seconds)+(book.rem+since)/1000;
}
static uint32_t beginning(uint32_t now,uint8_t *flags){
    bool dated;
    uint32_t stamp=energy_stamp(now,&dated);
    if(dated)*flags|=E_CLOCK;
    return stamp;
}
static void mark(void){book.dirty++;}
static void finish(path *p,unsigned why){
    run *s=&p->active;
    s->row.end=why;
    book.rows[book.write]=s->row;
    book.write=(book.write+1)%ENERGY_HISTORY;
    if(book.n<ENERGY_HISTORY)book.n++;
    if(book.unsent<ENERGY_HISTORY)book.unsent++;
    memset(s,0,sizeof *s);
    mark();
}
static void note(run *s,uint32_t mv,uint32_t ma,uint32_t now){
    uint32_t mw=(mv*ma+500)/1000;
    uint32_t dt=elapsed(now,s->last);
    if(s->valid && dt<=HOLD_MS){
        s->row.ma_ms+=((uint64_t)(s->ma+ma)*dt+1)/2;
        s->row.mw_ms+=((uint64_t)(s->mw+mw)*dt+1)/2;
    }
    if(mw>s->row.peak_mw)s->row.peak_mw=mw;
    s->ma=ma;s->mw=mw;s->last=now;s->valid=true;
    s->row.seconds+=(dt+s->rem)/1000;
    s->rem=(dt+s->rem)%1000;
}
static void stale(path *p,uint32_t now){
    run *s=&p->active;
    if(p->sample.valid && elapsed(now,p->sampled)>BUS_MS)p->sample.valid=false;
    if((s->valid || s->row.flags&E_GAP) && elapsed(now,s->last)>HOLD_MS){
        s->row.flags|=E_GAP;
        finish(p,END_LOST);
    }
    if(p->changing && elapsed(now,p->candidate.last)>HOLD_MS)p->changing=false;
}
// kind=IDLE + mv=0 is a confirmed inactive path. A Type-C role with no
// current instead creates a connected/idle period, never an assumed unplug.
void energy_port_sample(unsigned channel,unsigned port,unsigned kind,bool valid,
                        uint32_t mv,uint32_t ma,uint32_t now){
#ifdef SOLIS_PORT_ALLOWANCE
    // The publisher already holds the lock. Include idle and failed reads.
    allowance_sample(&reminder,channel,port,kind,valid,mv,ma,now);
#endif
    if(channel>=4 || port>E_INTERNAL || lane(port)!=channel || kind>FLOW_OUT)return;
    path *p=&book.inputs[channel];
    stale(p,now);
    run *s=&p->active;
    bool active=s->valid || (s->row.flags&E_GAP);
    // A brief failed read can retain the previous display value only on
    // the same physical path. The integrator below never bridges that gap.
    if(p->sample.port!=port)p->sample=(energy_lane){.port=port};
    if(!valid || mv>60000 || ma>40000 || (kind!=FLOW_IDLE && mv<1000)){
        if(active){s->valid=false;s->row.flags|=E_GAP;}
        p->changing=false;
        return;
    }
    p->sample=(energy_lane){.port=port,.kind=kind,.mv=mv,.ma=ma,
                            .valid=kind!=FLOW_IDLE || ma<10};
    p->sampled=now;
    bool absent=kind==FLOW_IDLE&&!mv;
    if(kind==FLOW_IDLE)ma=0;
    if((!active && absent) || (active && !absent && s->row.port==port && s->row.kind==kind)){
        if(active){
            if(p->changing){s->valid=false;s->row.flags|=E_GAP;}
            note(s,mv,ma,now);
        }
        p->changing=false;
        return;
    }
    run *c=&p->candidate;
    if(!p->changing || c->row.kind!=kind || c->row.port!=port || absent!=(c->valid==false)){
        *c=(run){.last=now,.row={.port=port,.kind=kind}};
        c->row.start=beginning(now,&c->row.flags);
        p->changed=now;p->changing=true;
    }
    if(!absent)note(c,mv,ma,now);
    else c->last=now;
    if(now-p->changed<(kind==FLOW_IDLE?1000u:350u))return;
    if(active){
        unsigned why=s->row.port!=port?END_PATH:kind==FLOW_IDLE?END_IDLE:
                     s->row.kind==FLOW_IDLE?END_WORK:END_FLIP;
        s->row.seconds+=(s->rem+elapsed(p->changed,s->last))/1000;
        finish(p,why);
    }
    if(!absent){*s=*c;mark();}
    p->changing=false;
}

static void keep(energy_round a,bool restored){
    if(!a.source)return;
    if(restored){
        if(book.history==PACK_HISTORY)return;
        a.flags|=E_OLD;
        if(!(a.flags&E_SETTLED))a.flags|=E_RESTART;
        book.rounds[book.history++]=a;
    }else{
        if(book.history<PACK_HISTORY)book.history++;
        memmove(book.rounds+1,book.rounds,(book.history-1)*sizeof a);
        book.rounds[0]=a;
    }
}
static void cut(void){
    if(book.started){
        book.pack.flags|=E_SETTLED;
        keep(book.pack,false);
        book.round_id++;
        if(book.pending_rounds<PACK_HISTORY)book.pending_rounds++;
        mark();
    }
    memset(&book.pack,0,sizeof book.pack);
    book.valid=book.started=book.learn.tracking=false;
    book.covered_ms=book.missing_ms=0;
}
void energy_new_round(void){LOCK();cut();UNLOCK();}

static void learn(int soc,int32_t ma){
    energy_round *r=&book.pack;
    if(r->source!=PACK_BQ && r->source!=PACK_BT)return;
    if(soc<0 || soc>100)return;
    if(r->first==UNKNOWN_SOC)r->first=soc;
    if(book.learn.tracking){
        // Avoid treating a reset, pack swap or material recharge as a discharge.
        if(soc>book.learn.lowest+2 || soc+4<(int)r->last ||
           r->in_ma_ms-book.learn.paid>10ULL*3600000 ||
           book.missing_ms-book.learn.loss>5000)book.learn.tracking=false;
        if(soc<book.learn.lowest)book.learn.lowest=soc;
    }
    r->last=soc;
    if(!book.learn.tracking && soc>=MIN_START && ma< -50){
        book.learn.tracking=true;
        book.learn.base=r->out_ma_ms;
        book.learn.paid=r->in_ma_ms;
        book.learn.loss=book.missing_ms;
        book.learn.from=book.learn.lowest=soc;
    }
    if(!book.learn.tracking || soc>MAX_END || soc+MIN_DROP>book.learn.from || ma>=0)return;
    uint64_t loss=book.missing_ms-book.learn.loss;
    if(loss>5000)return;
    uint32_t drop=book.learn.from-soc;
    uint64_t net=r->out_ma_ms-book.learn.base;
    uint64_t credit=r->in_ma_ms-book.learn.paid;
    if(net<=credit+3600000ULL)return;
    uint64_t sample=(net-credit+1800000)/3600000;
    if(sample>UINT32_MAX*1ULL*drop/100)return;
    r->sample_mah=sample;
    r->reference_mah=(sample*100u+drop/2u)/drop;
    r->from=book.learn.from;r->to=soc;
    book.learn.tracking=false;
    mark();
}

static void part(bool charge,uint32_t a,uint32_t b,uint32_t wa,uint32_t wb,uint32_t dt){
    energy_round *r=&book.pack;
    uint64_t ma_ms=((uint64_t)(a+b)*dt+1)/2,mw_ms=((uint64_t)(wa+wb)*dt+1)/2;
    if(charge){r->in_ma_ms+=ma_ms;r->in_mw_ms+=mw_ms;}
    else{r->out_ma_ms+=ma_ms;r->out_mw_ms+=mw_ms;}
}
static void miss(uint32_t now){
    if(!book.started)return;
    book.valid=false;
    if(elapsed(now,book.last)>HOLD_MS)book.learn.tracking=false;
    book.pack.flags|=E_GAP;
}
void energy_pack_sample(unsigned source,unsigned profile,unsigned scale,unsigned series,
                        int soc,bool valid,int32_t ma,uint32_t mv,uint32_t now){
    if(source>PACK_CALC || scale>100 || series>255)return;
    if(book.started && (source!=book.pack.source || profile!=book.profile ||
                        scale!=book.pack.scale || series!=book.pack.series))cut();
    if(!source || !valid || ma< -300000 || ma>300000 || mv<2000 || mv>60000){
        miss(now);return;
    }
    if(book.started && elapsed(now,book.last)>60000u){miss(now);cut();}
    energy_round *r=&book.pack;
    uint32_t magnitude=ma<0?-ma:ma;
    uint32_t mw=(uint32_t)(((uint64_t)mv*magnitude+500)/1000);
    if(!book.started){
        r->source=source;r->first=r->last=UNKNOWN_SOC;r->scale=scale;r->series=series;
        r->start=beginning(now,&r->flags);
        book.profile=profile;
        book.last=now;book.started=true;
        mark();
    }else{
        uint32_t dt=elapsed(now,book.last);
        if(!book.valid || dt>HOLD_MS){
            book.missing_ms+=dt;
            r->missing_ms=book.missing_ms>UINT32_MAX?UINT32_MAX:book.missing_ms;
            r->flags|=E_GAP;
            if(dt>HOLD_MS)book.learn.tracking=false;
        }else{
            uint32_t a=book.ma<0?-book.ma:book.ma;
            if((ma>0 && book.ma<0) || (ma<0 && book.ma>0)){
                uint32_t zero=(dt*a+(a+magnitude)/2)/(a+magnitude);
                part(book.ma>0,a,0,book.ma_mv,0,zero);
                part(ma>0,0,magnitude,0,mw,dt-zero);
            }else part(ma>0 || book.ma>0,a,magnitude,book.ma_mv,mw,dt);
            book.covered_ms+=dt;
        }
    }
    r->seconds=(uint32_t)((book.covered_ms+book.missing_ms)/1000);
    r->covered=(uint32_t)(book.covered_ms/1000);
    book.ma=ma;book.ma_mv=mw;book.live_mv=mv;book.last=now;book.valid=true;
    book.live_soc=soc>=0 && soc<=100?soc:UNKNOWN_SOC;
    learn(soc,ma);
}

void energy_bus_read(uint32_t now,energy_bus *out){
    *out=(energy_bus){.soc=UNKNOWN_SOC};
    LOCK();
    for(unsigned i=0;i<4;i++){
        const path *p=&book.inputs[i];
        out->lane[i]=p->sample;
        if(!p->sample.valid || elapsed(now,p->sampled)>BUS_MS){
            out->lane[i]=(energy_lane){.port=p->sample.port?p->sample.port:i};
        }
    }
    out->source=book.pack.source;
    if(book.started && book.valid && elapsed(now,book.last)<=HOLD_MS){
        out->pack_valid=true;
        out->pack_mv=book.live_mv;
        out->pack_ma=book.ma;
        out->pack_mw=book.ma_mv;
        out->soc=book.live_soc;
    }
    UNLOCK();
    // Do the arithmetic outside the critical section. Never infer battery
    // power from these totals, or count the same shunt on both sides.
    for(unsigned i=0;i<4;i++){
        energy_lane *s=&out->lane[i];
        if(s->port==E_INTERNAL)continue;
        if(!s->valid){out->unknown|=1u<<i;continue;}
        uint32_t mw=((uint32_t)s->ma*s->mv+500u)/1000u;
        if(s->kind==FLOW_IN){out->in_mw+=mw;out->in_count++;}
        if(s->kind==FLOW_OUT){out->out_mw+=mw;out->out_count++;}
    }
}

void energy_wireless(uint32_t session,bool selected,bool valid,uint8_t sequence,
                     unsigned series,int soc,int32_t ma,uint32_t mv,uint32_t now){
    LOCK();
    if(!selected){book.bt_ok=false;}
    else if(!valid){book.bt_ok=false;miss(now);}
    else if(!book.bt_ok || session!=book.bt_session || sequence!=book.bt_seq){
        energy_pack_sample(PACK_BT,session,1,series,soc,true,ma,mv,now);
        book.bt_session=session;book.bt_seq=sequence;book.bt_ok=true;
    }
    UNLOCK();
}

void energy_clock(uint32_t now,uint32_t stamp){
    LOCK();
#ifdef SOLIS_PORT_ALLOWANCE
    allowance_tick(&reminder,now);
#endif
    uint32_t delta=now-book.tick;
    if(!book.clock_set){book.seconds=now/1000;book.rem=now%1000;book.clock_set=true;}
    else{book.seconds+=(delta+book.rem)/1000;book.rem=(delta+book.rem)%1000;}
    book.wall=stamp;book.tick=now;
    for(unsigned i=0;i<4;i++)stale(&book.inputs[i],now);
    if(book.started && elapsed(now,book.last)>HOLD_MS)miss(now);
    UNLOCK();
}

bool energy_pack_at(unsigned index,uint32_t now,energy_view *out){
    *out=(energy_view){.learning_from=UNKNOWN_SOC};
    LOCK();
    if(!index && book.started){
        out->value=book.pack;
        out->live=book.valid && elapsed(now,book.last)<=HOLD_MS;
        out->live_ma=book.ma;out->live_mv=book.live_mv;
        out->learning=book.learn.tracking;
        if(out->learning)out->learning_from=book.learn.from;
        if(!out->live){
            uint32_t gap=elapsed(now,book.last);
            out->value.seconds+=gap/1000;
            uint32_t missed=out->value.missing_ms;
            out->value.missing_ms=gap>UINT32_MAX-missed?UINT32_MAX:gap+missed;
            out->value.flags|=E_GAP;
        }
    }else if(index && index<=book.history)out->value=book.rounds[index-1];
    UNLOCK();
    return out->value.source!=0;
}
unsigned energy_events(int channel,energy_event *rows,unsigned capacity){
    unsigned j=0;
    LOCK();
    for(unsigned i=0;i<4 && j<capacity;i++){
        const run *s=&book.inputs[i].active;
        if((channel<0 || (unsigned)channel==i) && (s->valid || s->row.flags&E_GAP))rows[j++]=s->row;
    }
    for(unsigned i=0;i<book.n && j<capacity;i++){
        const energy_event *r=&book.rows[(book.write+ENERGY_HISTORY-1-i)%ENERGY_HISTORY];
        if(channel<0 || lane(r->port)==(unsigned)channel)rows[j++]=*r;
    }
    UNLOCK();
    return j;
}

bool energy_packet(energy_frame *dst,uint32_t now){
    *dst=(energy_frame){0};
    LOCK();
    bool ready=book.unsent || book.pending_rounds || book.dirty!=book.flushed ||
               (book.started && now-book.saved>=120000u);
    for(unsigned i=0;i<4;i++){
        const run *s=&book.inputs[i].active;
        if(s->valid || s->row.flags&E_GAP){
            dst->open[i]=s->row;
            if(now-book.saved>=120000u)ready=true;
        }else dst->open[i].port=255;
    }
    dst->pack=book.pending_rounds?book.rounds[book.pending_rounds-1]:book.pack;
    dst->round=book.round_id-book.pending_rounds;
    dst->generation=book.dirty;
    if(book.unsent)dst->closed=book.rows[(book.write+ENERGY_HISTORY-book.unsent)%ENERGY_HISTORY];
    UNLOCK();
    return ready;
}
void energy_committed(const energy_frame *sent,uint32_t now){
    LOCK();
    // A slow erase may have allowed the producer to lap the ring. Never
    // retire the new oldest record on the strength of an older write.
    if(sent->closed.end && book.unsent &&
       !memcmp(&sent->closed,&book.rows[(book.write+ENERGY_HISTORY-book.unsent)%ENERGY_HISTORY],
               sizeof sent->closed))book.unsent--;
    if(book.pending_rounds && (sent->pack.flags&E_SETTLED) &&
       sent->round==book.round_id-book.pending_rounds){
        book.pending_rounds--;
        if(!book.pending_rounds && book.started)mark();
    }
    book.flushed=sent->generation;book.saved=now;
    UNLOCK();
}
void energy_restore(const energy_frame *f,bool newest,bool another_round){
    LOCK();
    if(newest)book.round_id+=f->round+1;
    for(unsigned i=0;i<5 && book.n<ENERGY_HISTORY;i++){
        energy_event s=i==4?f->closed:f->open[i];
        if(i==4?!s.end:((!newest && f->generation!=UINT32_MAX) || s.port==255))continue;
        if(s.port>E_INTERNAL || s.kind>FLOW_OUT || s.end>END_WORK ||
           (i<4 && (s.end || lane(s.port)!=i)))continue;
        if(i<4)s.end=END_REBOOT;
        s.flags|=E_OLD;
        book.n++;
        book.rows[(book.write+ENERGY_HISTORY-book.n)%ENERGY_HISTORY]=s;
    }
    if(another_round && f->pack.source && f->pack.source<=PACK_CALC &&
       (f->pack.first<=100 || f->pack.first==UNKNOWN_SOC) &&
       (f->pack.last<=100 || f->pack.last==UNKNOWN_SOC))keep(f->pack,true);
    UNLOCK();
}
#if defined(SOLIS_SIM) || defined(ENERGY_TEST)
void energy_wipe_sim(void){
    memset(&book,0,sizeof book);
#ifdef SOLIS_PORT_ALLOWANCE
    reminder=(port_allowance){0};
#endif
}
#endif
