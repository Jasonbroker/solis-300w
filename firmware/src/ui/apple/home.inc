// A horizontal battery carries both charge readings. Fill is clipped to
// the track, including at zero, full and unknown state of charge.
static void apple_battery(lv_event_t *e){
    lv_draw_ctx_t *ctx=lv_event_get_draw_ctx(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target(e),&a);
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color=sol(LINE);
    d.radius=3;
    lv_area_t cap={a.x2-4,a.y1+22,a.x2,a.y2-22};
    lv_draw_rect(ctx,&d,&cap);
    a.x2-=7;
    d.radius=14;
    d.bg_color=sol(INSET);
    lv_draw_rect(ctx,&d,&a);
    if(charge>100 || !charge)return;
    lv_area_t fill=a;
    fill.x2=a.x1+(lv_area_get_width(&a)*charge+50)/100-1;
    lv_area_t clip;
    if(!_lv_area_intersect(&clip,ctx->clip_area,&fill))return;
    const lv_area_t *saved=ctx->clip_area;
    ctx->clip_area=&clip;
    int role=charge<=20?RED:charge<=30?GOLD:WATER;
    d.bg_color=lv_color_mix(sol(role),d.bg_color,solis_night()?143:180);
    lv_draw_rect(ctx,&d,&a);
    ctx->clip_area=saved;
}

// Separate power rows read left to right: direction, watts, recent history.
static void apple_port_cards(lv_event_t *e){
    lv_draw_ctx_t *ctx=lv_event_get_draw_ctx(e);
    lv_area_t bounds;
    lv_obj_get_coords(lv_event_get_target(e),&bounds);
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color=sol(PANEL);
    d.radius=16;
    for(int i=0;i<4;i++){
        lv_area_t r=bounds;
        r.x1+=i*PORT_WIDTH+2;
        r.x2=r.x1+PORT_WIDTH-5;
        lv_draw_rect(ctx,&d,&r);
    }
}

static const home_page apple_home={
    .battery={8,6,194,213,20}, .power={208,6,264,144,20},
    .heat={208,156,208,63,17}, .gear={422,156,50,63,20},
    .gauge={8,16,99,70}, .percent={8,27,92}, .capacity={8,56,92},
    .watts={106,10,84}, .voltage={106,45,84}, .current={106,71,84},
    .draw_charge=apple_battery,
    .total={{46,8,102},{46,62,102}}, .total_font=&lv_font_OPPO_30,
    .tag={{7,18},{7,72}}, .tag_radius=9,
    .trace={{153,13},{153,67}}, .trace_height=25,
    .divider={14,54,236,1}, .record={128,104},
    .port_background=apple_port_cards, .port_radius=16,
    .port={.direction={5,65,41},.protocol={46,65,66},.power_y=8,.electrical_y=42},
};
