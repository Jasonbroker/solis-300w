// A topology, not a Sankey diagram. The shared rail deliberately doesn't
// attribute energy from one input to a particular output or to battery losses.
static struct {
    lv_obj_t *total[2],*names[2],*rail,*title,*value,*mode,*detail,*level;
    lv_obj_t *node[4],*tag[4],*watts[4],*meta[4],*hint;
    int8_t stem[5];  // 0 disconnected/unknown, +1 up, -1 down
    uint8_t soc;
} bus_ui;
static void bus_line(lv_draw_ctx_t *ctx,int x,int y,int x2,int y2,int color,int width){
    lv_draw_line_dsc_t line;
    lv_draw_line_dsc_init(&line);
    line.color=sol(color);line.width=width;
    line.round_start=line.round_end=1;
    lv_point_t a={x,y},b={x2,y2};
    lv_draw_line(ctx,&line,&a,&b);
}
static void bus_draw(lv_event_t *e){
    lv_draw_ctx_t *ctx=lv_event_get_draw_ctx(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target(e),&a);
    int y=a.y1+25;
    int first=480,last=0;
    for(int i=0;i<5;i++)if(bus_ui.stem[i]){
        int x=a.x1+(i==4?240:65+117*i);
        first=LV_MIN(x,first);last=LV_MAX(x,last);
    }
    if(last>first)bus_line(ctx,first,y,last,y,LINE,3);
    for(int i=0;i<5;i++){
        int d=bus_ui.stem[i];
        if(!d)continue;
        int x=a.x1+(i==4?240:65+117*i);
        int end=i==4?a.y1+2:a.y2-2;
        int tip=(y+end)/2-4*d;
        int c=i==4?(d>0?GREEN:DANGER):d>0?AMBER:GREEN;
        bus_line(ctx,x,y,x,end,c,3);
        bus_line(ctx,x,tip,x-5,tip+5*d,c,3);
        bus_line(ctx,x,tip,x+5,tip+5*d,c,3);
        bus_line(ctx,x,y,x+1,y,c,6);
    }
}
static void bus_battery(lv_event_t *e){
    lv_draw_ctx_t *ctx=lv_event_get_draw_ctx(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target(e),&a);
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.radius=3;d.bg_color=sol(SUB);
    a.x2-=3;
    lv_draw_rect(ctx,&d,&a);
    bus_line(ctx,a.x2+2,a.y1+5,a.x2+2,a.y2-5,SUB,2);
    a.x1+=2;a.y1+=2;a.x2-=2;a.y2-=2;
    d.radius=1;d.bg_color=sol(PANEL);
    lv_draw_rect(ctx,&d,&a);
    if(bus_ui.soc>0 && bus_ui.soc<=100){
        int w=lv_area_get_width(&a);
        a.x2=a.x1+LV_MAX(1,(w*bus_ui.soc+50)/100)-1;
        d.bg_color=sol(bus_ui.soc<=15?RED:bus_ui.soc<=30?AMBER:WATER);
        lv_draw_rect(ctx,&d,&a);
    }
}
static void bus_watts(lv_obj_t *o,int tone,uint32_t mw){
    char text[26];
    unsigned n=(mw+50u)/100u;
    if(n>=1000)snprintf(text,sizeof text,"%uW",(n+5)/10);
    else snprintf(text,sizeof text,"%u.%uW",n/10,n%10);
    bq_text(o,tone,text);
}
static void bus_refresh(void){
    energy_bus v;
    energy_bus_read(view_ticks(),&v);
    char buf[80];
    char names[2][32]={{0}};
    int8_t stem[5]={0};
    for(int i=0;i<4;i++){
        energy_lane *s=&v.lane[i];
        bool internal=s->port==E_INTERNAL;
        bool active=s->valid && s->kind;
        bool in=s->kind==FLOW_IN;
        // Dim an idle tile, but keep its history and touch area available.
        lv_obj_t *tile=lv_obj_get_parent(bus_ui.node[i]);
        lv_color_t base=sol(active?PANEL:INSET);
        if(lv_obj_get_style_bg_color(tile,LV_PART_MAIN|LV_STATE_DEFAULT).full!=base.full &&
           !lv_obj_has_state(tile,LV_STATE_PRESSED))lv_obj_set_style_bg_color(tile,base,0);
        bq_text(bus_ui.node[i],active?INK:SUB,where(s->port));
        if(active && !internal){
            stem[i]=in?1:-1;
            char *p=names[in?0:1];
            const char *id=s->port<=E_USB3?((const char*[]){"C1","C2","C3"})[i]:where(s->port);
            size_t n=strlen(p);
            snprintf(p+n,sizeof names[0]-n,"%s%s",n?" + ":"",id);
        }
        bq_text(bus_ui.tag[i],!active||internal?SUB:in?AMBER:GREEN,
           internal?ET("内置","內建","Pack"):active?(in?"IN":"OUT"):"");
        if(!s->valid){
            bq_text(bus_ui.watts[i],SUB,"--");
            bq_text(bus_ui.meta[i],SUB,ET("缺测","缺測","No data"));
        }else if(!active){
            bq_text(bus_ui.watts[i],SUB,"IDLE");
            bq_text(bus_ui.meta[i],SUB,s->mv?ET("已连接","已連接","Attached"):ET("无电流","無電流","No current"));
        }else{
            bus_watts(bus_ui.watts[i],INK,((uint32_t)s->mv*s->ma+500)/1000);
            unsigned mv=(s->mv+50)/100,ma=(s->ma+5)/10;
            snprintf(buf,sizeof buf,"%u.%uV  %u.%02uA",mv/10,mv%10,ma/100,ma%100);
            bq_text(bus_ui.meta[i],SUB,internal?(in?ET("电池放出","電池放出","Discharging"):
                                    ET("电池充入","電池充入","Charging")):buf);
        }
    }
    for(int i=0;i<2;i++){
        // If any external lane is unobserved neither total is known.
        if(v.unknown)bq_text(bus_ui.total[i],SUB,"--");
        else bus_watts(bus_ui.total[i],INK,i?v.out_mw:v.in_mw);
        if(strlen(names[i])>15){
            snprintf(names[i],sizeof names[i],ET("%u 路","%u 路","%u ports"),i?v.out_count:v.in_count);
        }
        bq_text(bus_ui.names[i],SUB,names[i][0]?names[i]:v.unknown?"--":ET("无","無","None"));
    }
    bool desk=g_sys_config.power_type_idx==2;
    bool ok=v.pack_valid&&!desk;
    uint8_t soc=ok?v.soc:UNKNOWN_SOC;
    if(soc!=bus_ui.soc){bus_ui.soc=soc;lv_obj_invalidate(bus_ui.level);}
    visibility(bus_ui.level,soc<=100);
    if(soc<=100)snprintf(buf,sizeof buf,"%u%%",soc);
    else snprintf(buf,sizeof buf,"%s",ET("电池","電池","Pack"));
    bq_text(bus_ui.title,INK,desk?ET("桌充","桌充","Desk"):buf);
    bq_text(bus_ui.mode,SUB,desk?"":supply(v.source));
    if(desk && !v.unknown){
        unsigned n=v.in_count+v.out_count;
        snprintf(buf,sizeof buf,"%u / %u",n,v.lane[3].port==E_INTERNAL?3u:4u);
        bq_text(bus_ui.value,n?INK:SUB,buf);
        bq_text(bus_ui.detail,SUB,ET("在用端口","使用中連接埠","Ports in use"));
    }else if(!ok){
        bq_text(bus_ui.value,SUB,"--");
        bq_text(bus_ui.detail,SUB,desk?ET("只统计端口","僅統計連接埠","Ports only"):
            ET("等待电池读数","等待電池讀數","Awaiting battery"));
    }else{
        // Positive current flows up into the pack. Keep estimates explicit.
        unsigned ma=(v.pack_ma>=0?v.pack_ma:-v.pack_ma)+5u;
        unsigned mv=(v.pack_mv+5u)/10u;
        stem[4]=v.pack_ma>50?1:v.pack_ma< -50?-1:0;
        bus_watts(bus_ui.value,stem[4]>0?GREEN:stem[4]<0?INK:SUB,v.pack_mw);
        ma/=10;
        snprintf(buf,sizeof buf,"%s  %u.%02uV  %u.%02uA",
                 stem[4]>0?ET("充电","充電","In"):stem[4]<0?ET("放电","放電","Out"):ET("空闲","閒置","Idle"),
                 mv/100,mv%100,ma/100,ma%100);
        bq_text(bus_ui.detail,stem[4]?INK:SUB,buf);
    }
    if(memcmp(stem,bus_ui.stem,sizeof stem)){
        memcpy(bus_ui.stem,stem,sizeof stem);
        lv_obj_invalidate(bus_ui.rail);
    }
    const char *hint=v.unknown?ET("端口数据不全，暂不显示合计","連接埠資料不全，暫不顯示合計","Missing port data · Totals paused"):
        desk?ET("桌充模式只统计端口，点端口看记录","桌充模式只統計連接埠，點連接埠看記錄",
                "Desk mode · Tap a port for history"):
        v.lane[3].port==E_INTERNAL?ET("XT30 作内置电池，不重复计入端口合计","XT30 作內建電池，不重複計入連接埠合計",
                                    "Internal XT30 excluded from port totals"):
        ET("点端口看记录，点电池看本轮充放电","點連接埠看記錄，點電池看本輪充放電",
           "Tap a port for history or the battery for totals");
    bq_text(bus_ui.hint,v.unknown?AMBER:SUB,hint);
}
static void bus_build(void){
    memset(&bus_ui,0,sizeof bus_ui);
    lv_obj_t *p=use.sheet;
    for(int i=0;i<2;i++){
        lv_obj_t *o=box(p,8+330*i,54,134,103,12,PANEL);
        et(o,4,10,126,&meter_14,i?GREEN:AMBER,i?"OUT":"IN",1);
        bus_ui.total[i]=et(o,2,32,130,&meter_28,INK,"",1);
        bus_ui.names[i]=et(o,2,74,130,&meter_14,SUB,"",1);
    }
    lv_obj_t *b=report_key(p,148,54,184,103,PANEL,use_click,(void*)50);
    bus_ui.level=box(b,13,13,26,14,0,PANEL);
    lv_obj_add_event_cb(bus_ui.level,bus_battery,LV_EVENT_DRAW_MAIN,NULL);
    bus_ui.title=et(b,43,10,48,&meter_14,INK,"",0);
    bus_ui.mode=et(b,77,10,82,&meter_14,SUB,"",2);
    et(b,161,12,20,&lv_font_montserrat_14,SUB,LV_SYMBOL_RIGHT,1);
    bus_ui.value=et(b,4,32,176,&meter_28,INK,"",1);
    bus_ui.detail=et(b,1,74,182,&meter_14,SUB,"",1);
    bus_ui.rail=box(p,0,157,480,50,0,PAPER);
    lv_obj_add_event_cb(bus_ui.rail,bus_draw,LV_EVENT_DRAW_MAIN,NULL);
    for(int i=0;i<4;i++){
        lv_obj_t *o=report_key(p,9+i*117,207,112,83,PANEL,use_click,(void*)(uintptr_t)(51+i));
        bus_ui.node[i]=et(o,9,8,50,&meter_14,INK,"",0);
        bus_ui.tag[i]=et(o,54,8,37,&meter_14,SUB,"",2);
        et(o,92,10,17,&lv_font_montserrat_14,SUB,LV_SYMBOL_RIGHT,1);
        bus_ui.watts[i]=et(o,1,29,110,&meter_24,INK,"",1);
        bus_ui.meta[i]=et(o,0,58,112,&meter_14,SUB,"",1);
    }
    bus_ui.hint=et(p,8,295,464,&meter_14,SUB,"",1);
    bus_refresh();
}
