static void meter_colors_page(void){
    for(int i=0;i<2;i++){
        lv_obj_t *card=sample_box(pane,0,2+i*151,334,142,14,meter_color(i,PANEL));
        lv_obj_add_flag(card,LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(card,meter_color(i,SOFT),LV_STATE_PRESSED);
        lv_obj_add_event_cb(card,choose_appearance,LV_EVENT_CLICKED,(void*)(intptr_t)i);
        const char *name=i?solis_tr("深色","深色","Dark"):solis_tr("浅色","淺色","Light");
        lv_obj_set_pos(sample_text(card,name,&meter_20,meter_color(i,INK)),16,15);
        for(int n=0;n<2;n++){
            int x=15+160*n;
            lv_obj_set_pos(sample_text(card,n?"OUT":"IN",&meter_14,meter_color(i,n?GREEN:AMBER)),x,54);
            lv_obj_set_pos(sample_text(card,n?"18.0W":"65.0W",&meter_32,meter_color(i,INK)),x,79);
        }
        if(solis_night()==i){
            lv_obj_set_style_border_width(card,2,0);
            lv_obj_set_style_border_color(card,meter_color(i,ACCENT),0);
            lv_obj_align(sample_text(card,LV_SYMBOL_OK,&lv_font_montserrat_16,meter_color(i,ACCENT)),LV_ALIGN_TOP_RIGHT,-16,16);
        }
    }
}
static void meter_miniature(lv_draw_ctx_t *ctx,int x,int y){
    mini_rect(ctx,x+9,y+10,5,5,1,GREEN);
    mini_rect(ctx,x+17,y+10,16,5,1,SUB);
    mini_rect(ctx,x+9,y+19,27,10,2,INK);
    for(int j=0;j<10;j++)mini_rect(ctx,x+9+j*6,y+34,4,3,1,j<8?WATER:LINE);
    mini_rect(ctx,x+75,y+4,95,48,6,PANEL);
    for(int i=0;i<2;i++){
        int left=x+75+i*48;
        mini_rect(ctx,left+6,y+10,12,4,2,i?GREEN:AMBER);
        mini_rect(ctx,left+6,y+19,33,8,2,INK);
        for(int j=0;j<4;j++)
            mini_rect(ctx,left+6+8*j,y+40-2*j,8,2,1,i?GREEN:AMBER);
        mini_rect(ctx,left+5,y+44,23,5,1,SOFT);
    }
    for(int i=0;i<4;i++)mini_rect(ctx,x+4+i*42,y+77,40,35,5,PANEL);
}
static void meter_general_rows(lv_obj_t **rows){
    // First page covers brightness, cooling and the LED. The next two
    // rows stay together at the end of the same scroll, below a clear gap.
    rows[0]=sheet(0,78);
    rows[1]=sheet(84,78);
    for(int i=2;i<5;i++)rows[i]=sheet(168+(i-2)*76,70);
}
static const settings_page meter_settings={
    .controls={.back_points=5,.back_role=INK,.detail_radius=12,.config_radius=10,.chart_radius=12},
    .card_radius=12,.dropdown_radius=9,.compact_title=true,
    .slider=apple_slider,.general_rows=meter_general_rows,
    .colors=meter_colors_page,.miniature=meter_miniature
};
