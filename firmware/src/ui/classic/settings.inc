static void choose_theme(lv_event_t *e){
    solis_theme_t next=(solis_theme_t)(intptr_t)lv_event_get_user_data(e);
    if(next==solis_theme())return;
    solis_set_theme(next);
    rebuild(THEMES);
}

static void classic_colors_page(void){
    static const char *names[SOLIS_THEMES]={"月白","日光","杏粉","麦芽","深灰","深棕","炭橙","砂岩"};
    static const char *en_names[SOLIS_THEMES]={"Day","Clay","Apricot","Wheat","Graphite","Walnut","Carbon","Dune"};
    bool en=language_get()==LANG_EN,tw=language_get()==LANG_ZH_TW;
    const lv_font_t *font=en?&lv_font_montserrat_16:&picker_font;
    int top=0;
#if SOLIS_DEV_MODE
    tone_key(pane,0,0,164,40,en?"Chart":"色卡",font,photo_open,0);
    tone_key(pane,170,0,164,40,en?"Balance":"校色",font,tone_open,0);
    top=46;
#endif
    for(int i=0;i<SOLIS_THEMES;i++){
        lv_obj_t *tile=sample_box(pane,i%2*170,top+i/2*92,164,84,10,solis_swatch(i,PANEL));
        lv_obj_add_flag(tile,LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(tile,solis_swatch(i,SOFT),LV_STATE_PRESSED);
        lv_obj_add_event_cb(tile,choose_theme,LV_EVENT_CLICKED,(void*)(intptr_t)i);
        const char *caption=en?en_names[i]:(tw && i==SOLIS_WHEAT?"麥芽":names[i]);
        lv_obj_t *name=sample_text(tile,caption,font,solis_swatch(i,INK));
        lv_obj_set_pos(name,12,13);
        if(i==solis_theme()){
            lv_obj_t *check=sample_text(tile,LV_SYMBOL_OK,&lv_font_montserrat_16,solis_swatch(i,ACCENT));
            lv_obj_align(check,LV_ALIGN_TOP_RIGHT,-8,10);
        }
        lv_obj_t *power=sample_text(tile,"65.0W",&lv_font_montserrat_16,solis_input_color(i,solis_surface()));
        lv_obj_set_pos(power,12,51);
        const int chips[]={INSET,WATER,ACCENT};
        for(int k=0;k<3;k++)sample_box(tile,89+k*22,52,20,16,4,solis_swatch(i,chips[k]));
    }
}

static void classic_general_rows(lv_obj_t **rows){
    for(int i=0;i<2;i++)rows[i]=sheet(i*88,80);
    for(int i=2;i<5;i++)rows[i]=sheet(176+(i-2)*88,78);
}
static void classic_miniature(lv_draw_ctx_t *ctx,int x,int y){
    mini_rect(ctx,x+8,y+8,28,28,14,WATER);
    mini_rect(ctx,x+10,y+8,24,7,4,SOFT);
    mini_rect(ctx,x+75,y+4,95,48,6,PANEL);
    for(int i=0;i<2;i++){
        int left=x+75+i*49;
        mini_rect(ctx,left+5,y+26,11,4,2,i?GREEN:AMBER);
        mini_rect(ctx,left+5,y+11,34,8,3,INK);
    }
    mini_rect(ctx,x+4,y+77,166,35,5,PANEL);
}
static const settings_page classic_settings={
    .controls={.back_points=5,.back_role=INK,.detail_radius=13,.config_radius=10},
    .card_radius=11,.dropdown_radius=8,.general_rows=classic_general_rows,
    .colors=classic_colors_page,.miniature=classic_miniature,
};
