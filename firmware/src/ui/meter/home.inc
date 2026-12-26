// The dial and the plots only redraw when the corresponding value changes.
// The same 60 samples and common scale drive both histories.
static void meter_dial(lv_event_t *e){
    lv_draw_ctx_t *ctx=lv_event_get_draw_ctx(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target(e),&a);
    lv_point_t center={a.x1+41,a.y1+41};
    lv_draw_arc_dsc_t arc;
    lv_draw_arc_dsc_init(&arc);
    arc.rounded=1;
    arc.width=6;
    arc.color=sol(LINE);
    lv_draw_arc(ctx,&arc,&center,39,129,51);
    if(!charge || charge>100)return;
    arc.color=sol(charge<=15?RED:charge<=30?AMBER:WATER);
    lv_draw_arc(ctx,&arc,&center,39,129,(129+(charge*282+50)/100)%360);
    if(!meter_charging)return;
    lv_draw_line_dsc_t mark;
    lv_draw_line_dsc_init(&mark);
    mark.color=arc.color;
    mark.width=3;
    mark.round_start=mark.round_end=1;
    static const int8_t flash[][2]={{2,-6},{-3,0},{3,0},{-2,6}};
    for(int i=0;i<3;i++){
        lv_point_t p={center.x+flash[i][0],center.y+26+flash[i][1]};
        lv_point_t q={center.x+flash[i+1][0],center.y+26+flash[i+1][1]};
        lv_draw_line(ctx,&mark,&p,&q);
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
        d.bg_color=sol(PANEL);
        lv_draw_rect(ctx,&d,&tile);
        if(connected[i] && direction[i]<2){
            int left=i==3?61:32;
            lv_area_t badge={x+left,a.y1+7,x+left+(i==3?45:29),a.y1+25};
            d.radius=5;
            d.bg_color=lv_color_mix(sol(direction[i]?AMBER:GREEN),sol(PANEL),40);
            lv_draw_rect(ctx,&d,&badge);
        }
        if(!connected[i]){
            // A recessed connector outline makes an idle slot identifiable.
            lv_area_t slot={x+43,a.y1+12,x+72,a.y1+22};
            d.radius=i<3?6:3;
            d.bg_color=sol(SUB);
            lv_draw_rect(ctx,&d,&slot);
            slot.x1+=2;slot.x2-=2;slot.y1+=2;slot.y2-=2;
            d.bg_color=sol(PANEL);
            lv_draw_rect(ctx,&d,&slot);
            d.bg_color=sol(SUB);
            if(i<3){
                slot.x1+=6;slot.x2-=6;slot.y1+=3;slot.y2-=2;
                lv_draw_rect(ctx,&d,&slot);
            }else for(int side=0;side<2;side++){
                lv_area_t pin={x+49+side*13,a.y1+15,x+53+side*13,a.y1+19};
                lv_draw_rect(ctx,&d,&pin);
            }
        }
    }
}

static const home_page meter_home={
    .battery={8,6,194,213,14},.power={208,6,264,144,14},
    .heat={208,156,208,63,12},.gear={422,156,50,63,12},
    .gauge={5,2,82,82},.percent={5,28,82},.capacity={90,53,100},
    .watts={89,16,102},.voltage={4,85,88},.current={97,85,88},
    .draw_charge=meter_dial,
    .total={{6,25,122},{137,25,122}},.total_font=&meter_32,
    .tag={{12,8},{144,8}},.tag_radius=5,
    .trace={{14,66},{146,66}},.trace_height=29,
    .divider={132,13,1,84},.record={128,103},
    .port_background=meter_cards,.port_radius=12,
    .port={.direction={33,8,29},.protocol={63,8,47},.power_y=29,.electrical_y=63}
};
