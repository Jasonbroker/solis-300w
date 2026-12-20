#include "monitor.h"

screen_view monitor(const receiver *r, bool connected, uint32_t idle_ms, uint32_t elapsed_ms){
    screen_view v={.connected=connected,.current=r->state.slot,.first=r->first};
    // Do not count unverified, buffered frames or padding as durable bytes.
    unsigned bytes=r->offset-r->buffered;
    if(bytes>r->length)bytes=r->length;
    v.written_kib=(bytes+1023)/1024;
    v.total_kib=(r->length+1023)/1024;
    if(r->length)v.percent=bytes*100/r->length;
    if(r->status==COMMITTED)v.phase=VERIFIED;
    else if(r->status==REJECTED){
        switch(r->error){
            case RX_HEADER: v.phase=BAD_IMAGE;break;
            case RX_STORAGE: v.phase=BAD_WRITE;break;
            case RX_VERIFY: v.phase=BAD_SIGNATURE;break;
            case RX_JOURNAL: v.phase=BAD_RECORD;break;
            default: v.phase=BAD_PACKET;break;
        }
    }else if(r->manual && !r->offset)v.phase=connected?WAIT_IMAGE:WAIT_USB;
    else if(idle_ms>=USB_TIMEOUT_MS)v.phase=TIMED_OUT;
    else if(!r->offset || !connected || idle_ms>=2000){
        v.phase=r->offset?STALLED:connected?WAIT_IMAGE:WAIT_USB;
        v.seconds=(USB_TIMEOUT_MS-idle_ms+999)/1000;
    }else{
        v.phase=WRITING;
        if(elapsed_ms)v.speed_kib=bytes*1000/elapsed_ms/1024;
    }
    return v;
}
