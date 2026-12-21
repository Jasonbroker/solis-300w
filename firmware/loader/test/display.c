// Desktop LCD sink for the actual RGB565 renderer.
#include <string.h>
#include <assert.h>
#include "screen.h"
static uint16_t lcd[320][480];
static unsigned lit, coverage, updates;
void panel_begin(void){}
void panel_light(void){ assert(coverage==320);lit++; }
void panel_send(unsigned y,unsigned rows,uint16_t *pixels){
    assert(rows<=96 && y+rows<=320);
    if(!lit){ assert(y==coverage);coverage+=rows; }
    memcpy(lcd[y],pixels,rows*480*2);
    updates++;
}
const uint16_t *capture(unsigned p,unsigned link,unsigned current,unsigned pct,
                        unsigned done,unsigned total,unsigned rate,unsigned sec){
    screen_view view={p,link,current,pct,done,total,rate,sec,current==2,current==3};
    if(view.first)view.current=0;
    if(view.rewrite)view.current=1;
    screen_render(view);
    unsigned writes=updates;
    screen_render(view);
    assert(lit==1 && writes==updates);
    return &lcd[0][0];
}

#ifdef BL2_PROBE
#include "probe.h"
const uint16_t *probe_frame(unsigned connected,unsigned step,unsigned image){
    probe_status p={.step=step,.auth=P_OK,.spi=P_OK,.journal=P_EMPTY,.image=image,.mib=8};
    probe_display(&p,connected);
    return &lcd[0][0];
}
#endif

const uint16_t *splash_snapshot(unsigned ms,unsigned hold){
    if(!ms)memset(lcd,0,sizeof lcd);
    splash_frame(ms,hold);
    return &lcd[0][0];
}
