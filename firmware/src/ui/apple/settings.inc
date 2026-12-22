static void choose_appearance(lv_event_t *e){
    bool dark=(intptr_t)lv_event_get_user_data(e);
    if(dark==solis_night())return;
    solis_set_night(dark);
    rebuild(THEMES);
}
static void apple_colors_page(void){
    for(int i=0;i<2;i++){
        lv_color_t panel=solis_apple_color(i,PANEL);
        lv_color_t ink=solis_apple_color(i,INK);
        lv_color_t blue=solis_apple_color(i,ACCENT);
        lv_obj_t *tile=sample_box(pane,0,2+i*152,334,142,18,panel);
        lv_obj_add_flag(tile,LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(tile,solis_apple_color(i,SOFT),LV_STATE_PRESSED);
        lv_obj_add_event_cb(tile,choose_appearance,LV_EVENT_CLICKED,(void*)(intptr_t)i);
        const char *name=i?solis_tr("深色","深色","Dark"):solis_tr("浅色","淺色","Light");
        lv_obj_set_pos(sample_text(tile,name,solis_menu_font(),ink),20,15);
        lv_obj_set_pos(sample_text(tile,"65.0W",&lv_font_montserrat_24,ink),20,69);
        for(int k=0;k<4;k++)
            sample_box(tile,145+k*42,70,34,34,17,solis_apple_color(i,((int[]){ACCENT,WATER,GOLD,RED})[k]));
        if(solis_night()==i){
            lv_obj_set_style_border_width(tile,2,0);
            lv_obj_set_style_border_color(tile,blue,0);
            lv_obj_align(sample_text(tile,LV_SYMBOL_OK,&lv_font_montserrat_16,blue),LV_ALIGN_TOP_RIGHT,-18,16);
        }
    }
}

static void apple_general_rows(lv_obj_t **rows){
    // Two inset groups. Switch labels and sliders use the standard editors.
    for(int group=0;group<2;group++){
        int n=group?3:2;
        int pitch=group?84:81;
        lv_obj_t *card=sample_box(pane,0,group?170:0,334,n*pitch,16,sol(PANEL));
        for(int i=0;i<n;i++){
            lv_obj_t *row=sample_box(card,0,i*pitch,334,pitch-1,0,sol(PANEL));
            lv_obj_set_style_bg_opa(row,0,0);
            rows[(group?2:0)+i]=row;
            if(i)sample_box(card,13,i*pitch-1,310,1,0,sol(LINE));
        }
    }
}
static void apple_navigation(lv_obj_t *btn,page_t page_id){
    static const char *icons[PAGE_COUNT]={LV_SYMBOL_SETTINGS,LV_SYMBOL_IMAGE,LV_SYMBOL_HOME,
        LV_SYMBOL_CHARGE,LV_SYMBOL_BATTERY_FULL,LV_SYMBOL_LIST,LV_SYMBOL_KEYBOARD,LV_SYMBOL_USB};
    static const uint32_t tint[PAGE_COUNT]={0x727780,0x9053c9,0x007aff,0xf28d14,
        0x249961,0x575acd,0x2982ba,0x54565d};
    lv_obj_align(lv_obj_get_child(btn,0),LV_ALIGN_LEFT_MID,28,0);
    lv_obj_t *badge=sample_box(btn,4,12,22,22,6,lv_color_hex(tint[page_id]));
    lv_obj_center(sample_text(badge,icons[page_id],&lv_font_montserrat_16,sol(WHITE)));
}
static void apple_slider(lv_obj_t *s){
    lv_obj_set_style_bg_color(s,sol(WHITE),LV_PART_KNOB);
    lv_obj_set_style_border_color(s,sol(LINE),LV_PART_KNOB);
    lv_obj_set_style_border_width(s,1,LV_PART_KNOB);
    lv_obj_set_style_pad_all(s,7,LV_PART_KNOB);
}
static void apple_miniature(lv_draw_ctx_t *ctx,int x,int y){
    mini_rect(ctx,x+7,y+10,33,25,5,WATER);
    mini_rect(ctx,x+40,y+18,2,8,1,LINE);
    mini_rect(ctx,x+75,y+4,95,48,6,PANEL);
    for(int i=0;i<2;i++){
        int top=y+11+i*17;
        mini_rect(ctx,x+80,top,12,6,3,i?GREEN:AMBER);
        mini_rect(ctx,x+96,top,28,7,3,INK);
        mini_rect(ctx,x+130,top+2,32,3,1,i?GREEN:AMBER);
    }
    for(int i=0;i<4;i++)mini_rect(ctx,x+4+i*42,y+77,40,35,6,PANEL);
}
static const settings_page apple_settings={
    .controls={.back_points=3,.back_role=ACCENT,.detail_radius=19,.config_radius=16,.chart_radius=16},
    .card_radius=17,.dropdown_radius=16,.pill_buttons=true,.compact_title=true,
    .navigation=apple_navigation,.slider=apple_slider,.general_rows=apple_general_rows,
    .colors=apple_colors_page,.miniature=apple_miniature,
};
