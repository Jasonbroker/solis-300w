// Host interleavings for the GUI -> USB-task boot journal handoff.
#include <assert.h>
#include "boot_check.h"

static boot_job work;
static uint32_t ticks, scans, commits, costs;
static bool succeed;

uint32_t gui_clock(void){return ticks;}
void boot_cost(bool scan,uint32_t cycles){
    assert(boot_busy(&work));
    assert(cycles==(scan?100:70000));
    costs++;
}

bool developer_storage_ready(void){
    assert(boot_busy(&work));
    ticks+=100;
    return ++scans>1;
}

bool developer_confirm(void){
    assert(boot_busy(&work));
    commits++;
    // Preemption cannot publish readiness or queue another confirmation.
    for(unsigned i=0;i<12;i++){
        ticks+=5000;
        assert(!boot_poll(&work,5100+i,5000));
        assert(boot_busy(&work));
    }
    ticks+=10000;
    return succeed;
}

static void test(bool ok){
    succeed=ok;
    ticks=scans=commits=costs=0;
    atomic_store(&work,BOOT_IDLE);
    boot_run(&work);
    assert(!boot_busy(&work) && !scans);
    for(int i=0;i<2;i++){
        assert(!boot_poll(&work,4000,3999));
        assert(boot_busy(&work));
        boot_run(&work);
        assert(!boot_busy(&work));
    }
    assert(scans==2);
    assert(!boot_poll(&work,4999,4998));
    assert(!boot_poll(&work,5000,0));
    assert(!boot_poll(&work,5000,4000));
    assert(!boot_busy(&work));
    assert(!boot_poll(&work,5000,4001));
    assert(boot_busy(&work));
    for(int i=0;i<5;i++){
        boot_run(&work);
        assert(boot_poll(&work,5500,5400)==ok);
        assert(!boot_busy(&work));
    }
    assert(commits==1 && costs==3);
}

int main(void){
    test(true);
    test(false);
}
