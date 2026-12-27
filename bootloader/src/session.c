/* A KEY0 entry is sticky for the entire session, switches of USB class
 * included. No remote command can start the application from recovery. */
#include "route.h"
#include "unified.h"
#include "screen.h"
#include "at32f435_437_board.h"
#include "spi_flash.h"
#include "usb_conf.h"

uint32_t observed_reset;
bool u_primary;
static uint32_t trace[15];

void u_capture(void){
    volatile uint32_t *note=(volatile uint32_t *)U_NOTE;
    for(unsigned i=0;i<15;i++)trace[i]=note[i];
    note[0]=0;
    u_primary=trace[0]==U_MARK && trace[1]==0x080003b1u && trace[2]==0x2001d6e0u &&
        trace[3]==U_STAGE && trace[6]==1 && trace[7]==0x080003adu &&
        trace[8]==*(volatile uint32_t *)0x08001c34u && trace[9]==0x2005fff8u &&
        trace[10]==U_BASE+0x211u && trace[11]==1 && trace[13]==U_TAG && trace[14]==U_BASE;
}
void u_handoff(void){
    /* Publish fresh handoff evidence in reserved SRAM. Never use it as authorization. */
    volatile uint32_t *note=(volatile uint32_t *)U_NOTE;
    if(u_primary){
        for(unsigned i=1;i<15;i++)note[i]=trace[i];
        note[0]=U_MARK^0x80000000u;
    }else note[0]=0;
    __DSB();
}
static bool held(void){return gpio_input_data_bit_read(GPIOA,GPIO_PINS_10)==RESET;}
static unsigned verify_exit(void){
    if(app_uid_verify_check())return AUTH_DENIED;
    wdt_counter_reload();
    spi_flash_init();
    boot_state s;
    if(!state_load(&s) || !s.sequence || s.slot>1)return STORAGE_FAULT;
    if(!k2_can_exit(&s))return NO_BOOT;
    return 0;
}
static void rearm(inputs *s,uint32_t now,bool key){
    unsigned selected=s->key.selected;
    recovery_begin(&s->key,now,key);
    s->key.selected=selected;
    s->inhibited=true;
    s->samples=s->clean=0;
    s->target=NOWHERE;
}
static void change_page(inputs *s,unsigned old,bool key){
    bool replug=(old==V_DISK)!=(s->view==V_DISK);
    if(replug)menu_usb_stop();
    bool ready=false;
    if(old==V_LINK)k2_link_close();
    if(old==V_DISK)u_disk_leave();
    if(s->view==V_LINK){
        ready=k2_link_open();
        if(!s->probe)s->probe=ready?ACTIVE:NO_TEST;
    }else if(s->probe==ACTIVE)s->probe=NO_TEST;
    if(s->view==V_DISK && !u_disk_enter()){
        s->view=V_BLOCKED;s->reason=STORAGE_FAULT;
    }
    rearm(s,boot_ms(),key);
    k2_set_page(s->view,ready);
    menu_snapshot(s,boot_ms(),observed_reset,key);
    if(replug)menu_usb_start(s->view==V_DISK);
}
static void conclude(inputs *s,unsigned result,bool disk){
    if(disk)u_disk_leave();
    s->probe=result==ROUTE_OK?TEST_OK:result==ROUTE_FAIL?TEST_BAD:NO_TEST;
    s->view=result==ROUTE_FAIL?V_BLOCKED:V_HOME;
    s->key.selected=result==ROUTE_IDLE?DISK:LEAVE;
    rearm(s,boot_ms(),held());
    k2_set_page(s->view,false);
    menu_snapshot(s,boot_ms(),observed_reset,held());
    if(result==ROUTE_OK && u_auto_exit()){
        /* Keep the final EP0 frame acknowledgement readable until the host
         * sees it. A new physical hold can still veto the automatic trial. */
        screen_render((screen_view){.phase=VERIFIED,.connected=!disk,.current=1,.percent=100,.rewrite=true});
        uint32_t now=boot_ms();
        while(boot_ms()-now<2100){
            if(held())u_lock();
            wdt_counter_reload();__WFI();
        }
        if(u_auto_exit() && !verify_exit() && !held()){
            if(!disk)menu_usb_stop();
            NVIC_SystemReset();
        }
    }
    if(disk)menu_usb_start(false);
    board_draw(s,menu_usb_ready());
}
void menu_run(unsigned why){
    inputs s;
    input_init(&s,boot_ms(),held(),why);
    k2_enter_menu(why);
    if(why!=FROM_APP_HOME && why!=FROM_APP_DISK)u_lock();
    if(why==FROM_APP_DISK){
        if(u_disk_enter())s.view=V_DISK;
        else{s.view=V_BLOCKED;s.reason=STORAGE_FAULT;}
        k2_set_page(s.view,false);
    }
    menu_snapshot(&s,boot_ms(),observed_reset,held());
    board_draw(&s,false);
    touch_start();
    menu_usb_start(s.view==V_DISK);
    uint32_t last=boot_ms()-12;
    bool connected=false;
    uint32_t blocked_at=last;
    for(;;){
        wdt_counter_reload();
        uint32_t now=boot_ms();
        if(held())u_lock();
        if(s.view==V_DISK){
            u_pump();
            if(u_settled()){
                menu_usb_stop();
                s.view=V_VERIFY;
                s.probe=ACTIVE;
                board_draw(&s,false);
                conclude(&s,u_disk_finish(),true);
                continue;
            }
            if(u_bus_busy()){
                /* A stalled host cannot strand a physical user. Cancelling
                 * never commits buffered data, even on an incomplete CBW. */
                if(!held())blocked_at=now;
                else if(s.key.armed && now-blocked_at>1600u){
                    menu_usb_stop();
                    u_bus_reset();
                    u_close();
                    conclude(&s,ROUTE_IDLE,true);
                }
                continue;
            }
            blocked_at=now;
        }
        if(k2_waiting()){
            unsigned result=k2_step(now);
            if(result==ROUTE_BUSY)continue;
            if(result==ROUTE_OK || result==ROUTE_FAIL){
                conclude(&s,result,false);
                continue;
            }
        }
        if((uint32_t)(now-last)<12){__WFI();continue;}
        last=now;
        int x=0,y=0;
        int contact=touch_read(&x,&y);
        bool key=held();
        if(key || contact==1)u_lock();
        bool local=key || s.key.raw || s.key.stable || !s.key.armed ||
                   contact==1 || s.samples!=0;
        k2_key_gate(local);
        if(k2_waiting())continue;
        read_pb2(&s,gpio_input_data_bit_read(GPIOB,GPIO_PINS_2)==RESET);
        unsigned old=s.view;
        enum task event=input_step(&s,now,key,contact,x,y);
        unsigned remote=k2_take(local || event!=IDLE);
        if(remote<=V_LINK){
            s.view=remote;
            if(remote!=V_HOME)s.key.selected=remote==V_DISK?DISK:DIRECT;
            event=DRAW;
        }
        if(event==TRY_BOOT){
            board_draw(&s,connected);
            unsigned error=verify_exit();
            if(!error && !held()){
                menu_usb_stop();
                NVIC_SystemReset();
                for(;;){}
            }
            s.view=V_BLOCKED;
            s.reason=error?error:NO_BOOT;
        }
        if(old==V_DISK && s.view!=old){
            /* Do not let an in-flight command turn a cancel into an install. */
            __disable_irq();
            bool leave=u_can_leave();
            if(leave)NVIC_DisableIRQ(OTG_IRQ);
            __enable_irq();
            if(!leave){
                s.view=old;
                rearm(&s,boot_ms(),key);
                k2_set_page(V_DISK,false);
                continue;
            }
        }
        if(old!=s.view)change_page(&s,old,key);
        bool link=menu_usb_ready();
        menu_snapshot(&s,boot_ms(),observed_reset,key);
        if(event!=IDLE || connected!=link){
            connected=link;
            board_draw(&s,link);
        }
    }
}
