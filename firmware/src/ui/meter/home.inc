// All drawing uses the same cached SOC and 60 samples as the other themes.
// One opaque row of 22 segments, no timer, no extra object for each segment.
static void meter_rail(lv_event_t *e){
    lv_draw_ctx_t *ctx=lv_event_get_draw_ctx(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target(e),&a);
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.radius=1;
    int width=lv_area_get_width(&a);
    int ink=charge>100?0:(charge*width+50)/100;
    for(int i=0;i<22;i++){
        int start=i*(width+2)/22;
        int stop=(i+1)*(width+2)/22-2;
        lv_area_t part={a.x1+start,a.y1,a.x1+stop-1,a.y2};
        if(ink<stop){
            d.bg_color=sol(LINE);
            lv_draw_rect(ctx,&d,&part);
        }
        if(ink>start){
            d.bg_color=sol(charge<=15?RED:charge<=30?AMBER:WATER);
            part.x2=a.x1+LV_MIN(stop,ink)-1;
            lv_draw_rect(ctx,&d,&part);
        }
    }
}

static void meter_cards(lv_event_t *e){
    lv_draw_ctx_t *ctx=lv_event_get_draw_ctx(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target(e),&a);
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    for(unsigned i=0;i<4;i++){
        int x=a.x1+i*PORT_WIDTH;
        lv_area_t tile={x+(i?3:0),a.y1,x+PORT_WIDTH-(i==3?1:4),a.y2};
        d.radius=12;
        d.bg_color=sol(connected[i]?PANEL:INSET);
        lv_draw_rect(ctx,&d,&tile);
        if(connected[i] && direction[i]<2){
            int off=i==3?69:32;
            lv_area_t badge={x+off,a.y1+6,x+off+(i==3?38:30),a.y1+25};
            d.radius=5;
            d.bg_color=lv_color_mix(sol(direction[i]?AMBER:GREEN),sol(PANEL),42);
            lv_draw_rect(ctx,&d,&badge);
        }
        if(!connected[i]){
            // The idle connector occupies the same space as the live wattage.
            lv_area_t slot={x+38,a.y1+37,x+77,a.y1+52};
            d.radius=i<3?9:4;
            d.bg_color=sol(SUB);
            lv_draw_rect(ctx,&d,&slot);
            slot.x1+=2;slot.x2-=2;slot.y1+=2;slot.y2-=2;
            d.bg_color=sol(INSET);
            lv_draw_rect(ctx,&d,&slot);
            d.bg_color=sol(SUB);
            if(i<3){
                slot.x1+=7;slot.x2-=7;slot.y1+=5;slot.y2-=4;
                lv_draw_rect(ctx,&d,&slot);
            }else for(int side=0;side<2;side++){
                lv_area_t pin={x+46+side*16,a.y1+42,x+52+side*16,a.y1+48};
                lv_draw_rect(ctx,&d,&pin);
            }
        }
    }
}

static void shortcut_icon(lv_event_t *e){
    // Two routes and a history clock, each drawn within a 17px square.
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target(e),&a);
    lv_draw_ctx_t *ctx=lv_event_get_draw_ctx(e);
    int x=a.x1+11,y=a.y1+7;
    if(lv_event_get_user_data(e)){
        lv_draw_arc_dsc_t arc;
        lv_draw_arc_dsc_init(&arc);
        arc.width=2;arc.color=sol(ACCENT);
        lv_point_t center={x+8,y+8};
        lv_draw_arc(ctx,&arc,&center,8,0,360);
        bus_line(ctx,x+8,y+4,x+8,y+8,ACCENT,2);
        bus_line(ctx,x+8,y+8,x+11,y+10,ACCENT,2);
    }else{
        bus_line(ctx,x+8,y+2,x+8,y+9,ACCENT,2);
        bus_line(ctx,x+2,y+9,x+14,y+9,ACCENT,2);
        for(int i=2;i<=14;i+=12){
            bus_line(ctx,x+i,y+9,x+i,y+14,ACCENT,2);
            bus_line(ctx,x+i,y+14,x+i+1,y+14,ACCENT,4);
        }
        bus_line(ctx,x+8,y+2,x+9,y+2,ACCENT,4);
    }
}

static const home_page meter_home={
    .battery={8,6,194,213,14},.power={208,6,264,144,14},
    .heat={208,156,208,63,12},.gear={422,156,50,63,12},
    .gauge={12,73,170,7},.percent={10,23,96},.capacity={99,50,84},
    .watts={99,23,84},.voltage={4,84,88},.current={97,84,88},
    .draw_charge=meter_rail,
    .total={{6,24,122},{137,24,122}},.total_font=&meter_32,
    .tag={{12,8},{144,8}},.tag_radius=5,
    .trace={{14,65},{146,65}},.trace_height=30,
    .divider={132,13,1,84},.record={128,6},
    .port_background=meter_cards,.port_radius=12,
    .port={.direction={32,8,31},.protocol={64,8,47},.power_y=28,.electrical_y=62}
};
