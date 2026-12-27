#include <stdint.h>
#include <string.h>
#include <assert.h>
#include "solis.h"
#ifdef SOLIS_PANEL
#include "language.h"
#endif
#include "bq_view.h"
#include "BQ40Z80.h"
#include "sys_config.h"
#include "screen_C_ui.h"
#include "gui_guider.h"

uint16_t soc_get_full_capacity_mah(void){return 9600;}
uint16_t soc_get_ina226_voltage_mv(void){return 23640;}
static uint8_t command;
static int queries, fault, malformed;
static bool match_dashboard;
static uint16_t charging;
uint8_t I2C2_WriteBytes(uint8_t addr,uint8_t reg,uint8_t *v,uint8_t len){
    assert(addr==0x16&&reg==0&&len==2&&v[1]==0);
    command=v[0];return 0;
}
static void put(uint8_t*p,unsigned v){p[0]=v;p[1]=v>>8;}
uint8_t I2C2_ReadBytes(uint8_t addr,uint8_t reg,uint8_t *v,uint8_t len){
    queries++;
    assert(addr==0x16&&len<=34);
    memset(v,0,len);
    if(reg!=0x44){
        assert(len==3&&(reg==0x18||reg==0x0c));
        put(v,reg==0x18?10000:3);
        uint8_t bytes[]={0x16,reg,0x17,v[0],v[1]},crc=0;
        for(int i=0;i<5;i++){
            crc^=bytes[i];
            for(int b=0;b<8;b++)crc=(crc<<1)^((crc&128)?7:0);
        }
        v[2]=crc;return 0;
    }
    v[0]=len-1;v[1]=command;
    uint8_t *p=v+3;
    switch(command){
    case 0x51:put(p,fault);put(p+2,(unsigned)fault>>16);break;
    case 0x50:case 0x52:case 0x53:break;
    case 0x55:put(p,charging);break;
    case 0x57:p[0]=32;break;
    case 0x72:assert(len>=17);put(p,3057);put(p+10,3045);put(p+12,3079);break;
    case 0x76:assert(len>=15);v[0]=32;put(p,185);put(p+4,120);break;
    case 0x60:assert(len>=33);put(p+28,76);
        for(int i=0;i<6;i++){put(p+i*2,4210);put(p+i*2+14,3160);}break;
    case 0x61:assert(len>=27);v[0]=27;put(p,4800);put(p+2,-12600);
        p[8]=47;p[9]=6;p[11]=46;p[13]=59;p[18]=9;p[19]=3;p[20]=6;break;
    case 0x63:assert(len>=25);v[0]=34;put(p+4,2);put(p+8,3);put(p+16,1);put(p+20,5);break;
    case 0x64:assert(len>=13);v[0]=34;put(p+8,1);break;
    default:assert(0);
    }
    if(malformed)v[0]=2;
    return 0;
}
static void advance(void){
    for(int i=0;i<35;i++){
        int before=queries;
        bq_view_operation(fault?4|(1<<13):match_dashboard?6:6|(1u<<28));
        bq_view_poll(true,i%2==1);
        assert(queries-before<=i%2);
    }
    lv_tick_inc(350);lv_timer_handler();
}
static void hit(int x,int y){
    lv_obj_update_layout(lv_scr_act());
    lv_obj_t*o=lv_indev_search_obj(lv_scr_act(),&(lv_point_t){x,y});
    assert(o);lv_event_send(o,LV_EVENT_CLICKED,NULL);
}
static bool shown(lv_obj_t *o,const char *text){
    if(lv_obj_has_flag(o,LV_OBJ_FLAG_HIDDEN))return false;
    if(lv_obj_check_type(o,&lv_label_class)&&strstr(lv_label_get_text(o),text))return true;
    for(unsigned i=0;i<lv_obj_get_child_cnt(o);i++)
        if(shown(lv_obj_get_child(o,i),text))return true;
    return false;
}
static void check_flow(int cells){
    // A late inhibit must not hide an ongoing charge or discharge.
    bool out=cells==3;
    if(out){
        solis_soc(86);
        for(int i=0;i<3;i++)solis_home_cells(-1800);
        lv_tick_inc(26*60000);
        solis_soc(78);
    }
    solis_live(out?-21.3f:53.2f,true,true,out?251:68,96,
        (int[]){385,371,462,440,408,437},(int[]){41,51,39},true);
    solis_home_cells(out?-1800:2250);
    advance();
    lv_obj_t *root=lv_scr_act();
    assert(shown(root,out?"放电中":"充电中")&&!shown(root,"禁止启动充电"));
    charging=1u<<12;
    advance();
    assert(shown(root,out?"放电中":"充电中")&&shown(root,"禁止启动充电"));
    assert(shown(root,out?"已放":"已充")&&shown(root,out?"预计可用":"预计还需"));
    assert(shown(root,out?"1.80A":"2.25A")&&shown(root,"起始")&&shown(root,"当前"));
    assert(shown(root,"充电开关 导通")&&shown(root,"放电开关 导通"));
    snap(out?"battery-discharge-limit":"battery-charge-limit");
    if(out){
        solis_home_cells(0);
        advance();
        assert(shown(root,"静置")&&shown(root,"禁止启动充电")&&!shown(root,"预计可用"));
        solis_home_cells(-1800);
    }
    charging=0;
    advance();
    assert(!shown(root,"禁止启动充电")&&shown(root,out?"放电中":"充电中"));
}
void check_battery_pages(void){
    bq_view_data d;
    int before=queries;
    bq_view_poll(true,true);assert(before==queries);
#ifdef SOLIS_PANEL
    if(meter_style()){
        // Reproduce the same 20-minute charging session as the flow and
        // battery pages in the interactive guide. Stress fixtures follow.
        match_dashboard=true;
        int mv[]={3940,3942,3941,3938,3940,3939};
        for(int i=0;i<6;i++)g_bq_cell_mv[i]=mv[i];
        lv_label_set_text(g_scui.cap_val[5],"23.64V");
        solis_soc(76);
        for(int i=0;i<3;i++)solis_home_cells(0);
        for(int i=0;i<3;i++)solis_home_cells(568);
        lv_tick_inc(20*60000);solis_soc(78);
        solis_live(13.4f,true,true,68,98,
            (int[]){385,371,462,440,408,437},(int[]){41,51,39},true);
        solis_home_cells(568);
        hit(51,68);advance();
        assert(shown(lv_scr_act(),"0.57A") && shown(lv_scr_act(),"未均衡"));
        snap("meter-live-pack");
        hit(70,191);advance();snap("meter-live-cells");
        hit(22,20);hit(22,20);
        assert(lv_scr_act()==guider_ui.screen_C);
        match_dashboard=false;
    }
#endif
    for(int n=3;n<=6;n+=3){
        int cells[]={3948,3930,3942,3937,3941,3942};
        for(int i=0;i<6;i++)g_bq_cell_mv[i]=i<n?cells[i]:-1;
        lv_label_set_text(g_scui.cap_val[5],n==3?"11.82V":"23.64V");
        lv_label_set_text(g_scui.cap_val[3],"96%");
        lv_label_set_text(g_scui.cap_val[2],"126");
        solis_soc(65);
        for(int i=0;i<3;i++)solis_home_cells(0);
        for(int i=0;i<3;i++)solis_home_cells(2250);
        lv_tick_inc(34*60000);
        solis_soc(78);
        solis_home_cells(2250);
        snap(n==3?"home3":"home6");
        hit(60,45);assert(lv_scr_act()!=guider_ui.screen_C);
        advance();bq_view_copy(&d);assert(d.temperature[0]==3045 && d.temperature[1]==3079);
        snap(n==3?"battery3":"battery6");
        check_flow(n);
        g_bq_cell_mv[n-1]=-1;advance();
        snap(n==3?"missing3":"missing6");
        g_bq_cell_mv[n-1]=cells[n-1];
        hit(70,191);advance();bq_view_copy(&d);assert(d.spread==76&&d.balance_s[0]==185&&d.hours2[2]==6);
        snap(n==3?"cells3":"cells6");
        hit(13,14);hit(390,20);advance();bq_view_copy(&d);
        assert(d.design_mah==10000 && d.peak_ma[1]==12600&&d.error_pct==3);snap("archive");
        hit(138,245);fault=16;advance();bq_view_copy(&d);assert(d.events[1]==2&&d.events[4]==5&&d.events[7]==1);snap("fault");
#ifdef SOLIS_PANEL
        hit(384,18);
        assert(shown(lv_scr_act(),"异常记录"));
        hit(18,19);
        assert(!shown(lv_scr_act(),"异常记录"));
#endif
        hit(20,20);hit(20,20);snap("trip");
        assert(shown(lv_scr_act(),"放电过流保护")&&shown(lv_scr_act(),"OCD1"));
        assert(shown(lv_scr_act(),n==3?"放电中":"充电中"));
        fault=4;advance();assert(shown(lv_scr_act(),"OCC1"));
        fault=0;advance();assert(shown(lv_scr_act(),"上次保护  OCC1"));
        hit(444,125);advance();assert(shown(lv_scr_act(),"上次 充电过流保护 OCC1"));
        snap("last-charge-trip");
        hit(20,20);
        malformed=1;advance();advance();advance();bq_view_copy(&d);
        assert(!(d.valid&BQ_BIT(TEMP)));malformed=0;
        hit(20,20);assert(lv_scr_act()==guider_ui.screen_C);
        bq_view_poll(false,false);bq_view_copy(&d);assert(!d.last_safety);
    }
    bq_view_copy(&d);assert(!d.valid);
#ifdef SOLIS_PANEL
    if(meter_style())for(int i=0;i<2;i++){
        language_set(i?LANG_ZH_TW:LANG_EN);
        hit(53,43);advance();
        snap(i?"battery-tw":"battery-en");
        hit(72,187);advance();snap(i?"cells-tw":"cells-en");
        hit(22,16);hit(385,14);advance();snap(i?"archive-tw":"archive-en");
        hit(135,244);fault=1u<<25;advance();
        assert(shown(lv_scr_act(),"PCHGC"));
        snap(i?"protect-tw":"protect-en");
        fault=0;advance();
        snap(i?"cleared-tw":"cleared-en");
        hit(16,19);hit(16,19);hit(16,19);
        assert(lv_scr_act()==guider_ui.screen_C);
        bq_view_poll(false,false);
        language_set(LANG_ZH);
    }
#endif
}
