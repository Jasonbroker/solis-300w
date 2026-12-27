/* Small front-panel controller. No storage, clocks, GPIO or USB dependencies. */
#include "input.h"
#include <limits.h>

void input_init(inputs *s,uint32_t now,bool key,unsigned why){
    *s=(inputs){.started=now,.target=NOWHERE,.inhibited=true,.reason=why};
    recovery_begin(&s->key,now,key);
}

void read_pb2(inputs *s,bool low){
    /* Observe only. No change of mux, direction, pull or boot configuration. */
    if(s->watch_pb2 && low!=s->pb2)s->pb2_edges++;
    s->pb2=low;
    s->watch_pb2=true;
}

static int hit(const inputs *s,int x,int y){
    if(x<16 || x>=464)return NOWHERE;
    if(s->view!=V_HOME)return y>=254 && y<311?BACK:NOWHERE;
    if(y<62 || y>=264 || (y-62)%70>=62)return NOWHERE;
    return (y-62)/70;
}

static void cancel(inputs *s){
    s->inhibited=true;
    s->samples=s->clean=0;
    s->target=NOWHERE;
}
static enum task page(inputs *s,unsigned next){
    bool reenumerate=(s->view==V_DISK)!=(next==V_DISK);
    s->view=next;
    cancel(s);
    return reenumerate?CHANGE_USB:DRAW;
}
static enum task clicked(inputs *s,unsigned target){
    s->taps++;
    if(target==BACK)return page(s,V_HOME);
    s->key.selected=target;
    /* Touch can highlight "start", but cannot confirm departure. */
    if(target==LEAVE)return DRAW;
    return page(s,target==DISK?V_DISK:V_LINK);
}

/* Call at a fixed 10-12 ms cadence, including a reliable code for read errors.
 * Count a tap only inside the same row with two samples and a clean release.
 * A physical key wins over a simultaneous finger. */
enum task input_step(inputs *s,uint32_t now,bool key,int contact,int x,int y){
    enum event ev=recovery_input(&s->key,now,key,false);
    if(ev!=STAY){
        cancel(s);
        if(ev==REPAINT){
            s->shorts++;
            if(s->view!=V_HOME){
                s->key.selected=(s->key.selected+OPTIONS-1)%OPTIONS;
                return page(s,V_HOME);
            }
            return DRAW;
        }
        s->holds++;
        if(s->view!=V_HOME)return page(s,V_HOME);
        if(ev==CHECK_APP){
            s->view=V_VERIFY;
            return TRY_BOOT;
        }
        return page(s,ev==OPEN_DISK?V_DISK:V_LINK);
    }
    if(contact==TOUCH_INVALID && s->bad_reads<UINT32_MAX)s->bad_reads++;
    if(key || !s->key.armed || s->key.stable || (contact!=TOUCH_UP && contact!=1)){
        cancel(s);
        return IDLE;
    }
    if(contact==TOUCH_UP){
        if(s->clean<2)s->clean++;
        if(s->clean<2)return IDLE;
        int target=s->target;
        bool valid=!s->inhibited && s->samples>=2 && target>=0;
        s->inhibited=false;
        s->target=NOWHERE;
        s->samples=0;
        return valid?clicked(s,(unsigned)target):IDLE;
    }
    s->clean=0;
    if(s->inhibited)return IDLE;
    int target=hit(s,x,y);
    if(target<0 || (s->samples && (target!=s->target ||
       x-s->px>24 || s->px-x>24 || y-s->py>24 || s->py-y>24))){
        cancel(s);
        return IDLE;
    }
    if(!s->samples){
        s->target=target;
        s->px=x;
        s->py=y;
    }
    if(s->samples<255)s->samples++;
    return IDLE;
}
