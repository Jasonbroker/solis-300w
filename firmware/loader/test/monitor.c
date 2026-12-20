#include <assert.h>
#include "monitor.h"

int main(void){
    receiver r={.state={.slot=1}};
    screen_view v=monitor(&r,false,0,0);
    assert(v.phase==WAIT_USB && !v.connected && v.seconds==30 && v.current==1);
    v=monitor(&r,true,29001,0);
    assert(v.phase==WAIT_IMAGE && v.seconds==1);
    receiver virgin={.manual=true,.first=true};
    v=monitor(&virgin,true,500000,500000);
    assert(v.phase==WAIT_IMAGE && v.first && !v.seconds);
    virgin.length=993940;virgin.offset=virgin.buffered=1024;
    v=monitor(&virgin,true,10,100);
    assert(v.phase==WRITING && !v.written_kib && !v.percent);
    assert(monitor(&virgin,true,30000,31000).phase==TIMED_OUT);
    r.length=993948;
    r.status=RECEIVING;
    r.offset=661*1024;
    v=monitor(&r,true,20,5200);
    assert(v.phase==WRITING && v.written_kib==661 && v.total_kib==971 &&
           v.percent==68 && v.speed_kib==127 && v.connected);
    assert(monitor(&r,true,2000,5400).phase==STALLED);
    assert(monitor(&r,false,10,5400).phase==STALLED);
    assert(monitor(&r,true,30000,35000).phase==TIMED_OUT);
    r.offset=971*1024;
    r.status=REJECTED;
    r.error=RX_VERIFY;
    v=monitor(&r,true,30000,0);
    assert(v.phase==BAD_SIGNATURE && v.percent==100 && v.written_kib==v.total_kib);
    r.error=RX_STORAGE;
    assert(monitor(&r,true,0,0).phase==BAD_WRITE);
    r.error=RX_JOURNAL;
    assert(monitor(&r,true,0,0).phase==BAD_RECORD);
    r.status=COMMITTED;
    assert(monitor(&r,true,0,0).phase==VERIFIED);
}
