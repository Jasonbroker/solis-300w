#include "incidents.h"
#include <string.h>
#if defined(SOLIS_SERVICES) || defined(ARCHIVE_TEST)
#include "energy_log.h"
#endif
#ifdef SOLIS_SERVICES
#include "sys_config.h"
#include "FreeRTOS.h"
#include "task.h"
#define ENTER() taskENTER_CRITICAL()
#define LEAVE() taskEXIT_CRITICAL()
#else
#define ENTER() ((void)0)
#define LEAVE() ((void)0)
#endif

// Timestamps use unsigned subtraction for tick rollover. No active status is
// inferred from the journal, which deliberately survives a cable disconnect.
static incident journal[INCIDENT_HISTORY];
static unsigned head,count,archived;
static incident earlier[INCIDENT_HISTORY];
static uint32_t next_serial;
static struct input_state {
    uint32_t valid_at, vi_at, fall_at, read_at, serial, empty_at;
    uint16_t power, peak, volts;
    uint8_t failures, trips;
    bool input, active, falling, reduced, hv, waiting, empty, blocked;
} inputs[3];
static struct {
    incident sample;
    uint32_t when;
    bool valid;
} detached;
typedef struct {
    uint8_t series, mismatch, configured;
    uint32_t stamp;
} series_state;
static series_state wireless;
static struct {
    uint32_t last_ma_at, last_soc_at, op, safety, last_probe, probe_at;
    uint32_t pf_at, last_alert, last_status, pf_word;
    int ma, percent;
    uint8_t probes;
    series_state wired;
    uint32_t safety_at,manual_at,request_serial,request_at,cells_at;
    uint16_t cells[6],voltage;
    uint8_t series;
    bool status_known,status_seen,manual,queried;
    bool seen, enabled, online, lost, have_soc, have_probe, have_alert, have_pf;
    bool ss_reported;
    incident before;
} pack;

static unsigned priority(unsigned kind)
{
    switch(kind){
    case REPORT_PF:case REPORT_SERIES:return 4;
    case REPORT_SAFETY:case REPORT_SW:return 3;
    case REPORT_LIMITED:case REPORT_BQ_LOST:case REPORT_BT_LOST:case REPORT_RESTORE:return 2;
    default:return 1;
    }
}
static incident *by_id(uint32_t serial)
{
    if(serial)for(unsigned i=0;i<count;i++)if(journal[i].serial==serial)return &journal[i];
    return NULL;
}
static uint32_t log_event(incident value,unsigned kind,unsigned ch,uint32_t flags,uint32_t now)
{
    // One event per sustained condition, with a short noise holdoff. A new
    // code on the same converter must remain visible independently.
    for(unsigned n=0;n<count;n++){
        incident *old=&journal[(head+INCIDENT_HISTORY-n)%INCIDENT_HISTORY];
        if(now-old->when>10000)break;
        if(old->kind==kind && old->channel==ch && (kind==REPORT_SW || old->flags==flags) &&
           old->trips==value.trips && old->seen_cells==value.seen_cells)return old->serial;
    }
    if(count)head=(head+1)%INCIDENT_HISTORY;
    if(count<INCIDENT_HISTORY)count++;
    if(!++next_serial)next_serial++;
    value.serial=next_serial;
    value.when=now;
#if defined(SOLIS_SERVICES) || defined(ARCHIVE_TEST)
    bool dated;
    value.local=energy_stamp(now,&dated);
    if(!dated)value.local=0;
#endif
    value.unread=true;
    value.kind=kind;
    value.channel=ch;
    value.flags=flags;
    journal[head]=value;
    return value.serial;
}

static incident snapshot(uint32_t now)
{
    incident s={0};
    if(pack.series && now-pack.cells_at<=1000){
        memcpy(s.cell_mv,pack.cells,sizeof s.cell_mv);
        s.pack_mv=pack.voltage;
        s.cell_count=pack.series;
    }
    if(pack.seen && now-pack.last_ma_at<=800){
        s.has_ma=true;
        s.charging_ma=pack.ma;
    }
    for(unsigned i=0;i<3;i++){
        struct input_state *p=&inputs[i];
        if(p->active && p->input && now-p->valid_at<=500 && now-p->vi_at<=650){
            s.sources|=1u<<i;
            s.before_dw+=p->power;
            s.port_dw[i]=p->power;
        }
    }
    return s;
}
static incident evidence(uint32_t now)
{
    incident s=snapshot(now);
    if(pack.have_probe && now-pack.probe_at<=2500){
        incident before=pack.before;
        if(before.sources)before.after_dw=s.before_dw;
        return before;
    }
    return s;
}
static incident preceding(uint32_t now)
{
    // Both source tasks may observe detach before the next BQ current word.
    // Preserve the last coherent port set for at most one short transition.
    incident s=snapshot(now);
    if(detached.valid && now-detached.when<=450 && !(s.sources&~detached.sample.sources)){
        if(!detached.sample.has_ma && s.has_ma){
            detached.sample.has_ma=true;
            detached.sample.charging_ma=s.charging_ma;
        }
        s=detached.sample;
    }
    return s;
}
static void check_safety(uint32_t now,bool force)
{
    // A bouncing connector cannot turn a power-edge trigger into a poll.
    if(pack.have_probe && now-pack.last_probe<750 && (!force || pack.probes))return;
    if(!pack.have_probe || now-pack.probe_at>=750)pack.before=preceding(now);
    pack.probe_at=pack.last_probe=now;
    pack.have_probe=true;
    pack.probes=2;
}
static bool full(uint32_t now)
{
    return pack.have_soc && now-pack.last_soc_at<12000 && pack.percent>=99;
}
static bool diagnosed(uint32_t now)
{
    return pack.have_alert && now-pack.last_alert<4000;
}

static void port_power(struct input_state *p,unsigned i,const port_value *v,uint32_t now)
{
    unsigned dw=v->watts>0 && v->watts<256?(unsigned)(v->watts*10+.5f):0;
    unsigned dv=v->volts>0 && v->volts<40?(unsigned)(v->volts*10+.5f):0;
    // Compare only continuous measured samples of the same attached sink.
    // A normal taper, an idle accessory and a missing frame are not a drop.
    if(!p->input || !p->active || now-p->vi_at>650){
        p->falling=p->reduced=false;
    }else if(!p->falling){
        if(p->power>=100 && dw*3<=p->power && !p->reduced && !full(now)){
            p->peak=p->power;
            p->fall_at=now;
            p->falling=true;
            p->hv=p->volts>=85;
            if(pack.online)check_safety(now,false);
        }
    }else if(dw*2>=p->peak || full(now)){
        p->falling=false;
    }else if(now-p->fall_at>=2400){
        if(!p->trips && !diagnosed(now)){
            incident s={.sources=1u<<i,.before_dw=p->peak,.after_dw=dw};
            s.port_dw[i]=p->peak;
            unsigned kind=dw<10?REPORT_STOP:p->hv && dv>=40 && dv<63?REPORT_LOW_V:REPORT_DROP;
            if((pack.op&OP_XCHG) && now-pack.last_status<=5000 && kind==REPORT_STOP)
                kind=REPORT_LIMITED;
            if(kind==REPORT_LIMITED)p->blocked=true;
            log_event(s,kind,i,0,now);
        }
        p->falling=false;
        p->reduced=true;
    }
    // A blocked pack can be at zero from the very first sample. No power
    // edge exists. Only a fresh XCHG flag and a sustained, online sink
    // justify a notice. An idle 5 V connection alone means nothing.
    if(!p->input || !p->active || now-p->vi_at>650 || dw>=10 || full(now)){
        p->empty=p->blocked=false;
    }else if(!p->empty){
        p->empty=true;
        p->empty_at=now;
    }else if(!p->blocked && now-p->empty_at>=4000 && !p->trips && pack.online &&
             (pack.op&OP_XCHG) && now-pack.last_status<=5200 &&
             pack.seen && now-pack.last_ma_at<=600 && pack.ma<=50){
        p->blocked=true;
        if(!diagnosed(now) && (!pack.safety || now-pack.safety_at>6000) && !(pack.op&(OP_SS|OP_PF))){
            incident s={.sources=1u<<i,.before_dw=dw,.after_dw=dw,.charging_ma=pack.ma,.has_ma=true};
            s.port_dw[i]=dw;
            log_event(s,REPORT_LIMITED,i,OP_XCHG,now);
        }
    }
    if(dw>=100 && dw*2>=p->peak)p->reduced=false;
    p->active=p->input;
    p->vi_at=now;
    p->volts=dv;
    p->power=dw;
}

bool incident_port(unsigned i,const port_value *v,power_result r,uint32_t now)
{
    if(i>2 || !v)return false;
    bool ask=false;
    ENTER();
    struct input_state *p=&inputs[i];
    if(r.ok&PORT_DIRECTION){
        unsigned trip=v->system>>6;
        if(trip&~p->trips){
            incident s=snapshot(now);
            s.trips=trip;
            p->serial=log_event(s,REPORT_SW,i,0,now);
            p->read_at=now;
            p->waiting=true;
            pack.have_alert=true;
            pack.last_alert=now;
            ask=true;
        }
        p->trips=trip;
    }
    if(p->waiting && (r.ok&PORT_FAULTS)){
        incident *e=by_id(p->serial);
        if(e && now-p->read_at<=1000){
            // The exception bits persist until power-up. Only display them
            // as records, never assign them as causes of this shutdown.
            for(unsigned j=0;j<20;j++)if(j!=12 && v->exceptions[j])e->flags|=1u<<j;
        }
        ask=p->waiting=false;
    }
    if(p->waiting && now-p->read_at>1000)p->waiting=false;
    const unsigned fresh=PORT_LINK|PORT_DIRECTION;
    if((r.ok&fresh)==fresh){
        bool sink=(v->link&2u) && !(v->link&0x80) &&
                  ((v->link&0x40) || v->direction==1 || (v->typec>>6)==1);
        if(p->input && !sink && p->active && p->power>=10 &&
           (!detached.valid || now-detached.when>450)){
            detached.sample=snapshot(now);
            detached.when=now;
            detached.valid=detached.sample.sources!=0;
        }
        if(!p->input && sink)detached.valid=false;
        p->input=sink;
        p->valid_at=now;
        if(!p->input)p->empty=p->blocked=p->active=p->falling=false;
        if(r.ok&PORT_VI)port_power(p,i,v,now);
    }
    if(r.failed&(fresh|PORT_VI)){
        if(p->failures<255 && ++p->failures==6 && p->active)
            log_event((incident){0},REPORT_PORT_DATA,i,0,now);
        p->falling=p->empty=false;
    }else if((r.ok&(fresh|PORT_VI))==(fresh|PORT_VI))p->failures=0;
    LEAVE();
    return ask;
}
void incident_restore(unsigned channel,unsigned error,uint32_t now)
{
    if(channel>=3 || !error)return;
    ENTER();
    log_event((incident){0},REPORT_RESTORE,channel,error,now);
    LEAVE();
}

unsigned incident_series(const int16_t *cells,unsigned total)
{
    unsigned n=0,sum=0;
    for(unsigned i=0;i<6;i++){
        if(cells[i]<=0)continue;
        if(i!=n || cells[i]>5000)return 0;
        sum+=cells[i];n++;
    }
    return n>=2 && total && total+400>=sum && sum+400>=total?n:0;
}
static void observe_cells(series_state *s,unsigned configured,unsigned seen,uint32_t now)
{
    if(!seen || !configured || seen==configured){s->mismatch=0;return;}
    if(s->series!=seen || s->configured!=configured || now-s->stamp>4000)s->mismatch=0;
    s->series=seen;
    s->configured=configured;
    s->stamp=now;
    if(s->mismatch<3 && ++s->mismatch==3){
        incident event=s==&pack.wired?snapshot(now):(incident){0};
        event.seen_cells=seen;
        event.before_cells=configured;
        log_event(event,REPORT_SERIES,GAUGE,0,now);
    }
}
void incident_cells(const int16_t *mv,unsigned n,unsigned total,uint32_t now)
{
    ENTER();
    if(mv && n>=2 && n<=6 && total && total<=UINT16_MAX){
        pack.series=n;
        pack.cells_at=now;
        pack.voltage=total;
        for(unsigned i=0;i<6;i++)pack.cells[i]=i<n?mv[i]:0;
    }else pack.series=0;
    LEAVE();
}
void incident_pack(int percent,unsigned configured,unsigned seen,uint32_t now)
{
    ENTER();
    if(percent>=0 && percent<=100){
        pack.percent=percent;
        pack.have_soc=true;
        pack.last_soc_at=now;
    }else if(percent<0)observe_cells(&pack.wired,configured,seen,now);
    LEAVE();
}

void incident_gauge(uint32_t ok,int ma,uint32_t op,uint32_t now)
{
    ENTER();
    if(ok&BQ_AMPS){
        if(pack.seen && now-pack.last_ma_at<=1000 && pack.ma>=500 &&
           (ma<=50 || (pack.ma>=1500 && ma*3<=pack.ma)))check_safety(now,false);
        pack.ma=ma;
        pack.last_ma_at=now;
        pack.seen=true;
        pack.lost=false;
    }
    if(ok&BQ_OPER){
        unsigned rising=op&~pack.op;
        pack.op=op;
        pack.last_status=now;
        pack.status_seen=true;
        if((rising&OP_SS) || ((rising&OP_XCHG) && !full(now)))check_safety(now,true);
        if(!(op&OP_XCHG))for(unsigned i=0;i<3;i++)inputs[i].blocked=false;
        if(!(op&OP_SS))pack.ss_reported=false;
        if(!(op&OP_PF))pack.pf_word=0;
        if(rising&OP_PF){
            pack.pf_at=pack.last_alert=now;
            pack.have_alert=pack.have_pf=true;
            log_event(evidence(now),REPORT_PF,GAUGE,0,now);
        }
    }
    LEAVE();
}

void incident_detach(void)
{
    ENTER();
    memset(&pack,0,sizeof pack);
    detached.valid=false;
    LEAVE();
}
void incident_link(bool enabled,bool online,uint32_t now)
{
    ENTER();
    if(!enabled){if(pack.enabled || pack.seen)memset(&pack,0,sizeof pack);}
    else{
        if(pack.seen && !pack.lost && (!online || now-pack.last_ma_at>=2000)){
            log_event(evidence(now),REPORT_BQ_LOST,GAUGE,0,now);
            pack.lost=true;
        }
        if(!online && pack.online)memset(&pack,0,sizeof pack);
        pack.online=online;
        pack.enabled=true;
    }
    LEAVE();
}

// Bluetooth has no verified BQ status word. Use only the sequence number
// and cell data from the existing receiver feed. Browsing is not link loss.
void incident_wireless(uint32_t session,bool active,bool live,uint8_t seq,
                       unsigned configured,unsigned seen,uint32_t now)
{
    static uint32_t previous,updated;
    static uint8_t last;
    static bool ready;
    if(!active || session!=previous){
        ready=false;
        previous=session;
        ENTER();wireless.mismatch=0;LEAVE();
    }
    if(!active)return;
    if(live && (!ready || seq!=last)){
        updated=now;last=seq;ready=true;
        ENTER();observe_cells(&wireless,configured,seen,now);LEAVE();
    }else if(ready && now-updated>5000){
        ENTER();
        log_event((incident){0},REPORT_BT_LOST,GAUGE,0,now);
        LEAVE();
        ready=false;
    }
}

void incident_check(charge_check *out,bool request,uint32_t now)
{
    if(!out)return;
    ENTER();
    bool online=pack.enabled && pack.online;
    if(pack.manual && now-pack.manual_at>1200)pack.manual=false;
    bool latest=pack.status_known && now-pack.safety_at<=1000;
    if(request && online && !latest && (!pack.queried || now-pack.manual_at>=1500)){
        pack.manual_at=now;
        pack.manual=pack.queried=true;
    }
    *out=(charge_check){.op=pack.op,.safety=pack.safety,.ma=pack.ma,.percent=pack.percent,
        .enabled=pack.enabled,.online=online,
        .op_ok=online && now-pack.last_status<=6000 && pack.status_seen,
        .ma_ok=online && pack.seen && now-pack.last_ma_at<=800,
        .soc_ok=online && pack.have_soc && now-pack.last_soc_at<12000,
        .pending=online && pack.manual,
        .safety_ok=online && latest};
    const series_state *ss=online?&pack.wired:&wireless;
    if(ss->mismatch==3 && now-ss->stamp<=4000){
        out->seen=ss->series;
        out->configured=ss->configured;
    }
    LEAVE();
}

unsigned incident_due(uint32_t now)
{
    unsigned job=0;
    ENTER();
    if(now-pack.probe_at>1200)pack.probes=0;
    if(now-pack.pf_at>1500)pack.have_pf=false;
    if(now-pack.manual_at>1200)pack.manual=false;
    if(now-pack.request_at>1200)pack.request_serial=0;
    if(pack.probes==2 || (pack.probes==1 && now-pack.probe_at>=250))job=SAFETY;
    else if(pack.have_pf)job=PF;
    else if(pack.manual && !pack.probes)job=SAFETY;
    else if(pack.request_serial)job=POWER_SBS_REQUEST;
    LEAVE();
    return job;
}
void incident_result(unsigned field,bool ok,uint32_t bits,bool probe,uint32_t now)
{
    if(field==POWER_SBS_REQUEST){
        ENTER();
        incident *e=by_id(pack.request_serial);
        if(ok && e && bits<=UINT16_MAX && now-pack.request_at<=1200){
            unsigned scale=1;
#ifdef SOLIS_SERVICES
            if(g_sys_config.bq_scale)scale=g_sys_config.bq_scale;
#endif
            e->has_request=scale<=100;
            e->request_scale=scale;
            e->request_ma=bits;
        }
        pack.request_serial=0;
        LEAVE();
        return;
    }
    if(field!=SAFETY && field!=PF)return;
    ENTER();
    if(field==PF){
        if(ok && bits){
            // Fill an existing PF edge with its verified status word.
            incident *old=NULL;
            for(unsigned n=0;n<count;n++){
                incident *e=&journal[(head+INCIDENT_HISTORY-n)%INCIDENT_HISTORY];
                if(e->kind==REPORT_PF && !e->flags && now-e->when<2000){old=e;break;}
            }
            if(old)old->flags=bits;
            else if(bits!=pack.pf_word)log_event(evidence(now),REPORT_PF,GAUGE,bits,now);
            pack.have_alert=true;
            pack.last_alert=now;
        }
        if(ok)pack.pf_word=bits;
        pack.have_pf=false;
    }else{
        pack.manual=false;
        pack.status_known=ok;
        pack.safety_at=now;
        // If an ordinary on-page read completed between the two probes,
        // use it for the follow-up as well once the debounce window is due.
        if(pack.probes && (probe || now-pack.probe_at>=250))pack.probes--;
        if(ok && bits){
            if(pack.safety!=bits || (probe && (!pack.ss_reported || now-pack.last_alert>10000))){
                uint32_t previous=next_serial;
                uint32_t id=log_event(evidence(now),REPORT_SAFETY,GAUGE,bits,now);
                // Only CHGC / PCHGC. Deduplicated records must retain their
                // original post-trip reading, even after a quick reconnect.
                if(previous!=next_serial && (bits&0x02800000u)){
                    pack.request_serial=id;
                    pack.request_at=now;
                }
            }
            pack.safety=bits;
            pack.ss_reported=true;
            pack.have_alert=true;
            pack.last_alert=now;
            pack.probes=0;
        }else{
            if(ok){pack.safety=0;pack.ss_reported=false;}
            if(probe && !pack.probes && (pack.op&OP_SS) &&
               !pack.ss_reported && now-pack.last_status<=1500){
                log_event(evidence(now),REPORT_SAFETY,GAUGE,0,now);
                pack.ss_reported=pack.have_alert=true;
                pack.last_alert=now;
            }
        }
    }
    LEAVE();
}

bool incident_head(incident *out)
{
    if(!out)return false;
    ENTER();
    const incident *chosen=NULL;
    for(unsigned n=0;n<count;n++){
        incident *s=&journal[(head+INCIDENT_HISTORY-n)%INCIDENT_HISTORY];
        if(s->unread && (!chosen || priority(s->kind)>priority(chosen->kind)))chosen=s;
    }
    if(chosen)*out=*chosen;
    LEAVE();
    return chosen!=NULL;
}
bool incident_get(unsigned index,incident *out)
{
    if(!out)return false;
    ENTER();
    bool ok=index<count;
    if(ok)*out=journal[(head+INCIDENT_HISTORY-index)%INCIDENT_HISTORY];
    else if(index<INCIDENT_HISTORY && index-count<archived){*out=earlier[index-count];ok=true;}
    LEAVE();
    return ok;
}
void incident_read(uint32_t serial)
{
    ENTER();
    incident *s=by_id(serial);
    if(s)s->unread=false;
    LEAVE();
}
unsigned incident_count(void)
{
    ENTER();
    unsigned n=count+archived;
    LEAVE();
    return n>INCIDENT_HISTORY?INCIDENT_HISTORY:n;
}
void incident_archive(const incident *s){
    ENTER();
    if(archived<INCIDENT_HISTORY){
        incident *e=&earlier[archived++];
        *e=*s;e->serial=0;e->unread=false;e->archived=true;
    }
    LEAVE();
}

#ifdef ARCHIVE_TEST
void incident_reboot(void){
    head=count=archived=next_serial=0;
    memset(journal,0,sizeof journal);
    memset(earlier,0,sizeof earlier);
}
#endif
