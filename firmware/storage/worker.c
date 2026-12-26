#include "worker.h"
#include <stdatomic.h>
#ifdef SOLIS_SERVICES
#include "xt30_counter.h"
#endif
#if defined(SOLIS_SERVICES) || defined(ARCHIVE_TEST)
#include "energy_log.h"
#include "incidents.h"
_Static_assert(sizeof(energy_frame)==FLOW_BYTES && sizeof(incident)==TRIP_BYTES,"SPI log ABI");
#endif
static _Atomic bool busy,flush;
static _Atomic unsigned visible;
static struct {
    bool begun,got_pack,finalized;
    unsigned traces,trips,flows;
    uint32_t last,round,serial,next;
} job;
#ifdef ARCHIVE_TEST
void worker_reboot(void){
    job=(__typeof__(job)){0};
    atomic_store(&visible,0);atomic_store(&busy,false);atomic_store(&flush,false);
}
#endif
enum store_state log_device_state(void){return atomic_load(&visible);}
bool log_device_busy(void){return atomic_load(&busy);}
void log_checkpoint(void){atomic_store(&flush,true);}

#if defined(SOLIS_SERVICES) || defined(ARCHIVE_TEST)
// Restore recent records in bounded batches, newest first. A reset during a
// live session is an explicitly incomplete session, never a made-up unplug.
static bool restore_events(void){
    static energy_frame f;
    if(journal_latest(TRIPS) && job.trips<TRIP_SLOTS){
        for(unsigned k=0;k<8 && job.trips<TRIP_SLOTS;k++){
            incident e;
            if(journal_back(TRIPS,job.trips++,&e,sizeof e))incident_archive(&e);
            if(incident_count()>=INCIDENT_HISTORY)job.trips=TRIP_SLOTS;
        }
        return false;
    }
    if(!job.finalized){
        // Closing a boot is idempotent even if power is lost before the next
        // live checkpoint. Never splice two uptime clocks or reuse an old
        // session as fresh evidence. Keep heartbeat traffic out of the log.
        enum stream_id newest=journal_latest(LIVE_SAMPLES)>journal_latest(FLOWS)?LIVE_SAMPLES:FLOWS;
        if(journal_latest(newest)){
            if(!journal_back(newest,0,&f,sizeof f)){
                // A valid header with an unknown payload layout is foreign.
                // Do not retry it forever or reclaim its sector.
                atomic_store(&visible,STORE_OCCUPIED);
                return false;
            }
            if(f.generation!=UINT32_MAX){
                f.generation=UINT32_MAX;
                // Completed events already have their own FLOWS record.
                f.closed=(energy_event){0};
                if(!journal_append(FLOWS,&f,sizeof f))return false;
            }
        }
        job.finalized=true;
    }
    if(journal_latest(FLOWS) && job.flows<FLOW_SLOTS){
        for(unsigned k=0;k<12 && job.flows<FLOW_SLOTS;k++){
            unsigned n=job.flows++;
            if(!journal_back(FLOWS,n,&f,sizeof f))continue;
            bool changed=f.pack.source && (!job.got_pack || f.round!=job.round);
            energy_restore(&f,n==0,changed);
            if(changed){job.round=f.round;job.got_pack=true;}
        }
        return false;
    }
    return true;
}
static bool save_incident(uint32_t now,bool urgent){
    incident a;
    // Wait for the one-shot evidence reads (PF flags, request, SW trip).
    for(unsigned i=incident_count();i>0;i--){
        if(!incident_get(i-1,&a) || a.archived || a.serial<=job.serial ||
           (!urgent && (now-a.when<1800 || now-a.when>0x7fffffffu)))continue;
        if(journal_append(TRIPS,&a,sizeof a))job.serial=a.serial;
        return true;
    }
    return false;
}
static void save_energy(uint32_t now,bool urgent){
    static energy_frame f;
    if(!urgent && job.next && (int32_t)(now-job.next)<0)return;
    job.next=now+400;
    bool changed=energy_packet(&f,now);
    if(!changed){
        if(!urgent)return;
        bool active=f.pack.source!=0;
        for(unsigned i=0;i<4;i++)if(f.open[i].port!=255)active=true;
        if(!active)return;
    }
    enum stream_id where=(f.closed.end || (f.pack.flags&E_SETTLED))?FLOWS:LIVE_SAMPLES;
    if(journal_append(where,&f,sizeof f)){
        energy_committed(&f,now);
        if(urgent && where==FLOWS)log_checkpoint();
    }
}
#endif

void log_worker(uint32_t now){
    enum store_state state=log_device_state();
    if(state>=STORE_OCCUPIED || (state==STORE_READY && now-job.last<100 && !atomic_load(&flush)))return;
    job.last=now;
    atomic_store(&busy,true);
    if(!job.begun){
        job.begun=true;
#if defined(SOLIS_SERVICES) && !defined(SOLIS_DEV_SLOT)
        // The original layout keeps the legacy counter in RAM, independent
        // of whether the external archive is available.
        xt_counter_poll(now);
#endif
#ifdef SOLIS_DEV_SLOT
        journal_start(true);
#else
        journal_start(false);
#endif
    }
    if(journal_scan()!=STORE_READY)goto done;
#ifdef SOLIS_SERVICES
    xt_counter_poll(now);
#endif
    if(job.traces<4){
        unsigned k=job.traces++;
        bool choose=true;
        for(unsigned j=0;j<4;j++)if(journal_latest(TRACE0+j)>journal_latest(TRACE0+k))choose=false;
        if(journal_latest(TRACE0+k))chart_read_slot(k,choose);
        goto done;
    }
#if defined(SOLIS_SERVICES) || defined(ARCHIVE_TEST)
    if(state==STORE_SCAN && !restore_events())goto done;
#endif
    atomic_store(&visible,STORE_READY);
    if(chart_write_pending())goto done;
#if defined(SOLIS_SERVICES) || defined(ARCHIVE_TEST)
    bool urgent=atomic_exchange(&flush,false);
    if(!save_incident(now,urgent))save_energy(now,urgent);
    else if(urgent)log_checkpoint();
#else
    atomic_store(&flush,false);
#endif
done:
    if(journal_state()>=STORE_OCCUPIED || log_device_state()>=STORE_OCCUPIED){
#if defined(SOLIS_SERVICES) && defined(SOLIS_DEV_SLOT)
        xt_counter_storage_failed();
#endif
        if(journal_state()>=STORE_OCCUPIED)atomic_store(&visible,journal_state());
    }
    atomic_store(&busy,false);
}
