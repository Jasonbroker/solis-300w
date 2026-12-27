// Exercise the same hit targets as the touchscreen, including leaving a
// read-only view, stale data, a failed write and sharing CH3 with DC.
#include <assert.h>
static void check_port_tools(unsigned i){
    if(i==2)snap("port3");
    limit_tap(89,180);sync_panel(NULL);
    assert(port_sheet && !observing && can_edit && !writing && !changes().mask);
    if(i==0)snap("protocols");
    else{
        // Capture the real per-channel tabs without touching a protocol.
        const char *names[]={"common","input","output","pd"};
        for(int j=0;j<4;j++){
            char tag[36];
            snprintf(tag,sizeof tag,"c%u-protocols-%s",i+1,names[j]);
            limit_tap(64+117*j,64);
            sync_panel(NULL);snap(tag);
        }
        limit_tap(64,64);sync_panel(NULL);
        assert(!changes().mask);
    }
    limit_tap(148,121); // Fast IN
    assert(changes().mask==RULE_BIT(RULE_FAST_IN));
    limit_tap(160,60);limit_tap(60,120);
    assert(changes().mask==(RULE_BIT(RULE_FAST_IN)|RULE_BIT(RULE_CEILING)) && staged.ceiling_v==9);
    if(i==0)snap("protocols-input");
    limit_tap(300,60);if(i==0)snap("protocols-output");
    limit_tap(420,60);
    assert(!toggles[RULE_PPS3] && toggles[RULE_20]);
    if(i==0)snap("protocols-pd");
    limit_tap(74,230);limit_tap(209,230);limit_tap(371,230);
    assert((changes().mask&RULE_UFCS_LEVELS)==RULE_UFCS_LEVELS);
    limit_tap(387,287);sync_panel(NULL);
    assert(protocols_view(i).status==POLICY_NO_UFCS);
    limit_tap(74,230);limit_tap(209,230);limit_tap(371,230);
    limit_tap(26,23);
    assert(solis_modal_active());
    solis_test_answer(false);
    assert(port_sheet && changes().mask);
    protocols_sim_result(i,POLICY_BUSY);
    limit_tap(385,286);sync_panel(NULL);
    assert(!writing && changes().mask && protocols_view(i).status==POLICY_BUSY);
    if(i==0)snap("protocols-busy");
    limit_tap(385,286);sync_panel(NULL);
    assert(!writing && !changes().mask && baseline.ceiling_v==9 && !(baseline.enabled&RULE_BIT(RULE_FAST_IN)));
    limit_tap(160,60);
    for(int n=0;n<3;n++)limit_tap(60,120);
    limit_tap(80,60);limit_tap(148,121);
    limit_tap(385,286);sync_panel(NULL);
    assert(baseline.ceiling_v==20 && baseline.enabled&RULE_BIT(RULE_FAST_IN));
    limit_tap(26,23);
    assert(!port_sheet);
    protocols_sim_result(i,POLICY_IO);
    limit_tap(89,180);sync_panel(NULL);
    assert(port_sheet && !can_edit && protocols_view(i).status==POLICY_IO);
    limit_tap(385,286);sync_panel(NULL);
    assert(can_edit && !changes().mask);
    limit_tap(148,121);limit_tap(26,23);solis_test_answer(true);
    assert(!port_sheet && protocols_view(i).chip.enabled&RULE_BIT(RULE_FAST_IN));
    if(i==2){
        g_mppt_in_on=1;
        limit_tap(89,180);sync_panel(NULL);
        assert(!can_edit && protocols_view(i).status==PORT_SHARED);
        limit_tap(26,23);g_mppt_in_on=0;
    }
    limit_tap(240,180);sync_panel(NULL);
    assert(port_sheet && observing && !writing);
    if(i==0){
        snap("port-link");
        assert(replay==POLICY_PD_REPLAY);
        limit_tap(384,286);
        assert(solis_modal_active());
        snap("port-propose");
        solis_test_answer(false);
        assert(!writing);
        limit_tap(384,286);solis_test_answer(true);sync_panel(NULL);
        assert(!writing && protocols_view(i).action==POLICY_PD_REPLAY);
        sim_drop=PORT_PROTOCOL;sync_panel(NULL);
        assert(!replay && !strcmp(lv_label_get_text(diag_value[1]),"--"));
        sim_drop=0;
    }else {
        assert(!replay);
        snap(i==1?"c2-link":"c3-link");
    }
    limit_tap(160,60);sync_panel(NULL);
    if(i==1)snap("port-in");
    if(i==2)snap("c3-charge");
    if(!i)snap("port-charge");
    assert((strcmp(lv_label_get_text(diag_value[0]),"--")!=0)==(i==1));
    limit_tap(300,60);sync_panel(NULL);
    assert(lv_obj_get_child_cnt(fault_box)==2);
    snap(((const char*[]){"port-events","c2-events","c3-events"})[i]);
    sim_drop=PORT_FAULTS;sync_panel(NULL);assert(drawn_faults==(1u<<31));sim_drop=0;
    limit_tap(420,60);sync_panel(NULL);
    snap(((const char*[]){"port-gauge","c2-gauge","c3-gauge"})[i]);
    protocols_sim_result(i,POLICY_IO);
    limit_tap(387,21);sync_panel(NULL);
    assert(viewing_profiles && !profile_valid);
    limit_tap(383,288);sync_panel(NULL);
    assert(viewing_profiles && profile_valid && profile.manual==(i?7:0));
    if(!i)snap("chip-auto");
    else if(i==1)snap("chip-fixed");
    else snap("c3-fixed");
    for(unsigned t=1;t<4;t++){
        limit_tap(65+t*117,62);sync_panel(NULL);
        assert(port_tab==t && protocols_view(i).action==POLICY_PROFILES);
        if(!i)snap(((const char*[]){"","chip-1-ufcs","chip-1-system","chip-1-guards"})[t]);
        if(i==1)snap(((const char*[]){"","chip-ufcs","chip-system","chip-guards"})[t]);
    }
    limit_tap(385,23);
    assert(reg_sheet && reg_id==REGISTER_GROUPS);
    if(!i)snap("chip-groups");
    for(unsigned g=0;g<REGISTER_GROUPS;g++){
        if(g==10){limit_tap(418,20);if(!i)snap("chip-groups2");}
        assert(reg_page==g/10);
        limit_tap(110+235*(g%2),72+53*((g%10)/2));sync_panel(NULL);
        assert(reg_valid && reg_id==g && !reg_pending);
        assert(protocols_view(i).action==POLICY_GROUP+g);
        if(!i){
            char name[24];
            snprintf(name,sizeof name,"chip-reg-%u",g);
            snap(name);
        }
        if(!i && g==15)snap("chip-registers");
        if(!i && g==5)snap("chip-counter");
        if(!g){
            protocols_sim_result(i,POLICY_IO);
            limit_tap(402,22);sync_panel(NULL);
            assert(!reg_valid && !reg_pending);
            if(!i)snap("chip-reg-error");
            limit_tap(402,23);sync_panel(NULL);
            assert(reg_valid);
        }
        limit_tap(22,22);
        assert(reg_sheet && reg_id==REGISTER_GROUPS && !reg_valid);
    }
    limit_tap(22,22);
    assert(!reg_sheet && viewing_profiles && profile_valid);
    limit_tap(26,23);
    assert(observing && !viewing_profiles && port_tab==3);
    limit_tap(26,23);
    assert(!port_sheet && !replay && !observing);
    simulated_check=(check_input){.valid=PORT_FIELDS,.limits=PORT_DEFAULTS,
        .pack={.ma=0,.percent=72,.ma_ok=true,.soc_ok=true,.safety_ok=true,.enabled=true,.online=true,.safety=1u<<23},
        .port={.volts=19.8f,.amps=.01f,.watts=.198f,.link=0x42,.typec=0x44}};
    limit_tap(397,195);assert(check_sheet && simulated_advice==CHECK_BMS);
    snap(((const char*[]){"check-chgc","c2-chgc","c3-chgc"})[i]);
    limit_tap(116,283);limit_tap(20,20);
    assert(check_sheet);
    simulated_check.pack.safety=0;
    simulated_check.pack.ma=-720;
    simulated_check.port.amps=2.1f;
    simulated_check.port.watts=41.58f;
    limit_tap(378,284);assert(simulated_advice==CHECK_NET_OUT);
    snap(((const char*[]){"check-net","c2-net","c3-net"})[i]);
    simulated_check.pack.ma=1740;
    simulated_check.port.volts=5.1f;simulated_check.port.watts=10.71f;
    limit_tap(358,288);assert(simulated_advice==CHECK_SLOW);
    snap(((const char*[]){"check-5v","c2-5v","c3-5v"})[i]);
    port_policy switches=protocols_view(i).chip;
    for(unsigned k=0;k<4;k++){
        bool input=k<2;
        unsigned mask=RULE_BIT(((unsigned[]){RULE_FAST_IN,RULE_PD_IN,RULE_FAST_OUT,RULE_PD})[k]);
        simulated_check.port.link=input?0x42:0x82;
        simulated_check.port.typec=input?0x44:0x84;
        assert(protocols_request(i,POLICY_APPLY,(port_policy){.mask=mask}));
        limit_tap(358,288);
        assert(slow_reason==(k%2?SLOW_PD_DISABLED:SLOW_FAST_DISABLED));
        if(!i && !k)snap("check-5v-local");
        if(!i && k==3)snap("check-5v-pd");
        protocols_sim_result(i,POLICY_IO);
        limit_tap(358,288);assert(slow_reason==SLOW_UNKNOWN);
        assert(protocols_request(i,POLICY_APPLY,(port_policy){.mask=mask,.enabled=mask&switches.enabled}));
    }
    simulated_check.pack.pending=true;
    limit_tap(358,288);assert(check_waiting);
    simulated_check.pack.pending=false;
    sync_panel(NULL);assert(!check_waiting);
    limit_tap(24,20);assert(!port_sheet && !check_sheet);
}
