// Standalone V7 boot diagnostic. No slot jump, write, erase or update command.
#include "loader.h"
#include "probe.h"
#include "spi_flash.h"
#include <string.h>
#include "at32f435_437_board.h"

extern void probe_connect(const probe_status *status);
extern bool probe_connected(void);

static probe_status report={.magic={'S','P','0','1'},.step=AUTH};
static void stage(enum probe_step step){
    report.step=step;
    probe_display(&report,probe_connected());
}

_Noreturn void probe_run(void){
    // Start the same read-only USB status path before bringing up the LCD.
    // If the panel stalls, the host can still localise the fault.
#ifdef BL2_ENTRY_B
    report.magic[2]='B';
#ifdef BL2_CLOCK_B
    report.magic[3]='2';
    report.reserved[1]=system_core_clock==288000000;
#endif
    report.reserved[0]=SCB->VTOR==SLOT_B+HEADER;
    wdt_counter_reload();
#endif
    probe_connect(&report);
    report.step=DISPLAY;
    panel_begin();
    stage(AUTH);
    unsigned status=app_uid_verify_check();
    report.code=status;
    report.auth=status?P_FAIL:P_OK;
    if(!status){
        stage(SPI);
        spi_flash_init();
        uint32_t id=spi_flash_read_id();
        report.id[0]=id>>16;
        report.id[1]=id>>8;
        report.id[2]=id;
        report.spi=g_spi_flash_ready?P_OK:P_FAIL;
        report.mib=g_spi_flash_size>>20;
        stage(JOURNAL);
        boot_state s;
        if(!state_load(&s))report.journal=P_FAIL;
        else report.journal=!s.sequence?P_EMPTY:s.slot?P_SLOT_B:P_SLOT_A;
        stage(IMAGE);
        // Factory installation of the small probe may have erased the old
        // A image. Check it only if present, and never execute it.
        if(memcmp(slot_data(0)+64,"SLV7BL2\1",8))report.image=P_ABSENT;
        else report.image=image_valid(0)?P_OK:P_FAIL;
    }
    stage(STOPPED);
    bool link=probe_connected();
    for(;;){
#ifdef BL2_ENTRY_B
        // Remain a read-only diagnostic until a normal power cycle. The
        // trial journal is untouched, so the next boot rolls back to A.
        wdt_counter_reload();
#endif
        if(link!=probe_connected()){
            link=probe_connected();
            probe_display(&report,link);
        }
        __WFI();
    }
}
