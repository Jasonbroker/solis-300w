// Shared by the application and the 480x320 LVGL simulation.
static lv_obj_t *rx_mask,*rx_line,*rx_bar;
static int rx_answer;
static unsigned rx_shown;
static void rx_click(lv_event_t *e){
    rx_answer=lv_event_get_user_data(e)?1:-1;
}
int receiver_dialog(unsigned state,unsigned suffix,unsigned version,unsigned slot,unsigned progress){
    if(state!=rx_shown){
        if(rx_mask)lv_obj_del(rx_mask);
        rx_mask=NULL;rx_shown=state;rx_answer=0;
        if(!state)return 0;
        rx_mask=sample_box(lv_layer_top(),0,0,480,320,0,lv_color_black());
        lv_obj_add_flag(rx_mask,LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_opa(rx_mask,LV_OPA_50,0);
        lv_obj_t *box=sample_box(rx_mask,40,57,400,206,15,sol(PANEL));
        const char *title=state==1?solis_tr("升级蓝牙模块？","升級藍牙模組？","Update Bluetooth module?"):
                                   solis_tr("正在升级蓝牙模块","正在升級藍牙模組","Updating Bluetooth module");
        lv_obj_align(caption(box,title,0,0,INK),LV_ALIGN_TOP_MID,0,18);
        char msg[64];
        snprintf(msg,sizeof msg,"CH582   %02X-%02X    /    %c    /    v%u",suffix>>8,suffix&255,'A'+slot,version);
        lv_obj_align(caption(box,msg,0,0,ACCENT),LV_ALIGN_TOP_MID,0,56);
        rx_line=caption(box,solis_tr("升级期间请保持供电","升級期間請保持供電","Keep power connected"),0,0,SUB);
        lv_obj_align(rx_line,LV_ALIGN_TOP_MID,0,95);
        if(state==1){
            key(box,14,142,180,48,lang_cancel(),SOFT,INK,rx_click,0);
            key(box,206,142,180,48,lang_confirm(),ACTION,WHITE,rx_click,1);
        }else{
            lv_obj_t *rail=sample_box(box,32,86,336,6,3,sol(LINE));
            rx_bar=sample_box(rail,0,0,1,6,3,sol(GREEN));
            key(box,110,142,180,48,lang_cancel(),SOFT,INK,rx_click,0);
        }
    }
    if(state==2){
        char buf[96];
        snprintf(buf,sizeof buf,"%u%%    %s",progress,solis_tr("请保持供电","請保持供電","Keep power connected"));
        home_text(rx_line,buf);
        lv_obj_set_width(rx_bar,1+335*progress/100);
    }
    return rx_answer;
}
