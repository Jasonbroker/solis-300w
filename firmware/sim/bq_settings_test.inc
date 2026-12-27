// Compiled into bq_config_ui.c only by sim.py.
#include <assert.h>
extern int sim_bq_state,sim_bq_writes,sim_written_id;
extern float sim_cfg[],sim_written_value;
extern uint8_t sim_write_seq,sim_open_seq,sim_live_seq;
extern bool sim_reject;
static void tap(int x,int y){
    lv_obj_update_layout(lv_scr_act());
    lv_point_t point={x,y};
    lv_obj_t *o=lv_indev_search_obj(lv_scr_act(),&point);
    assert(o);
    lv_event_send(o,LV_EVENT_CLICKED,NULL);
}
static void enter_number(const char *s){
    for(;*s;s++){
        int i=*s=='.'?9:*s=='0'?10:*s-'1';
        tap(260+(i%3)*85,78+(i/3)*66);
    }
}
static void entry(group_t g){
    assert(ui.view==MENU);
    tap(209+(g%2)*170,143+(g/2)*68);
    assert(ui.view==LIST && ui.group==g);
}
static void cfg_data(void){
    for(int i=0;i<NONE;i++)sim_cfg[i]=1;
#define V(id,v) sim_cfg[P(id)]=(v)
    V(DESIGN_CAP,10000); V(DESIGN_VOLT,11100); V(DESIGN_CWH,11100); V(QMAX,9830);
    V(CELL_CNT,3); V(TERM_VOLT,9000); V(CHG_VOLT,4200); V(REQ_ALL,3000); V(REQ_PRE,300);
    V(STD_L_LOW,3000);V(STD_L_MED,3500);V(STD_L_HIGH,3200);
    V(STD_H_LOW,3100);V(STD_H_MED,3600);V(STD_H_HIGH,3300);
    V(REQ_LOW,3200);V(REQ_MED,3800);V(REQ_HIGH,3000);
    V(CHGC_THR,500);V(CHGC_DLY,2);V(CHGC_REC,100);V(CHGC_RD,5);
    V(COV,4250); V(COV_REC,4100); V(CUV,2800); V(CUV_REC,3050); V(OC_THR,200);
    V(OTC,55); V(OTD,65); V(OTF,85); V(OTC_REC,50); V(OTD_REC,60); V(OTF_REC,75);
    V(OCC1,5500); V(OCC2,7500); V(OCD1,-8000); V(OCD2,-10000);
    V(SCC_MV,44.4f); V(SCD1_MV,55.5f); V(SCD2_MV,66.65f);
    V(SCC_US,122); V(SCD1_US,122); V(SCD2_US,92); V(SCD_REC,5);
    V(CAL_CURRENT,1280); V(CAL_CELLV,3780); V(CAL_PACKV,11340);
    V(CC_GAIN,1.0125f); V(CAP_GAIN,302000); V(CC_OFFSET,-10); V(BOARD_OFFSET,0);
    V(BAL_CFG,0xc3); V(BAL_INTV,300); V(BAL_RSOC,40); V(BAL_DELTA,15); V(T3_TEMP,45);
#undef V
}
static void write_test(int n){
    if(ui.view==MENU)entry(PACK);
    tap(99,90);
    assert(ui.view==EDIT);
    enter_number("12500");
    tap(100,281);assert(ui.view==REVIEW);
    tap(356,284);
    assert(sim_bq_writes==n+1);
}
static void failures(void){
    int n=sim_bq_writes;
    sim_reject=true;
    write_test(n++);
    assert(ui.result==REJECTED);back(NULL);
    sim_reject=false;
    write_test(n++);
    sim_bq_state=BQCFG_ST_WR_FAIL;sim_write_seq++;poll(NULL);
    assert(ui.result==FAILED && !available());back(NULL);
    sim_open_seq++;sim_bq_state=BQCFG_ST_READY;poll(NULL);
    write_test(n++);
    sim_write_seq++;sim_open_seq++;poll(NULL);
    assert(ui.result==MISMATCH);snap("bq-mismatch");back(NULL);
    write_test(n++);
    ui.start-=31000;poll(NULL);assert(ui.result==TIMEOUT);back(NULL);
    sim_open_seq++;poll(NULL);
    write_test(n++);
    g_bq_detect_req=2;poll(NULL);
    assert(ui.result==LOST && !available());
    g_bq_detect_req=0;poll(NULL);back(NULL);
    assert(ui.view==MENU && !available());
    sim_open_seq++;poll(NULL);
    assert(available() && sim_bq_writes==n);
    entry(PACK);tap(110,83);enter_number("14400");tap(94,285);
    sim_open_seq++;tap(356,284);
    assert(ui.result==STALE && sim_bq_writes==n);poll(NULL);back(NULL);
    if(ui.view==LIST)back(NULL);
    assert(ui.view==MENU);
}
// Traverse each actual field button once per language, not just the happy
// path. Includes disabled controls, recovered pages and the ninth request.
static void all_fields(void){
    int before=sim_bq_writes;
    for(int lang=0;lang<3;lang++){
        language_set(((language_t[]){LANG_EN,LANG_ZH_TW,LANG_ZH})[lang]);
        render(MENU);
        int seen[NONE]={0};
        for(int g=0;g<GROUPS;g++){
            entry(g);
            int tabs=g==PROTECTION?4:g==CAL||g==BALANCE?2:1;
            for(int t=0;t<tabs;t++){
                if(tabs>1)tap(10+(464/tabs)*t+42,70);
                int subs=g==PROTECTION&&t==CURRENT?4:1;
                for(int sub=0;sub<subs;sub++){
                    if(subs>1)tap(45+116*sub,112);
                    poll(NULL);
#ifdef SOLIS_PANEL
                    unsigned children=lv_obj_get_child_cnt(ui.screen);
                    tap(337,24);
                    assert(lv_obj_get_child_cnt(ui.screen)==children+1);
                    if(lang==2 && g==PROTECTION && t==CURRENT && sub==2)snap("bq-current-guide");
                    tap(22,23);
                    assert(lv_obj_get_child_cnt(ui.screen)==children && ui.view==LIST);
                    if(g==REQUEST){tap(240,281);tap(20,23);assert(ui.view==LIST);}
#endif
                    int count=lv_obj_get_child_cnt(ui.screen);
                    for(int k=0;k<count;k++){
                        lv_obj_t *o=lv_obj_get_child(ui.screen,k);
                        void *d=lv_obj_get_event_user_data(o,open_field);
                        if(!d)continue;
                        int p=(intptr_t)d-1;
                        assert(p>=0&&p<NONE && fields[p].unit && !seen[p]++);
                        if(p==P(BAL_SLPT)){assert(!lv_obj_has_flag(o,LV_OBJ_FLAG_CLICKABLE));continue;}
                        lv_event_send(o,LV_EVENT_CLICKED,NULL);
                        assert(ui.view==EDIT && ui.p==p && !modified());
                        lv_obj_update_layout(ui.screen);
                        for(int z=0;z<lv_obj_get_child_cnt(ui.screen);z++){
                            lv_obj_t *child=lv_obj_get_child(ui.screen,z);
                            assert(lv_obj_get_x(child)>=0 && lv_obj_get_x(child)+lv_obj_get_width(child)<=480);
                        }
                        back(NULL);
                        assert(ui.view==LIST && ui.group==g);
                    }
                }
            }
            back(NULL);
        }
        int n=0;
        for(int p=0;p<NONE;p++){assert(seen[p]==!!fields[p].unit);n+=seen[p];}
        assert(n==68 && sim_bq_writes==before);
    }
    sim_cfg[P(SCALE)]=10;
    entry(PACK);tap(104,87);
    enter_number("23001");assert(!modified());
    tap(431,280);enter_number("0");assert(modified());
    back(NULL);back(NULL);
    sim_cfg[P(SCALE)]=1;
    sim_cfg[P(SCD1_MV)]=111.1f;sim_cfg[P(SCD2_MV)]=133.3f;
    make_choices(P(SCD1_MV));assert(choice_count==8 && same(choices[7],200));
    sim_cfg[P(SCD1_MV)]=sim_cfg[P(SCD2_MV)]=44.4f;
    make_choices(P(SCD1_MV));assert(ambiguous&&choice_count==1);
    cfg_data();
}
void check_bq(void){
    assert(lv_scr_act()==ui.settings);
    int before=sim_bq_writes;
    cfg_data();
    snap("bq");
    lv_obj_t *link=lv_obj_get_child(lv_obj_get_child(ui.pane,0),-1);
    assert(lv_obj_check_type(link,&lv_switch_class) && lv_obj_has_state(link,LV_STATE_CHECKED));
    assert(lv_obj_get_style_bg_color(link,LV_PART_MAIN).full==sol(ACTION).full);
    assert(lv_obj_get_style_bg_color(link,LV_PART_INDICATOR).full==sol(ACTION).full);
    lv_obj_clear_state(link,LV_STATE_CHECKED);
    assert(lv_obj_get_style_bg_color(link,LV_PART_MAIN).full==sol(LINE).full);
    lv_obj_add_state(link,LV_STATE_CHECKED);
    if(meter_style()){
        entry(REQUEST);snap("bq-readonly");tap(199,281);
        assert(ui.view==PASSWORD);tap(23,22);assert(ui.view==MENU);
    }
    tap(410,BMS_LINK?110:84);assert(ui.view==PASSWORD);
    snap("unlock");tap(260,78);assert(!strcmp(lv_label_get_text(ui.number),"*"));
    tap(25,24);assert(!*ui.password);
    sim_bq_state=BQCFG_ST_READY;poll(NULL);assert(!available());
    sim_open_seq++;poll(NULL);assert(available());
    snap("bq-more");
    entry(PACK);snap("bq0");
    tap(360,83);assert(ui.p==P(CELL_CNT));snap("bq-series");
    tap(339,121);assert(ui.target==4);back(NULL);
    tap(112,83);assert(ui.view==EDIT && ui.p==P(DESIGN_CAP));
    enter_number("40000");assert(!modified()&&lv_obj_has_state(ui.next,LV_STATE_DISABLED));
    tap(431,280);assert(ui.target==4000);
    tap(260,280);enter_number("12000");assert(ui.target==12000);
    snap("bq-keypad");
    tap(100,285);assert(ui.view==REVIEW);snap("bq-write");
    tap(101,284);assert(ui.view==EDIT && ui.target==12000 && sim_bq_writes==before);
    tap(102,282);tap(362,286);assert(ui.view==WRITING);
    assert(sim_bq_writes==before+1 && sim_written_id==P(DESIGN_CAP)&&sim_written_value==12000);
    sim_bq_state=BQCFG_ST_WR_OK;sim_write_seq++;poll(NULL);assert(ui.view==WRITING);
    sim_cfg[P(DESIGN_CAP)]=12000;
    sim_open_seq++;sim_bq_state=BQCFG_ST_READY;poll(NULL);
    assert(ui.result==VERIFIED);snap("bq-verified");tap(120,280);
    assert(ui.view==LIST && current(P(DESIGN_CAP))==12000);
    back(NULL);
    entry(REQUEST);snap("bq-charge");
#ifdef SOLIS_PANEL
    extern bool sim_table_invalid;
    int attempts=sim_bq_writes;
    tap(231,280);snap("bq-levels");tap(20,22);
    tap(110,92);enter_number("3600");tap(335,24);tap(20,22);
    assert(ui.view==EDIT && ui.p==P(REQ_ALL) && ui.target==3600);
    sim_table_invalid=true;
    tap(110,280);
    assert(ui.result==STALE && sim_bq_writes==attempts);
    back(NULL);assert(ui.view==LIST && !isfinite(current(P(REQ_ALL))));
    snap("bq-table-missing");
    sim_table_invalid=false;
#endif
    back(NULL);
    entry(PROTECTION);snap("bq2");
    tap(174,71);snap("bq1");tap(165,112);tap(164,204);
    assert(ui.p==P(OCD1));enter_number("9012");assert(ui.target==-9012);back(NULL);
    tap(280,74);snap("bq3");tap(141,147);assert(ui.p==P(OTC));
    enter_number("52.5");assert(ui.target==52.5f);snap("bq-decimal");
    tap(57,227);assert(ui.target==-52.5f&&!modified());back(NULL);
    tap(397,70);snap("bq7");
    tap(388,232);assert(ui.p==P(SCD2_US)&&choice_count==16);snap("bq-delay");back(NULL);back(NULL);
    entry(BALANCE);snap("bq8");tap(110,141);
    assert(ui.p==P(BAL_CFG));tap(58,117);assert(ui.target==0xc2);
    snap("bq-flags");back(NULL);back(NULL);
    entry(CAL);poll(NULL);snap("bq6");
    tap(105,145);enter_number("1111");sim_live_seq++;poll(NULL);assert(ui.target==1111);
    tap(111,284);assert(ui.result==STALE);back(NULL);
    tap(355,71);snap("bq5");tap(104,133);enter_number("1.23456");
    assert(!strcmp(ui.text,"1.2345"));back(NULL);back(NULL);
    entry(MAINT);snap("bq4");tap(222,269);assert(ui.view==RESET_BQ);snap("bq-reset");
    back(NULL);back(NULL);assert(sim_bq_writes==before+1);
    if(solis_theme()==SOLIS_CLAY || meter_style()){failures();all_fields();}
    sim_bq_state=BQCFG_ST_IDLE;poll(NULL);
#if BMS_LINK
    tap(380,24);poll(NULL);
    assert(bt_mode() && !online() && searching);
    bms_info list={.state=BMS_LIST,.count=2,
        .peer={{{3,{1,2,3,4,5,6},{0,0x94,0xb1}},-56},{{3,{2},{0,0x94,0xde}},-73}}};
    list.count=3;
    list.peer[1]=(bms_peer){{BMS_ANT,{57,48,0,4,5,6},{0,48,57}},-63};
    list.peer[2]=(bms_peer){{1,{7},{0,0,7}},-73};
    bt_fake(&list);poll(NULL);snap("bms-scan");
    tap(216,123);poll(NULL);
    assert(!searching && !bt_saved().brand);
    // Receiver report built from the two LABMS replies in test_lian.cpp.
    uint8_t frame[]={
        0x4c,0x41,0x01,0x03,0x03,0x01,0x02,0x03,0x04,0x05,0x06,0x00,
        0x94,0xb1,0x05,0x04,0x61,0x3d,0xc6,0x00,0x00,0x00,0x00,0x00,
        0x00,0x25,0x95,0x03,0xe8,0x0b,0xe1,0x0f,0x6e,0x0f,0x6d,0x0f,
        0x7e,0x0f,0x6d,0x00,0x00,0x00,0x00,0x0b,0xe0,0x0b,0xdd,0x00,
        0x2f};
    assert(!bt_replay(list.peer[0].id,frame,45));
    assert(!bt_replay(list.peer[1].id,frame,sizeof frame));
    frame[18]^=1;assert(!bt_replay(list.peer[0].id,frame,sizeof frame));frame[18]^=1;
    poll(NULL);assert(!bt_saved().brand);
    assert(bt_replay(list.peer[0].id,frame,sizeof frame));poll(NULL);
    assert(bt_saved().brand==3 && !available() && displayed.cells==4 && displayed.mv==15814 &&
           displayed.cell[2]==3966 && displayed.aux[0]==3040 && displayed.aux[1]==3037);
    snap("bms-lian-settings");
    tap(253,190);assert(ui.view==LIAN && laui.group==-1);
    snap("lian-menu");
    const uint16_t model[]={0,0,0,0,0,0,0x4c41,0x2d31,0x3033,0,0x4231,0x3033,0x2d33,0x3041};
    uint16_t limits[]={4250,4100,1000,0,4100,40,1000,2800,3000,1000,40,10000,100,400,100,512};
    tap(85,93);assert(laui.group==L_QUICK);
    uint16_t sys[16]={4,1},pack[8]={0,1,0,8000,0,10000};
    assert(bt_la_mock(LA_SYSTEM,sys,LA_OK));poll(NULL);
    assert(bt_la_mock(LA_ID,model,LA_OK));poll(NULL);
    assert(bt_la_mock(LA_PACK,pack,LA_OK));poll(NULL);
    snap("lian-quick");tap(300,70);assert(laui.view==LA_EDIT);
    snap("lian-chem");tap(25,22);tap(25,22);assert(laui.group==-1);
    tap(233,93);assert(laui.group==L_VOLT);
    assert(bt_la_mock(LA_LIMIT,limits,LA_NO_REPLY));poll(NULL);
    assert(laui.error==LA_NO_REPLY);snap("lian-timeout");
    tap(235,272);assert(!laui.error && laui.waiting==LA_LIMIT+1);
    assert(bt_la_mock(LA_LIMIT,limits,LA_OK));poll(NULL);
    assert(bt_la_mock(LA_ID,model,LA_OK));poll(NULL);
    snap("lian-voltage");
    tap(300,70);assert(laui.view==LA_EDIT);
    tap(252,148);tap(344,78);tap(252,148);tap(344,268);
    assert(laui.draft==4240);snap("lian-edit");
    tap(113,280);assert(laui.view==LA_REVIEW);
    for(int j=0;j<4;j++)tap(252,76);
    snap("lian-confirm");
    tap(111,279);assert(laui.view==LA_SEND);
    limits[0]=4240;
    assert(bt_la_mock(LA_LIMIT,limits,LA_OK));poll(NULL);assert(laui.view==LA_DONE);
    snap("lian-saved");tap(25,22);assert(laui.group==-1);
    assert(bt_la_saved(&laui.id));
    uint8_t stored[LA_RECORD];
    bt_la_store(stored);bt_la_clear();assert(!bt_la_saved(&laui.id));
    bt_la_load(stored);assert(bt_la_saved(&laui.id));
    bms_id different=laui.id;different.addr[1]^=1;
    assert(!bt_la_saved(&different));
    tap(233,93);assert(bt_la_mock(LA_LIMIT,limits,LA_OK));poll(NULL);
    assert(bt_la_mock(LA_ID,model,LA_OK));poll(NULL);
    tap(300,70);tap(252,148);tap(344,78);tap(415,80);tap(344,268);
    assert(laui.draft==4230);tap(113,280);assert(laui.view==LA_REVIEW);
    snap("lian-bound");
    tap(331,273);assert(laui.view==LA_SEND);
    assert(bt_la_mock(LA_LIMIT,limits,LA_BAD_PIN));poll(NULL);
    assert(laui.view==LA_DONE && !bt_la_saved(&laui.id));snap("lian-wrong");
    tap(25,22);assert(laui.group==-1);
    stored[7]^=1;bt_la_load(stored);assert(!bt_la_saved(&laui.id));
    tap(226,260);assert(laui.group==L_HISTORY);
    uint16_t dates[16]={0x1323,0x7579},types[16]={0,3},blank[16]={0};
    for(int j=0;j<6;j++){
        assert(bt_la_mock(LA_TIME+j,j==0?dates:j==3?types:blank,LA_OK));poll(NULL);
    }
    snap("lian-history");tap(25,22);tap(25,22);assert(ui.view==MENU);
    bt_share(true);
    tap(413,76);poll(NULL);assert(searching);
    bt_fake(&list);poll(NULL);snap("bms-remember");
    tap(180,25);poll(NULL);assert(!bt_mode() && g_sys_config.bq_connected);
    assert(bt_sharing());
    tap(380,24);poll(NULL);assert(bt_mode() && !searching && connecting.addr[0]==1);
    assert(bt_sharing());lv_tick_inc(900001);assert(bt_sharing());bt_share(false);
    bms_info blue={.state=BMS_LIVE,.id={1,{7},{0,0,7}},.cells=3,.soc=72,.mv=11910,
                   .cell={3970,3970,3970},.aux={94,73},.full=1000};
    tap(413,76);poll(NULL);assert(searching);
    list.peer[0].id=blue.id;
    bt_fake(&list);poll(NULL);tap(216,123);poll(NULL);assert(bt_saved().brand==3);
    bt_fake(&blue);poll(NULL);assert(bt_saved().brand==1 && !available());
    snap("bms-bq-settings");
    tap(405,130);poll(NULL);assert(confirm_forget && bt_saved().brand);
    tap(405,130);poll(NULL);assert(searching && !bt_saved().brand);
    tap(180,25);poll(NULL);
    memset(g_sys_config.reserved_future+4,0,10);
    g_bq_detect_req=0;poll(NULL);
#endif
    assert(ui.view==MENU && lv_scr_act()==ui.settings);
}
