// The XT30 tile and the thermal summary open the same instrument.
// Read only the values already owned by the dashboard and thermal feed.
static lv_obj_t *fan_request;
static lv_obj_t *thermal_label(lv_obj_t *parent,const char *value,int x,int y,int width,int role,const lv_font_t *font){
    lv_obj_t *l=label(parent,value,x,y,role);
    lv_obj_set_width(l,width);
    lv_obj_set_style_text_font(l,font,0);
    lv_obj_set_style_text_align(l,LV_TEXT_ALIGN_CENTER,0);
    return l;
}
static void thermal_sync(void){
    const char *state=solis_fan_command()?"ON":"OFF";
    if(strcmp(lv_label_get_text(fan_request),state)){
        lv_label_set_text(fan_request,state);
        lv_obj_set_style_text_color(fan_request,sol(solis_fan_command()?GREEN:SUB),0);
    }
}
static void thermal_panel(void){
    lv_obj_t *summary=panel(detail,8,138,464,55);
    const char *subtitle[]={solis_tr("电池电压","電池電壓","Battery"),"MCU °C",
                             solis_tr("风扇指令","風扇指令","Fan drive")};
    lv_obj_t **fields[]={&UI(label_MBAT_V),&UI(label_MCU_T),&fan_request};
    for(int i=0;i<3;i++){
        int x=155*i;
        if(i){
            lv_obj_t *line=panel(summary,x,9,1,37);
            lv_obj_set_style_bg_color(line,sol(LINE),0);
        }
        thermal_label(summary,subtitle[i],x+2,5,150,SUB,&meter_14);
        *fields[i]=thermal_label(summary,"--",x+2,23,150,INK,&meter_20);
    }
    thermal_sync();
    lv_obj_t *grid=panel(detail,8,199,464,113);
    const char *header[]={"°C","IC","MOS A","MOS B"};
    for(int i=0;i<4;i++)thermal_label(grid,header[i],i*116,5,116,SUB,&meter_14);
    const char *channel[]={"Q1","Q2","Q3"};
    lv_obj_t **data[]={&UI(label_SW6306_1_T),&UI(label_SW6306_2_T),&UI(label_SW6306_3_T),
        &UI(label_Q1A_T),&UI(label_Q2A_T),&UI(label_Q3A_T),
        &UI(label_Q1B_T),&UI(label_Q2B_T),&UI(label_Q3B_T)};
    for(int i=0;i<3;i++){
        int y=26+28*i;
        lv_obj_t *line=panel(grid,14,y-2,436,1);
        lv_obj_set_style_bg_color(line,sol(LINE),0);
        thermal_label(grid,channel[i],0,y+3,116,ACCENT,&meter_16);
        for(int j=0;j<3;j++)*data[j*3+i]=thermal_label(grid,"--",116*(1+j),y,116,INK,&meter_20);
    }
    UI(cont_TEMP)=detail;
#ifdef SOLIS_SIM
    lv_label_set_text(UI(label_MBAT_V),"23.64V");
    lv_label_set_text(UI(label_MCU_T),"42.8");
    const char *example[]={"41.0","51.0","39.0","43.7","44.0","37.1","40.8","46.2","38.5"};
    for(int i=0;i<9;i++)lv_label_set_text(*data[i],example[i]);
#endif
}
