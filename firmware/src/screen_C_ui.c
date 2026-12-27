#include "screen_C_ui.h"
#include "src/draw/sw/lv_draw_sw_blend.h"
#include "BQ40Z80.h"
#include <string.h>
#include <stdio.h>
#ifndef SOLIS_NO_CONFIG
#include "sys_config.h"
#endif
screen_C_ui_t g_scui;
#include "solis.h"
#include "bms_link.h"
#include "wall_clock.h"
#include "xt30.h"
#include "usb_upgrade.h"
#include "home_icons.h"
#include "ui/meter/trace.h"

// Reuse SDK advances and kerning. LVGL falls back to the original font for
// spaces, symbols and characters outside the precomputed dashboard subset.
enum { HOME_FONT_LIMIT = 0xb0 + 1 };  // through U+00B0 (degree)
typedef struct {
    const uint8_t *pixels;
    uint16_t offset[HOME_FONT_LIMIT];
} home_masks_t;

static bool home_dsc(const lv_font_t *f, lv_font_glyph_dsc_t *g, uint32_t cp, uint32_t next){
    const home_masks_t *m=f->dsc;
    const lv_font_t *base=f->fallback;
    if(cp>=HOME_FONT_LIMIT || !m->offset[cp] || !base->get_glyph_dsc(base,g,cp,next))return false;
    g->box_w+=2;
    g->box_h+=2;
    g->ofs_x--;
    g->ofs_y--;
    return true;
}

static const uint8_t *home_bitmap(const lv_font_t *f,uint32_t cp){
    const home_masks_t *m=f->dsc;
    return cp<HOME_FONT_LIMIT && m->offset[cp] ? m->pixels+m->offset[cp] : NULL;
}

#include "home_fonts.h"
#ifdef SOLIS_PANEL
#include "meter_font.h"
#include "ui/meter/colors.inc"
#endif
#include "palette565.h"
#if SOLIS_DEV_MODE
static unsigned surface=SOLIS_VIVID;
#else
static const unsigned surface=SOLIS_IVORY;
#endif
unsigned solis_surface(void){return surface;}

#if SOLIS_DEV_MODE
// Literal 392491f LVGL output. Never apply the other themes' gains twice.
static const uint16_t daylight[COUNT]={
 [PAPER]=0xef3a,[PANEL]=0xffdd,[INK]=0x3144,[SUB]=0x730a,[LINE]=0xe6b8,
 [GREEN]=0x5326,[AMBER]=0xaa44,[SOFT]=0xf696,[ACTION]=0xb245,[WARN]=0x81e5,
 [WHITE]=0xffde,[DANGER]=0xa9a5,[INSET]=0xf75a,[ACCENT]=0xb244,
 [WATER]=0xae31,[GOLD]=0xfe2a,[RED]=0xfc6e
};
static unsigned white_index;
static const uint16_t whites[SOLIS_WHITES]={0xff7b,0xff1a,0xfeb9,0xff18,0xfeb6,0xfe55};
unsigned solis_white_index(void){return white_index;}
lv_color_t solis_white_sample(unsigned i){
 return (lv_color_t){.full=whites[i<SOLIS_WHITES?i:0]};
}
lv_color_t solis_native(unsigned variant,int role){
 if(variant==SOLIS_IVORY)return (lv_color_t){.full=palette565[base565[SOLIS_CLAY]][role]};
 uint16_t c=daylight[role];
 if(variant!=SOLIS_ORIGINAL){
    switch(role){
      case PAPER: c=(variant==SOLIS_VIVID?0xeef9:0xeed7);break;
      case PANEL: c=whites[white_index];break;
      case INSET: c=0xf77b;break;
      case SOFT:  c=0xff19;break;
      case GREEN: c=0x4b25;break;
      case AMBER: c=0xb243;break;
      case ACCENT:c=0xba43;break;
      case WATER: c=0xa630;break;
      case GOLD:  c=0xfe29;break;
      case RED:   c=0xfc4d;break;
    }
 }
 return (lv_color_t){.full=c};
}
#endif
// Storage codes are independent of the order in the two-row picker.
static const uint8_t theme_codes[SOLIS_THEMES]={
 [SOLIS_DAY]=0xd2, [SOLIS_CLAY]=0xd6, [SOLIS_APRICOT]=0xd7, [SOLIS_WHEAT]=0xd8,
 [SOLIS_GRAPHITE]=0xd3, [SOLIS_WALNUT]=0xd4, [SOLIS_CARBON]=0xd9, [SOLIS_DUNE]=0xda
};
static solis_theme_t selected;
#include "ui/apple/colors.inc"
static ui_style_id style_id;
static bool night;
ui_style_id solis_style(void){return style_id;}
bool solis_night(void){return night;}
#ifndef SOLIS_NO_CONFIG
// Use the two unused V7 alignment bytes. Keep the original palette code at
// reserved_future[16] so going back to Classic also restores its calibration.
static uint8_t style_code(void){
 const uint8_t *tag=g_sys_config.reserved_sleep;
#ifdef SOLIS_PANEL
 if(tag[0]=='U' && (tag[1]==6 || tag[1]==7))return tag[1];
 // An unconfigured unit opens on the instrument dashboard. Preserve the
 // previous layout and calibrated palette whenever either was selected.
 uint8_t code=g_sys_config.reserved_future[16];
 if((!tag[0] && !tag[1]) || (tag[0]==255 && tag[1]==255))
    if(!code || code==255)return 7;
#endif
 return tag[0]=='U' && tag[1]<=3 ? tag[1] : 0;
}
#endif
solis_theme_t solis_theme(void){return selected;}
// The host quantizes colors at build time. No framebuffer pass or LCD changes.
#if LV_COLOR_DEPTH != 16 || LV_COLOR_16_SWAP
#error "Solis requires native RGB565"
#endif
const solis_balance_t solis_default_balance={4,3};
static solis_balance_t balance;
static unsigned active_row;
#if SOLIS_DEV_MODE
static lv_color_t daylight_preview[COUNT];
#endif

#ifdef SOLIS_SIM
static uint8_t pack_balance(solis_balance_t b){
 return display_slot(b.blue,b.green,false);
}
#endif
static solis_balance_t unpack_balance(uint8_t code){
 int blue=(code>>3)&7, green=code&7;
 if(!(code&0x80) || blue>6 || green>6)return solis_default_balance;
 return (solis_balance_t){blue,green};
}
solis_balance_t solis_get_balance(void){return balance;}

#if SOLIS_DEV_MODE
static lv_color_t to565(uint32_t rgb,solis_balance_t b){
 // Q8 gains. Attenuate the dominant channels instead of clipping highlights.
 unsigned r=(rgb>>16)&255, g=(rgb>>8)&255, blue=rgb&255;
 r*=256;
 g*=256-13*b.green;
 blue*=256-13*b.blue;
 const unsigned scale=255*256;
 unsigned r5=(r*31+scale/2)/scale;
 unsigned g6=(g*63+scale/2)/scale;
 unsigned b5=(blue*31+scale/2)/scale;
 return (lv_color_t){.full=(r5<<11)|(g6<<5)|b5};
}

lv_color_t solis_gray(unsigned value,solis_balance_t draft){
 return to565(value*0x010101u,draft);
}
#endif
static unsigned palette_row(solis_theme_t theme,solis_balance_t b){
 return base565[theme]+(theme==SOLIS_CLAY?0:7u*b.blue+b.green);
}
static void refresh_palette(void){
 active_row=palette_row(selected,balance);
#if SOLIS_DEV_MODE
 for(int i=0;i<COUNT;i++)daylight_preview[i]=solis_native(surface,i);
#endif
}
#if SOLIS_DEV_MODE
lv_color_t solis_sample(int role,solis_balance_t draft){
 if(selected==SOLIS_CLAY)return daylight_preview[role];
 return (lv_color_t){.full=palette565[palette_row(selected,draft)][role]};
}
#endif
lv_color_t solis_swatch(solis_theme_t theme,int i){
#if SOLIS_DEV_MODE
 if(theme==SOLIS_CLAY)return daylight_preview[i];
#endif
 return (lv_color_t){.full=palette565[palette_row(theme,balance)][i]};
}

static bool is_dark(void){return style_id!=UI_CLASSIC?night:selected>=SOLIS_GRAPHITE;}
lv_color_t solis_input_color(solis_theme_t theme,unsigned variant){
 // Use the lighter orange only for the large wattage and its previews.
 if(theme==SOLIS_CLAY){
#if SOLIS_DEV_MODE
  if(variant!=SOLIS_IVORY)return solis_native(variant,ACCENT);
#endif
  return (lv_color_t){.full=0xcb22};
 }
 return solis_swatch(theme,theme==SOLIS_APRICOT || theme==SOLIS_WHEAT ? ACCENT : INK);
}
static bool custom_white(uint8_t code){
 return ((code&0xf0)==0xb0 || (code&0xf0)==0xc0) && (code&15)>0 && (code&15)<SOLIS_WHITES;
}
static bool fixed_surface_code(uint8_t code){
 return code==0xe0 || code==0xe2 || code==0xe3;
}
static solis_theme_t decode_theme(uint8_t stored)
{
    if(custom_white(stored) || fixed_surface_code(stored))return SOLIS_CLAY;
    if(stored==0xd5)return SOLIS_GRAPHITE; // Retired dark theme
    for(int i=0;i<SOLIS_THEMES;i++)if(stored==theme_codes[i])return (solis_theme_t)i;
    return SOLIS_DAY;
}
static lv_style_t bg[COUNT],fg[COUNT];
static lv_obj_t *orb,*home,*metrics,*ports;
// One continuous, rounded arrow. Keep the full touch target even at rest.
void solis_back(lv_obj_t *parent,lv_event_cb_t cb,int x,int y,int w,int h){
 static const lv_point_t path[]={{10,1},{2,9},{10,17},{2,9},{22,9}};
 lv_obj_t *btn=lv_obj_create(parent);
 lv_obj_remove_style_all(btn);
 lv_obj_clear_flag(btn,LV_OBJ_FLAG_SCROLLABLE);
 lv_obj_set_pos(btn,x,y);lv_obj_set_size(btn,w,h);
 lv_obj_set_style_radius(btn,14,0);
 lv_obj_set_style_bg_color(btn,sol(SOFT),0);
 lv_obj_set_style_bg_opa(btn,LV_OPA_COVER,LV_STATE_PRESSED);
 lv_obj_t *arrow=lv_line_create(btn);
 lv_line_set_points(arrow,path,solis_controls()->back_points);
 lv_obj_set_style_line_width(arrow,3,0);
 lv_obj_set_style_line_rounded(arrow,true,0);
 lv_obj_set_style_line_color(arrow,sol(solis_controls()->back_role),0);
 lv_obj_clear_flag(arrow,LV_OBJ_FLAG_CLICKABLE);
 lv_obj_center(arrow);
 lv_obj_add_event_cb(btn,cb,LV_EVENT_CLICKED,NULL);
}
lv_obj_t *solis_switch(lv_obj_t *parent){
 lv_obj_t *sw=lv_switch_create(parent);
 // The LVGL theme animates the indicator separately, even with zero knob time.
 lv_obj_remove_style(sw,NULL,LV_PART_INDICATOR|LV_STATE_ANY);
 lv_obj_set_style_radius(sw,LV_RADIUS_CIRCLE,LV_PART_INDICATOR);
 lv_obj_set_style_anim_time(sw,0,0);
 lv_obj_set_style_bg_color(sw,sol(LINE),0);
 lv_obj_set_style_bg_color(sw,sol(ACTION),LV_STATE_CHECKED);
 lv_obj_set_style_bg_color(sw,sol(ACTION),LV_PART_INDICATOR|LV_STATE_CHECKED);
 lv_obj_set_style_bg_opa(sw,LV_OPA_COVER,LV_PART_INDICATOR|LV_STATE_CHECKED);
 lv_obj_set_style_bg_color(sw,sol(WHITE),LV_PART_KNOB);
 return sw;
}
static bool initialized;
static uint8_t direction[4],connected[4];
lv_color_t sol(int i){
#ifdef SOLIS_PANEL
 if(meter_style())return meter_color(night,i);
#endif
 if(style_id==UI_APPLE)return solis_apple_color(night,i);
#if SOLIS_DEV_MODE
 if(selected==SOLIS_CLAY)return daylight_preview[i];
#endif
 return (lv_color_t){.full=palette565[active_row][i]};
}
// These constructors own a new leaf on the GUI task. LVGL itself
// toggles this global switch in lv_obj_class_init_obj, so never create
// children or invoke application callbacks while it is disabled.
static inline void leaf_begin(void){
#if defined(SOLIS_SERVICES) || (defined(SOLIS_DEV_SLOT) && defined(SOLIS_SIM))
 lv_obj_enable_style_refresh(false);
#endif
}
static inline void leaf_commit(lv_obj_t *o){
#if defined(SOLIS_SERVICES) || (defined(SOLIS_DEV_SLOT) && defined(SOLIS_SIM))
 lv_obj_enable_style_refresh(true);
 lv_obj_refresh_style(o,LV_PART_ANY,LV_STYLE_PROP_ANY);
#else
 (void)o;
#endif
}
static lv_obj_t *box(lv_obj_t*p,int x,int y,int w,int h,int radius,int c){
 lv_obj_t*o=lv_obj_create(p);
 leaf_begin();
 lv_obj_remove_style_all(o);
 lv_obj_clear_flag(o,LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE);
 lv_obj_set_pos(o,x,y);lv_obj_set_size(o,w,h);
 lv_obj_add_style(o,&bg[c],0);lv_obj_set_style_radius(o,radius,0);
 lv_obj_set_style_bg_opa(o,255,0);
 leaf_commit(o);
 return o;
}
static lv_obj_t *text_leaf(lv_obj_t*p,int x,int y,int w,const lv_font_t *font,int c,const char*s,int align,bool single_line){
 lv_obj_t*o=lv_label_create(p);
 leaf_begin();
 lv_obj_set_pos(o,x,y);
 if(single_line)lv_obj_set_size(o,w,font->line_height);
 else lv_obj_set_width(o,w);
 lv_label_set_long_mode(o,LV_LABEL_LONG_CLIP);
 lv_obj_set_style_text_font(o,font,0);
 lv_obj_set_style_text_align(o,align==2?LV_TEXT_ALIGN_RIGHT:align?LV_TEXT_ALIGN_CENTER:LV_TEXT_ALIGN_LEFT,0);
 lv_obj_add_style(o,&fg[c],0);
 leaf_commit(o);
 lv_label_set_text(o,s);
 return o;
}
static lv_obj_t *txt(lv_obj_t*p,int x,int y,int w,int size,int c,const char*s,int align){
 const lv_font_t *f=size==30?&lv_font_OPPO_30:size==16?&home_OPPO_16:size==10?&lv_font_CJK_10:&home_OPPO_12;
 return text_leaf(p,x,y,w,f,c,s,align,false);
}
static lv_obj_t *glyph(lv_obj_t *parent,int x,int y,const lv_img_dsc_t *mask,int role){
 lv_obj_t *o=lv_img_create(parent);
 lv_img_set_src(o,mask);
 lv_obj_set_style_img_recolor_opa(o,LV_OPA_COVER,0);
 lv_obj_set_pos(o,x,y);
 lv_obj_clear_flag(o,LV_OBJ_FLAG_CLICKABLE);
 lv_obj_add_style(o,&fg[role],0);
 return o;
}
extern volatile uint8_t g_bq_cb_active;
static lv_obj_t *cell_strip, *cell_value[6], *spread_mark;
static lv_obj_t *fallback, *bq_status, *health_label, *cycles, *estimated;
static int32_t pack_ma;
static uint16_t home_xt30_mv;
static bool pack_missing;
static unsigned charge=101;
#ifdef SOLIS_SERVICES
#include "acquisition.h"
#include "FreeRTOS.h"
#include "task.h"
static int16_t cell_snapshot[6];
static void sync_cells(void)
{
    acq_snapshot s;
    acquisition_copy(GAUGE,&s);
    bool valid=(s.valid&BQ_CELLS_MV) && xTaskGetTickCount()-s.last_ms[17]<=3000;
    for(unsigned i=0;i<6;i++)cell_snapshot[i]=valid?s.value.gauge.cells[i]:-1;
}
#else
#define cell_snapshot g_bq_cell_mv
#endif
#if defined(SOLIS_BETA) || defined(SOLIS_SIM)
#define BQ_DETAILS 1
#include "soc.h"
#include "bq_details.inc"
#ifdef SOLIS_PANEL
#include "ui/incidents.inc"
#include "ui/meter/energy.inc"
#include "dc_ctrl.h"
#include "input_ctrl.h"
static lv_obj_t *meter_shortcut[3],*meter_caption[2],*home_time,*meter_names[2];
enum { METER_SHADES=6 };
static lv_color_t meter_fill[3][METER_SHADES];
static lv_obj_t *meter_state,*meter_eta,*meter_mark,*meter_avg,*meter_cycles;
static lv_obj_t *meter_reconnect,*meter_reconnect_text;
static void open_gauge_settings(lv_event_t *e){
    (void)e;
    solis_bq_page();
}
static language_t meter_language;
static void meter_routes(void);
static void meter_words(void){
    meter_language=language_get();
    home_text(meter_caption[0],solis_tr("流向","流向","Flow"));
    home_text(meter_caption[1],solis_tr("日志","日誌","Log"));
    home_text(meter_avg,meter_style()?solis_tr("平均电压","平均電壓","Cell avg"):"Cell avg");
    home_text(meter_cycles,meter_style()?solis_tr("循环次数","循環次數","Cycles"):"Cycles");
    home_text(meter_reconnect_text,solis_tr("保护板设置","保護板設定","BMS settings"));
}
// Direction comes from the pack, even when one port is charging and two
// are discharging. An unavailable estimate must never look like a deadline.
static void meter_battery(bool in,bool out,bool online,int wireless,int cells){
    char buf[48]="";
    int role=pack_missing?SUB:in?GREEN:out?DANGER:SUB;
    lv_color_t color=sol(role);
    if(lv_obj_get_style_bg_color(meter_mark,0).full!=color.full)
        lv_obj_set_style_bg_color(meter_mark,color,0);
    const char *state=pack_missing?solis_tr("电池","電池","Battery"):
        in?solis_tr("充电中","充電中","Charge"):out?solis_tr("放电中","放電中","In use"):
        charge==100?solis_tr("已充满","已充滿","Full"):solis_tr("待机","待機","Idle");
    bq_text(meter_state,INK,state);
    if(!pack_missing && (in||out) && eta_minutes && eta_minutes<65535){
        unsigned m=eta_minutes;
        char span[20];
        if(m>=6000)snprintf(span,sizeof span,"%ud%02uh",m/1440,m/60%24);
        else if(m>=60)snprintf(span,sizeof span,"%uh%02um",m/60,m%60);
        else snprintf(span,sizeof span,"%um",m);
        snprintf(buf,sizeof buf,in?solis_tr("%s 充满","%s 充滿","Full in %s"):
                                    solis_tr("可用 %s","可用 %s","%s left"),span);
    }else if(pack_missing)strcpy(buf,solis_tr("暂无读数","暫無讀數","No data"));
    else if(in||out)strcpy(buf,solis_tr("时间待估","時間待估","No ETA"));
    else if(online)strcpy(buf,wireless?"BLE":"BQ40Z80");
    bq_text(meter_eta,SUB,buf);
    if(online && cells>=2)snprintf(buf,sizeof buf,"%s %dS",wireless?"BT":"BQ",cells);
    else if(!online)strcpy(buf,!pack_missing && !wireless && g_sys_config.bq_connected?
        solis_tr("估算","估算","Est."):solis_tr("配置","設定","Config"));
    else strcpy(buf,wireless?"BT":"BQ");
    bq_text(flow_text,INK,buf);
}
#endif
static lv_obj_t *id_label[6];
static int home_span;
static void place_home_cells(int n){
    // Geometry only changes with the pack or the skin. Leave all the
    // labels in place during ordinary voltage updates.
    if(home_span==n)return;
    home_span=n;
    for(int i=0;i<6;i++){
        visibility(id_label[i],i<n);visibility(cell_value[i],i<n);
        if(i>=n)continue;
#ifdef SOLIS_PANEL
        if(meter_style())lv_obj_set_style_text_font(cell_value[i],n<=4?&meter_14:&meter_12,0);
#endif
        if(n<=3){
            int w=174/n,x=w*i;
            lv_obj_set_pos(id_label[i],x,9);lv_obj_set_width(id_label[i],w);
            lv_obj_set_pos(cell_value[i],x,33);lv_obj_set_width(cell_value[i],w);
        }else{
            bool four=meter_style() && n==4;
            int x=(meter_style()?8:5)+87*(i%2),y=four?7+(i/2)*30:1+(i/2)*20;
            lv_obj_set_pos(id_label[i],x,y);lv_obj_set_width(id_label[i],20);
            lv_obj_set_pos(cell_value[i],x+21,y-four);lv_obj_set_width(cell_value[i],56);
        }
    }
}
#ifdef SOLIS_PANEL
// Ranking is informational. A low rank alone isn't a protection event.
static int8_t cell_rank[6];
static void rank_marks(lv_event_t *e){
    if(!meter_style())return;
    lv_draw_ctx_t *ctx=lv_event_get_draw_ctx(e);
    for(int i=0;i<6;i++)if(cell_rank[i] && !lv_obj_has_flag(id_label[i],LV_OBJ_FLAG_HIDDEN)){
        lv_area_t a;
        lv_obj_get_coords(id_label[i],&a);
        int x=a.x1+(lv_area_get_width(&a)>24?lv_area_get_width(&a)/2-15:-4);
        int d=cell_rank[i],y=a.y1+8-d;
        // Small solid arrowhead stays legible between adjacent columns.
        int color=d>0?GREEN:SUB;
        for(int j=0;j<3;j++)
            bus_line(ctx,x-j,y+j*d,x+j+1,y+j*d,color,2);
    }
}
#endif
static void home_balance(bool on){
#ifdef SOLIS_PANEL
    if(meter_style()){
        bq_text(bal_text,on?GREEN:SUB,on?solis_tr("均衡中","均衡中","Bal. on"):
                                            solis_tr("未均衡","未均衡","Bal. off"));
        return;
    }
#endif
    bq_text(bal_text,on?GREEN:SUB,on?"BL ON":"BL OFF");
}
static void home_battery(bool online,int valid,int min,int max,int wireless,unsigned flags){
    char buf[24];
    bool in=pack_ma>50, out=pack_ma< -50;
    int count=online?(wireless?valid:bq_count()):0;
    unsigned a=pack_ma<0?-pack_ma:pack_ma;
    a=(a+5)/10;
    snprintf(buf,sizeof buf,"%u.%02uA",a/100,a%100);
    bq_text(home_current,INK,pack_missing?"--":buf);
#ifdef SOLIS_PANEL
    if(meter_style())meter_battery(in,out,online,wireless,valid==count?count:0);
    else
#endif
    {
        bq_text(flow_text,INK,pack_missing?"--":in?"IN":out?"OUT":"IDLE");
        lv_color_t color=pack_missing?sol(SUB):in?lv_color_hex(0x23b46a):out?lv_color_hex(0xea5144):sol(SUB);
        if(lv_obj_get_style_bg_color(direction_badge,0).full!=color.full)
            lv_obj_set_style_bg_color(direction_badge,color,0);
    }
    visibility(cell_strip,online);
    bool help=false;
#ifdef SOLIS_PANEL
    help=meter_style() && !online && (pack_missing || wireless);
    visibility(meter_reconnect,help);
#endif
    visibility(fallback,!online && !help);
    if(wireless && !online){
#ifdef SOLIS_PANEL
        if(meter_style())bq_text(bal_text,SUB,solis_tr("蓝牙离线","藍牙離線","BLE lost"));
        else
#endif
        bq_text(bal_text,SUB,"BLE offline");
        bq_text(cycles,INK,"--");bq_text(estimated,INK,"--");bq_text(bq_status,INK,"--");
        return;
    }
    if(!online){
#ifdef SOLIS_PANEL
        if(meter_style())bq_text(bal_text,SUB,g_sys_config.bq_connected?
            solis_tr("BQ 离线","BQ 離線","Offline"):xt30_internal()?"XT30":solis_tr("估算","估算","Estimate"));
        else
#endif
        bq_text(bal_text,SUB,g_sys_config.bq_connected?"BMS offline":"BMS off");
        bq_text(cycles,INK,pack_missing?"--":lv_label_get_text(g_scui.cap_val[2]));
        unsigned n=g_sys_config.cell_count;
        unsigned mv=xt30_internal()?home_xt30_mv:soc_get_ina226_voltage_mv();
        if(!pack_missing&&n>=2&&n<=7&&mv&&mv<65535){
            mv=(mv+n/2)/n;
            snprintf(buf,sizeof buf,"%u.%03uV",mv/1000,mv%1000);
        }else strcpy(buf,"--");
        bq_text(estimated,INK,buf);
        if(n>=2&&n<=7)snprintf(buf,sizeof buf,"%uS",n);
        else strcpy(buf,"--");
    }else{
        int n=count;
        if(!wireless)home_balance(g_bq_cb_active);
#if BMS_LINK
        else if(wireless==3){
            if(flags)home_balance(la_balancing(flags));
            else bq_text(bal_text,SUB,"--");
        }else if(wireless==BMS_ANT){
            if(flags==0 || flags==4)home_balance(flags==4);
            else bq_text(bal_text,SUB,"ANT");
        }else bq_text(bal_text,GREEN,"BQ BLE");
#else
        (void)flags;
#endif
        if(valid>=2 && valid==n)snprintf(buf,sizeof buf,"%dmV",max-min);else strcpy(buf,"--");
        place_home_cells(n);
    }
    bq_text(bq_status,INK,buf);
}
#endif

/* Cache comparison uses integer mV. Only compare actual, positive samples.
 * Keep the cells in connector order even if the ranking changes. */
static void show_cells(lv_obj_t *const value[6],
                       lv_obj_t *status, bool compact)
{
#ifdef SOLIS_SERVICES
    sync_cells();
#endif
    bool online = bq40z80_is_online();
#if BQ_DETAILS
    int wireless=0;
    unsigned flags=0;
#endif
#if BMS_LINK
    bms_info remote;
    if(bt_mode()){
        bt_copy(&remote);
        online=remote.state==BMS_LIVE;
        wireless=online?remote.id.brand:-1;
    }
    if(compact && lv_scr_act()==home){
        if(wireless==3)flags=la_display_status(&remote);
        else {
            la_clear_status();
            if(wireless==BMS_ANT)flags=(remote.aux[0]>>4)&15;
        }
    }
#endif
    int mv[6], min = 65535, max = 0, valid = 0;
    for(int i=0;i<6;i++){
#if BMS_LINK
        if(wireless)mv[i]=online?remote.cell[i]:0;
        else
#endif
        mv[i] = online ? cell_snapshot[i] : 0;
        if(mv[i]<=0)continue;
        min=LV_MIN(min,mv[i]);
        max=LV_MAX(max,mv[i]);
        valid++;
    }
#if BQ_DETAILS
    if(compact)home_battery(online,valid,min,max,wireless,flags);
    else
#endif
    {
    bool spread=compact && valid>=2 && !g_bq_cb_active;
    if(compact){
        bool was_hidden=lv_obj_has_flag(spread_mark,LV_OBJ_FLAG_HIDDEN);
        if(spread==was_hidden){
            if(spread)lv_obj_clear_flag(spread_mark,LV_OBJ_FLAG_HIDDEN);
            else lv_obj_add_flag(spread_mark,LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_x(status,spread?72:0);
            lv_obj_set_width(status,spread?103:178);
            lv_obj_set_style_text_align(status,spread?LV_TEXT_ALIGN_LEFT:LV_TEXT_ALIGN_CENTER,0);
        }
    }
    if(spread)lv_label_set_text_fmt(status,"%d mV",max-min);
    else if(!online)lv_label_set_text(status,"BQ offline");
    else if(valid<2)lv_label_set_text(status,g_bq_cb_active?"BQ  BAL":"BQ online");
    else lv_label_set_text_fmt(status,"%s  %d mV",g_bq_cb_active?"BQ  BAL":"BQ  Spread",max-min);
    }
    for(int i=0;i<6;i++){
        bool high=valid>=2 && max>min && mv[i]==max;
        bool low=valid>=2 && max>min && mv[i]==min;
        int role=high?GREEN:low?DANGER:compact?SUB:INK;
#ifdef SOLIS_PANEL
        if(meter_style()){
            if(low)role=INK;
            int rank=high?1:low?-1:0;
            if(compact && cell_rank[i]!=rank){
                cell_rank[i]=rank;
                lv_obj_invalidate(cell_strip);
            }
        }
#endif
        if(lv_obj_get_style_text_color(value[i],0).full!=sol(role).full)
            lv_obj_set_style_text_color(value[i],sol(role),0);
        char buf[16]="--";
        if(mv[i]>0)snprintf(buf,sizeof(buf),"%d.%03dV",mv[i]/1000,mv[i]%1000);
        home_text(value[i],buf);
    }
    if(!compact)return;
#if BQ_DETAILS
    return;
#endif
    if(online){
        lv_obj_clear_flag(cell_strip,LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(fallback,LV_OBJ_FLAG_HIDDEN);
    }else{
        lv_obj_add_flag(cell_strip,LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(fallback,LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(cycles,lv_label_get_text(g_scui.cap_val[2]));
        char buf[20];
        snprintf(buf,sizeof(buf),"%s%.2fA",pack_ma>0?"IN ":pack_ma<0?"OUT ":"",pack_ma<0?pack_ma/-1000.0:pack_ma/1000.0);
        lv_label_set_text(estimated,buf);
    }
}

void solis_home_cells(int32_t ma)
{
    pack_ma=ma;
#if BQ_DETAILS
    observe_session(ma);
#ifndef SOLIS_SERVICES
    if(bv.root && bq_online())bq40z80_request_cells();
#endif
#endif
    if(lv_scr_act()!=home)return;
#if BMS_LINK
    boot_selection_hint();
#endif
#ifndef SOLIS_SERVICES
    if(bq40z80_is_online())bq40z80_request_cells();
#endif
    show_cells(cell_value,bq_status,true);
}

void solis_detail_cells(lv_obj_t *const values[6],lv_obj_t *status)
{
    show_cells(values,status,false);
}

static void cell_grid(lv_obj_t *battery)
{
    lv_obj_t *inset=box(battery,8,110,178,95,10,INSET);
#if BQ_DETAILS
    direction_badge=box(inset,8,9,11,11,2,SUB);
    flow_text=txt(inset,24,6,31,12,INK,"",0);
    box(inset,55,8,1,13,0,LINE);
    bal_text=txt(inset,56,6,74,12,SUB,"",1);
    box(inset,130,8,1,13,0,LINE);
    bq_status=txt(inset,131,6,46,12,INK,"--",1);
    box(inset,8,28,162,1,0,LINE);
    cell_strip=box(inset,2,30,174,64,0,INSET);
#ifdef SOLIS_PANEL
    lv_obj_add_event_cb(cell_strip,rank_marks,LV_EVENT_DRAW_MAIN,NULL);
#endif
    fallback=box(inset,2,30,174,64,0,INSET);
#ifdef SOLIS_PANEL
    meter_avg=report_text(fallback,9,7,80,&meter_14,SUB,"Cell avg",0);
    meter_cycles=report_text(fallback,9,35,80,&meter_14,SUB,"Cycles",0);
    meter_reconnect=report_key(inset,7,36,164,52,SOFT,open_gauge_settings,NULL);
    meter_reconnect_text=report_text(meter_reconnect,5,15,131,&meter_16,ACCENT,"",1);
    report_text(meter_reconnect,134,17,23,&lv_font_montserrat_14,ACCENT,LV_SYMBOL_RIGHT,1);
    visibility(meter_reconnect,false);
#else
    txt(fallback,9,8,80,12,SUB,"Cell avg",0);
    txt(fallback,9,36,80,12,SUB,"Cycles",0);
#endif
    estimated=txt(fallback,85,6,80,16,INK,"--",2);
    cycles=txt(fallback,90,34,75,16,INK,"--",2);
    for(int i=0;i<6;i++){
        char id[5];snprintf(id,sizeof id,"C%d",i+1);
        id_label[i]=txt(cell_strip,0,0,20,12,SUB,id,1);
        cell_value[i]=txt(cell_strip,0,0,56,12,SUB,"--",1);
    }
#else
    spread_mark=glyph(inset,49,3,&spread_icon,SUB);
    lv_obj_add_flag(spread_mark,LV_OBJ_FLAG_HIDDEN);
    bq_status=txt(inset,0,5,178,12,INK,"BQ --",1);
    box(inset,10,25,158,1,0,LINE);
    cell_strip=box(inset,2,28,174,63,0,INSET);
    fallback=box(inset,2,28,174,63,0,INSET);
    txt(fallback,9,8,80,12,SUB,"Cycles",0);
    cycles=txt(fallback,90,8,75,12,INK,"--",2);
    txt(fallback,9,35,80,12,SUB,"EST",0);
    estimated=txt(fallback,65,35,100,12,INK,"--",2);
    for(int i=0;i<6;i++){
        char id[5];
        snprintf(id,sizeof(id),"C%d",i+1);
        int x=6+i%2*87, y=3+i/2*21;
        txt(cell_strip,x,y,20,12,SUB,id,0);
        cell_value[i]=txt(cell_strip,x+20,y,55,12,SUB,"--",2);
    }
#endif
}

#ifdef SOLIS_SIM
#include <assert.h>
#if BMS_LINK
void verify_balance(const char *expected){
    assert(!strcmp(lv_label_get_text(bal_text),expected));
}
#endif
void verify_cells(unsigned high_mask,unsigned low_mask,const char *summary){
    assert(strcmp(lv_label_get_text(bq_status),summary)==0);
    bool connected=bq40z80_is_online();
#if BMS_LINK
    bms_info frame;
    if(bt_mode()){bt_copy(&frame);connected=frame.state==BMS_LIVE;}
#endif
    assert(lv_obj_has_flag(cell_strip,LV_OBJ_FLAG_HIDDEN)==!connected);
    bool help=false;
#ifdef SOLIS_PANEL
    help=!lv_obj_has_flag(meter_reconnect,LV_OBJ_FLAG_HIDDEN);
    assert(!help || (!connected && meter_style()));
#endif
    assert(lv_obj_has_flag(fallback,LV_OBJ_FLAG_HIDDEN)==(connected || help));
    for(int i=0;i<6;i++){
        unsigned bit=1U<<i;
        lv_color_t expected=sol((bit&high_mask)?GREEN:(bit&low_mask)?(meter_style()?INK:DANGER):SUB);
#ifdef SOLIS_PANEL
        if(meter_style())assert(cell_rank[i]==((bit&high_mask)?1:(bit&low_mask)?-1:0));
#endif
        assert(lv_obj_get_style_text_color(cell_value[i],0).full==expected.full);
        assert(lv_obj_get_parent(cell_value[i])==cell_strip);
        assert(!lv_obj_get_style_border_width(cell_strip,0));
#if BMS_LINK
        if(bt_mode() && connected && i<frame.cells){
            char text[16];
            snprintf(text,sizeof text,"%d.%03dV",frame.cell[i]/1000,frame.cell[i]%1000);
            assert(!strcmp(lv_label_get_text(cell_value[i]),text));continue;
        }
#endif
        if(!connected||g_bq_cell_mv[i]<=0)
            assert(!strcmp(lv_label_get_text(cell_value[i]),"--"));
    }
}
void tap_cell_strip(void){
    lv_obj_update_layout(home);
    lv_point_t taps[]={{59,56},{152,48},{60,160},{172,187},{92,115}};
    for(int i=0;i<5;i++)assert(lv_indev_search_obj(home,&taps[i])==metrics);
    lv_event_send(metrics,LV_EVENT_CLICKED,NULL);
    assert(lv_scr_act()!=home);
    lv_event_send(lv_obj_get_child(lv_scr_act(),0),LV_EVENT_CLICKED,NULL);
    assert(lv_scr_act()==home);
}
#endif

enum { ORB_SIZE=82, WAVE_MS=60, WAVE_HEIGHT=5, PORT_WIDTH=116, PORT_HEIGHT=89, PORT_Y=314-PORT_HEIGHT };
typedef struct {int x,y,w,h,radius;} panel_bounds;
typedef struct {int x,y,w;} label_bounds;
typedef struct {
 label_bounds direction,protocol;
 int power_y,electrical_y;
} port_layout;
typedef struct {
 panel_bounds battery,power,heat,gear,gauge,divider;
 label_bounds percent,capacity,voltage,current,watts,total[2];
 lv_point_t tag[2],trace[2],record;
 int trace_height,tag_radius,port_radius;
 const lv_font_t *total_font;
 lv_event_cb_t draw_charge,port_background;
 bool wave;
 port_layout port;
} home_page;
static const home_page *layout;


static int phase;

#if SOLIS_DEV_MODE || defined(SOLIS_SIM)
static lv_color_t water_color(unsigned percent)
{
    lv_color_t green=sol(WATER);
    lv_color_t yellow=sol(GOLD);
    lv_color_t red=sol(RED);
    if(percent>=40) return green;
    if(percent>30) return lv_color_mix(green,yellow,(percent-30)*255/10);
    if(percent>=26) return yellow;
    if(percent>20) return lv_color_mix(yellow,red,(percent-20)*255/6);
    return red;
}

#endif
// A wave tick changes geometry only. Recompute tint when SOC or theme changes.
static lv_color_t water,air,crest,water_bottom;
static void update_water_colors(void){
    if(!layout->wave)return;
#if !SOLIS_DEV_MODE
    unsigned index=charge>100?17:charge>=40?16:charge>30?charge-24:
                   charge>=26?6:charge>20?charge-20:0;
    const uint16_t *row=water565[active_row][index];
    water.full=row[0];air.full=row[1];crest.full=row[2];water_bottom.full=row[3];
#ifdef SOLIS_SIM
    assert(water.full==(charge>100?sol(SUB):water_color(charge)).full);
    assert(air.full==lv_color_mix(water,sol(PANEL),is_dark()?66:43).full);
    assert(crest.full==lv_color_mix(water,air,124).full);
#endif
#else
    water=charge>100?sol(SUB):water_color(charge);
    air=lv_color_mix(water,sol(PANEL),is_dark()?66:43);
    crest=lv_color_mix(water,air,124);
    water_bottom=selected==SOLIS_CLAY ? lv_color_mix((lv_color_t){.full=0x1123},water,31)
                                     : is_dark()?sol(PAPER):solis_gray(24,balance);
#endif
}

static int water_level(void){return charge>100?0:(ORB_SIZE*charge+50)/100;}

static void wave_tick(lv_timer_t *timer)
{
    if(!layout->wave || lv_scr_act()!=home || !charge || charge>=100) return;
    (void)timer;
    phase=(phase+6)%360;
    lv_area_t band;
    lv_obj_get_coords(orb,&band);
    int line=band.y2+1-water_level();
    band.y1=line-WAVE_HEIGHT;
    band.y2=line+WAVE_HEIGHT-1;
    lv_obj_invalidate_area(orb,&band);
}

// Fractional RGB565 levels distributed over a fixed 4x4 tile. Keep the
// pattern anchored to the orb across partial redraws and DMA strips.
static void water_body(lv_draw_ctx_t *ctx,lv_area_t area,lv_color_t water){
    static const uint8_t rank[4][4]={{0,8,2,10},{12,4,14,6},{3,11,1,9},{15,7,13,5}};
    static lv_color_t row[ORB_SIZE]; // Shared by synchronous LVGL software draws
    const lv_area_t *saved=ctx->clip_area;
    lv_area_t clip;
    if(!_lv_area_intersect(&clip,&area,saved))return;
    lv_draw_img_dsc_t img;
    lv_draw_img_dsc_init(&img);
    int height=LV_MAX(1,area.y2-area.y1);
    int end=clip.y2;
    const int shade=is_dark()?56:30;
    lv_color_t bottom=water_bottom;
    lv_area_t line=area;
    ctx->clip_area=&clip;
    for(int y=clip.y1;y<=end;y++){
        int mix=shade*(y-area.y1)/height;
        int r=(256-mix)*LV_COLOR_GET_R(water)+mix*LV_COLOR_GET_R(bottom);
        int g=(256-mix)*LV_COLOR_GET_G(water)+mix*LV_COLOR_GET_G(bottom);
        int b=(256-mix)*LV_COLOR_GET_B(water)+mix*LV_COLOR_GET_B(bottom);
        for(int x=0;x<4;x++){
            int bias=rank[(area.y2-y)&3][x]*16+8;
            row[x].full=(((r+bias)>>8)<<11)|(((g+bias)>>8)<<5)|((b+bias)>>8);
        }
        for(int x=4;x<ORB_SIZE;x++)row[x]=row[x&3];
        line.y1=line.y2=clip.y1=clip.y2=y;
        lv_draw_img_decoded(ctx,&img,&line,(const uint8_t *)row,LV_IMG_CF_TRUE_COLOR);
    }
    ctx->clip_area=saved;
}

static void water_draw(lv_event_t *event)
{
    lv_draw_ctx_t *ctx=lv_event_get_draw_ctx(event);
    lv_area_t bounds;
    lv_obj_get_coords(orb,&bounds);
    lv_draw_mask_radius_param_t circle;
    lv_draw_mask_radius_init(&circle,&bounds,LV_RADIUS_CIRCLE,false);
    int16_t mask=lv_draw_mask_add(&circle,NULL);
    if(mask<0){lv_draw_mask_free_param(&circle);return;}

    lv_draw_rect_dsc_t fill;
    lv_draw_rect_dsc_init(&fill);
    fill.bg_color=air;
    lv_draw_rect(ctx,&fill,&bounds);

    // Only the narrow wave band needs per-column drawing. No canvas in RAM.
    int level=water_level();
    int line=bounds.y2+1-level;
    int amp=LV_MIN(WAVE_HEIGHT,LV_MIN(level,ORB_SIZE-level));
    if(amp && ctx->clip_area->y2>=line-amp && ctx->clip_area->y1<line+amp){
#if defined(SOLIS_SERVICES) || (defined(SOLIS_SIM) && defined(SOLIS_DEV_SLOT))
        // Submit one mask per layer instead of drawing each column separately.
        // The software renderer clips against the DMA strip and applies the
        // same circle mask and RGB565 blend as the rest of the battery.
        static lv_opa_t alpha[2*WAVE_HEIGHT*ORB_SIZE];
        static int16_t edge[2][ORB_SIZE];
        lv_area_t band={bounds.x1,line-amp,bounds.x2,line+amp-1};
        for(int x=0;x<ORB_SIZE;x++){
            int a=x*360/ORB_SIZE;
            edge[0][x]=amp*(32768+lv_trigo_sin(a+phase))/256;
            edge[1][x]=amp*256+lv_trigo_sin(a-phase)*amp/176;
        }
        for(int layer=0;layer<2;layer++){
            for(int y=0;y<2*amp;y++){
                lv_opa_t *row=alpha+y*ORB_SIZE;
                for(int x=0;x<ORB_SIZE;x++){
                    int e=edge[layer][x];
                    int opa=255+256*y-e;
                    if(!layer && e>=edge[1][x])opa=0;
                    row[x]=opa<=LV_OPA_MIN?0:opa>=LV_OPA_MAX?255:opa;
                }
                if(lv_draw_mask_apply(row,band.x1,band.y1+y,ORB_SIZE)==LV_DRAW_MASK_RES_TRANSP)
                    memset(row,0,ORB_SIZE);
            }
            lv_draw_sw_blend_dsc_t d={.blend_area=&band,.color=layer?water:crest,
                .mask_buf=alpha,.mask_area=&band,.mask_res=LV_DRAW_MASK_RES_CHANGED,.opa=LV_OPA_COVER};
            lv_draw_sw_blend(ctx,&d);
        }
#else
        for(int x=0;x<ORB_SIZE;x++){
            int a=x*360/ORB_SIZE;
            // Keep fractional heights so the top pixel fades between rows.
            int back=amp*(32768+lv_trigo_sin(a+phase))/256;
            int front=amp*256+lv_trigo_sin(a-phase)*amp/176;
            for(int layer=0;layer<2;layer++){
                if(!layer && back>=front)continue;
                int edge=layer?front:back;
                int y=line-amp+edge/256;
                lv_area_t col={bounds.x1+x,y,bounds.x1+x,y};
                fill.bg_color=layer?water:crest;
                fill.bg_opa=255-(edge%256);
                lv_draw_rect(ctx,&fill,&col);
                col.y1++;
                col.y2=line+amp-1;
                fill.bg_opa=LV_OPA_COVER;
                if(col.y1<=col.y2)lv_draw_rect(ctx,&fill,&col);
            }
        }
#endif
    }
    if(line+amp<=bounds.y2 && ctx->clip_area->y2>=line+amp){
        lv_area_t body=bounds;
        body.y1=line+amp;
        if(selected==SOLIS_CLAY){
            fill.bg_color=water;
            fill.bg_grad.dir=LV_GRAD_DIR_VER;
            fill.bg_grad.stops[0].color=water;
            fill.bg_grad.stops[1].color=water_bottom;
            lv_draw_rect(ctx,&fill,&body);
        }else water_body(ctx,body,water);
    }
    lv_draw_mask_remove_id(mask);
    lv_draw_mask_free_param(&circle);
    if(ctx->clip_area->y1<bounds.y1+25){
        lv_draw_arc_dsc_t glint;
        lv_draw_arc_dsc_init(&glint);
        glint.color=sol(WHITE);
        glint.opa=is_dark()?55:145;
        glint.width=3;
        glint.rounded=true;
        lv_point_t center={bounds.x1+ORB_SIZE/2,bounds.y1+ORB_SIZE/2};
        lv_draw_arc(ctx,&glint,&center,ORB_SIZE/2-5,218,245);
    }
}

#include "ui/classic/home.inc"
#include "ui/apple/home.inc"
#ifdef SOLIS_PANEL
#include "ui/meter/home.inc"
#endif
static const home_page *const home_pages[UI_STYLE_COUNT]={
#ifdef SOLIS_PANEL
 [UI_METER]=&meter_home,
#endif
 [UI_CLASSIC]=&classic_home, [UI_APPLE]=&apple_home
};

static void draw_charge(lv_event_t *e){layout->draw_charge(e);}
static void draw_port_background(lv_event_t *e){
 if(layout->port_background)layout->port_background(e);
}
void solis_soc(unsigned n)
{
    n=LV_MIN(n,101u);
    if(charge==n)return;
    charge=n;
    update_water_colors();
    if(charge>100)lv_label_set_text(g_scui.cap_val[0],"--%");
    else lv_label_set_text_fmt(g_scui.cap_val[0],"%u%%",charge);
    lv_obj_invalidate(orb);
}
static void position_label(lv_obj_t *o,label_bounds b){
 lv_obj_set_pos(o,b.x,b.y);
 lv_obj_set_width(o,b.w);
}
static lv_obj_t *idle_name[4], *mos_temp[3], *ic_temp[3];
#ifdef SOLIS_PANEL
static lv_obj_t *core_label;
void solis_core_temperature(int tenths){
 if(!core_label)return;
 char text[20];
 if(tenths>0 && tenths<2000)snprintf(text,sizeof text,"MCU %d°",(tenths+5)/10);
 else strcpy(text,"MCU --");
 home_text(core_label,text);
}
#endif
static lv_obj_t *port_divider[4], *power_tag[2], *power_axis, *gear_button, *thermal;
static void paint_port(int i){
 int c=direction[i]==0?GREEN:direction[i]==1?AMBER:SUB;
 lv_obj_t *dir=g_scui.ch_dir[i];
 // Keep the actual direction/status text available to the detail page.
#ifdef SOLIS_PANEL
 if(meter_style()){
    lv_obj_t *id=idle_name[i];
    lv_obj_t *tile=lv_obj_get_parent(id);
    lv_area_t changed;
    lv_obj_get_coords(tile,&changed);
    lv_obj_invalidate_area(ports,&changed);
    lv_obj_clear_flag(id,LV_OBJ_FLAG_HIDDEN);
    home_text(id,((const char *[]){"C1","C2","C3","XT30"})[i]);
    position_label(id,(label_bounds){6,7,i==3?49:26});
    for(int t=0;t<2;t++)lv_obj_set_style_text_color(t?g_scui.ch_i[i]:g_scui.ch_v[i],sol(SUB),0);
    lv_obj_set_style_text_font(id,&meter_14,0);
    lv_obj_set_style_text_color(id,sol(connected[i]?INK:SUB),0);
    lv_obj_set_height(id,meter_14.line_height);
    lv_obj_set_style_text_font(dir,&meter_12,0);
    lv_obj_set_style_text_font(g_scui.ch_pill[i],&meter_12,0);
 }else
#endif
 if(connected[i])lv_obj_add_flag(idle_name[i],LV_OBJ_FLAG_HIDDEN);
 else lv_obj_clear_flag(idle_name[i],LV_OBJ_FLAG_HIDDEN);
 position_label(dir,connected[i]?layout->port.direction:meter_style()?(label_bounds){69,8,39}:(label_bounds){0,55,PORT_WIDTH});
 lv_obj_t *data[]={g_scui.ch_p[i],g_scui.ch_pill[i],g_scui.ch_v[i],g_scui.ch_i[i]};
 for(int j=0;j<4;j++){
  if(connected[i])lv_obj_clear_flag(data[j],LV_OBJ_FLAG_HIDDEN);
  else lv_obj_add_flag(data[j],LV_OBJ_FLAG_HIDDEN);
 }
#ifdef SOLIS_PANEL
 if(i==3 && core_label){
    if(meter_style() && !connected[i]){
        lv_obj_clear_flag(core_label,LV_OBJ_FLAG_HIDDEN);
    }else lv_obj_add_flag(core_label,LV_OBJ_FLAG_HIDDEN);
 }
 if(meter_style() && i==3 && connected[i]){
    position_label(dir,(label_bounds){69,8,39});
    lv_obj_add_flag(g_scui.ch_pill[i],LV_OBJ_FLAG_HIDDEN);
 }
#endif
 lv_obj_set_style_text_color(dir,sol(c),0);
}
void solis_port(int i,int d,int plug){
 if(direction[i]==d && connected[i]==plug)return;
 direction[i]=d;connected[i]=plug;paint_port(i);
#ifdef SOLIS_PANEL
 if(meter_style())meter_routes();
#endif
}
xt30_sample_t solis_xt30_card(void){
 xt30_sample_t s=xt30_display_sample();
 home_xt30_mv=s.mv;
 int d=s.ma>50?1:s.ma< -50?0:2;
 solis_port(3,d,s.valid);
 home_text(g_scui.ch_dir[3],!s.valid?"N/A":d==1?"CHG":d==0?"DIS":"IDLE");
 home_text(g_scui.ch_pill[3],"XT30");
 if(!s.valid){
  home_text(g_scui.ch_v[3],"-- V");
  home_text(g_scui.ch_i[3],"-- A");
  home_text(g_scui.ch_p[3],"--");
  return s;
 }
 unsigned ma=s.ma<0?-s.ma:s.ma;
 unsigned w10=((unsigned)s.mv*ma+50000)/100000;
 char buf[20];
 if(w10>=1000)snprintf(buf,sizeof buf,"%uW",(w10+5)/10);
 else snprintf(buf,sizeof buf,"%u.%uW",w10/10,w10%10);
 home_text(g_scui.ch_p[3],buf);
 unsigned dv=(s.mv+50)/100,ca=(ma+5)/10;
 snprintf(buf,sizeof buf,"%u.%uV",dv/10,dv%10);
 home_text(g_scui.ch_v[3],buf);
 snprintf(buf,sizeof buf,"%u.%02uA",ca/100,ca%100);
 home_text(g_scui.ch_i[3],buf);
 return s;
}
static bool fan_running;
#ifdef SOLIS_PANEL
bool solis_fan_command(void){return fan_running;}
#endif
static lv_obj_t *battery_watts,*net_dir,*net_source,*eta_clock,*fan_label,*fan_mark;
#if BMS_LINK
static void refresh_clock(lv_timer_t *timer){
    if(lv_scr_act()!=home)return;
    uint32_t now=wall_now();
    char label[12]="--:--";
    if(now)snprintf(label,sizeof label,"%02u:%02u",(unsigned)(now/3600%24),(unsigned)(now/60%60));
#ifdef SOLIS_PANEL
 else if(meter_style())strcpy(label,solis_tr("校时","校時","Set time"));
#endif
    home_text(timer->user_data,label);
}
#endif
static int net_role=SUB;

// Large digits and a smaller unit share one baseline and a single centered label.
static lv_font_t pack_font;
static bool pack_digit(const lv_font_t *font,lv_font_glyph_dsc_t *g,uint32_t cp,uint32_t next){
 if(cp=='W' || !lv_font_OPPO_30.get_glyph_dsc(font,g,cp,next))return false;
 if(next=='W')g->adv_w+=3;
 return true;
}

static void paint_status(void){
 lv_color_t c=sol(fan_running?GREEN:SUB);
 lv_obj_set_style_img_recolor(fan_mark,c,0);
 lv_obj_set_style_text_color(fan_label,c,0);
 lv_obj_set_style_text_color(net_dir,sol(net_role),0);
#ifdef SOLIS_PANEL
 // Idle / unknown pack power must not imply an active charge.
 lv_obj_set_style_text_color(battery_watts,sol(!meter_style()?ACCENT:
     net_role==SUB?SUB:net_role==AMBER?GREEN:INK),0);
#endif
}

// Match the port cards: tenths up to 99.9 W, then round to whole watts.
static void format_pack_power(char *buf,size_t size,float watts,bool valid){
 if(!valid){snprintf(buf,size,"--");return;}
 unsigned tenths=(unsigned)((watts<0?-watts:watts)*10+0.5f);
 if(tenths>=1000)snprintf(buf,size,"%uW",(tenths+5)/10);
 else snprintf(buf,size,"%u.%uW",tenths/10,tenths%10);
}
void solis_live(float watts,bool measured,bool valid,unsigned minutes,unsigned health,const int ntc[6],const int ic[3],bool fan){
 char buf[40];
 bool active=valid && (watts>0.1f || watts< -0.1f);
 int old_role=net_role;
 net_role=!active?SUB:watts>0?AMBER:GREEN;
#ifdef SOLIS_PANEL
 pack_missing=!valid;
#else
 pack_missing=xt30_internal() && !measured && !valid;
#endif
 home_text(net_source,measured?"BAT":xt30_internal()?"XT30":"EST");
 home_text(net_dir,!active?"":watts>0?"IN":"OUT");
 // Battery-side V * I only. Port sums have their own labels and histories.
 format_pack_power(buf,sizeof buf,watts,valid);
 const lv_font_t *power_font=strlen(buf)>5?&home_montserrat_16:&pack_font;
#ifdef SOLIS_PANEL
 if(meter_style()){
    power_font=strlen(buf)>5?&meter_20:&meter_24;
    if(language_get()!=meter_language)meter_words();
 }
#endif
 if(lv_obj_get_style_text_font(battery_watts,0)!=power_font)
  lv_obj_set_style_text_font(battery_watts,power_font,0);
 home_text(battery_watts,buf);
#if BQ_DETAILS
 eta_minutes=minutes;
#else
 if(health<=100)lv_label_set_text_fmt(health_label,"%u%%",health);
 else lv_label_set_text(health_label,"--");
#endif
 bool timed=active && minutes && minutes<65535;
 if(timed){
  if(meter_style() && minutes>=6000)snprintf(buf,sizeof buf,"%ud %02uh",minutes/1440,minutes/60%24);
  else snprintf(buf,sizeof(buf),"%uh %02um",minutes/60,minutes%60);
  if(!meter_style() && lv_obj_has_flag(eta_clock,LV_OBJ_FLAG_HIDDEN))lv_obj_clear_flag(eta_clock,LV_OBJ_FLAG_HIDDEN);
 }else{
  lv_obj_add_flag(eta_clock,LV_OBJ_FLAG_HIDDEN);
  strcpy(buf,!valid?"--":active?(watts>0?"CHARGING":"DISCHARGING"):charge==100?"FULL":"IDLE");
 }
 home_text(g_scui.cap_val[4],buf);
 if(timed && !meter_style())lv_obj_set_x(eta_clock,229-lv_txt_get_width(buf,strlen(buf),&home_OPPO_12,0,LV_TEXT_FLAG_NONE));
 // Q1A=NTC6 ... Q3B=NTC1. The detail page retains each reading.
 for(int i=0;i<3;i++){
  int peak=0;
  for(int k=0;k<2;k++){
   int t=ntc[5-2*i-k];
   if(t>peak && t<2000)peak=t;
  }
  if(peak)snprintf(buf,sizeof buf,"%d.%d",peak/10,peak%10);
  home_text(mos_temp[i],peak?buf:"NA");
  bool ok=ic[i]>0 && ic[i]<200;
  if(ok)snprintf(buf,sizeof buf,"%d",ic[i]);
  home_text(ic_temp[i],ok?buf:"NA");
 }
 home_text(fan_label,fan?"ON":"OFF");
 bool changed=fan_running!=fan || old_role!=net_role;
 fan_running=fan;
 if(changed)paint_status();
}

static lv_obj_t *totals[2],*traces[2],*rec_dot;
void solis_recording(bool on){
 if(!rec_dot)return;
 if(on)lv_obj_clear_flag(rec_dot,LV_OBJ_FLAG_HIDDEN);
 else lv_obj_add_flag(rec_dot,LV_OBJ_FLAG_HIDDEN);
}
static lv_point_t points[2][TRACE_SAMPLES];
static unsigned history[2][TRACE_SAMPLES],filled;
#ifdef SOLIS_PANEL
// Use exactly the same direction flags as port_totals. An internal XT30
// belongs to the battery card. Unknown/LIVE is never assigned a direction.
static void meter_routes(void){
 static const char *const names[]={"","C1","C2","C1 + C2","C3","C1 + C3","C2 + C3",NULL,
      "XT30","C1+XT30","C2+XT30",NULL,"C3+XT30",NULL,NULL,NULL};
 unsigned count=xt30_internal()?3:4;
 unsigned mask[2]={0};
 for(unsigned i=0;i<count;i++)
    if(connected[i] && direction[i]<2)mask[!direction[i]]|=1u<<i;
 for(int i=0;i<2;i++){
    const char *label=names[mask[i]];
    if(!label)label=mask[i]==15?solis_tr("4 路","4 路","4 ports"):solis_tr("3 路","3 路","3 ports");
    else if(mask[i]&4){
        if(g_mppt_in_on)label=mask[i]==4?"MPPT":mask[i]==5?"C1+MPPT":
            mask[i]==6?"C2+MPPT":solis_tr("2 路","2 路","2 ports");
        else if(g_dc_output_on||g_dc_in_on)
            label=mask[i]==4?"DC":mask[i]==5?"C1 + DC":mask[i]==6?"C2 + DC":"DC+XT30";
    }
    home_text(meter_names[i],filled && history[i][TRACE_SAMPLES-1]?label:"");
 }
}
void solis_meter_plot(lv_event_t *e){
 if(!meter_style())return;
 lv_obj_t *o=lv_event_get_target(e);
 const lv_line_t *line=(const lv_line_t *)o;
 unsigned n=line->point_num;
 if(n<2)return;
 const lv_point_t *p=line->point_array;
 lv_draw_ctx_t *ctx=lv_event_get_draw_ctx(e);
 lv_area_t a;
 lv_obj_get_coords(o,&a);
 lv_draw_rect_dsc_t d;
 lv_draw_rect_dsc_init(&d);
 lv_color_t fg=lv_obj_get_style_line_color(o,0);
 int i=fg.full==sol(AMBER).full?0:fg.full==sol(GREEN).full?1:2;
 // Coalesce level samples before drawing. The opaque tints are
 // prepared once per palette, not mixed per pixel or per refresh.
 for(unsigned j=0;j+1<n;){
    unsigned end=j+1;
    while(end+1<n && p[j].y==p[end].y)end++;
    int top=a.y1+p[j].y,h=lv_area_get_height(&a);
    lv_area_t column={a.x1+p[j].x,top,a.x1+p[end].x-1,a.y2};
    j=end;
    if(h<2 || !_lv_area_is_on(&column,ctx->clip_area))continue;
    // A given pixel keeps its tint when the curve moves above it.
    for(int k=0;k<METER_SHADES;k++){
        column.y1=LV_MAX(top,a.y1+k*h/METER_SHADES);
        column.y2=a.y1+((k+1)*h)/METER_SHADES-1;
        if(column.y2<column.y1 || column.y2<ctx->clip_area->y1)continue;
        if(column.y1>ctx->clip_area->y2)break;
        d.bg_color=meter_fill[i][k];
        lv_draw_rect(ctx,&d,&column);
    }
 }
 lv_point_t end=p[n-1];
 lv_area_t dot={a.x1+end.x-2,a.y1+end.y-2,a.x1+end.x+2,a.y1+end.y+2};
 d.bg_color=fg;d.radius=3;
 lv_draw_rect(ctx,&d,&dot);
}
#endif
static void update_traces(void){
 unsigned peak=100;
 for(int i=0;i<2;i++)for(int j=0;j<TRACE_SAMPLES;j++)if(history[i][j]>peak)peak=history[i][j];
 for(int i=0;i<2;i++){
  trace_change changed={.first=TRACE_SAMPLES};
  for(unsigned j=TRACE_SAMPLES-filled;j<TRACE_SAMPLES;j++){
   int height=layout->trace_height;
   int y=height+1-history[i][j]*height/peak;
   trace_point(&changed,points[i],j,j*103/(TRACE_SAMPLES-1),y);
  }
  trace_commit(traces[i],points[i],filled,&changed,meter_style());
 }
}
void solis_totals(float input,float output){
 static uint32_t last;
 static bool previous_role;
 if(previous_role!=xt30_internal()){
  previous_role=xt30_internal();
  memset(history,0,sizeof history);
  filled=0;
  for(int i=0;i<2;i++)lv_line_set_points(traces[i],points[i],0);
 }
 if(filled && lv_tick_elaps(last)<500)return;
 last=lv_tick_get();
 if(filled<TRACE_SAMPLES)filled++;
 for(int i=0;i<2;i++){
  unsigned v=(unsigned)((i?output:input)*10+0.5f);
  char buf[20];snprintf(buf,sizeof(buf),"%u.%uW",v/10,v%10);
  if(v>=1000)snprintf(buf,sizeof(buf),"%uW",(v+5)/10);
#ifdef SOLIS_SIM
  assert(lv_txt_get_width(buf,strlen(buf),layout->total_font,0,LV_TEXT_FLAG_NONE)<=layout->total[i].w);
#endif
  home_text(totals[i],buf);
  memmove(history[i],history[i]+1,(TRACE_SAMPLES-1)*sizeof(unsigned));
  history[i][TRACE_SAMPLES-1]=v;
 }
 update_traces();
#ifdef SOLIS_PANEL
 if(meter_style())meter_routes();
#endif
}

static lv_obj_t *home_panel(lv_obj_t *parent,panel_bounds b,int color){
 return box(parent,b.x,b.y,b.w,b.h,b.radius,color);
}
static void position_panel(lv_obj_t *o,panel_bounds b){
 lv_obj_set_pos(o,b.x,b.y);
 lv_obj_set_size(o,b.w,b.h);
 lv_obj_set_style_radius(o,b.radius,0);
}
// Reuse live LVGL objects and the same histories, subscriptions and callbacks.
// No layout is allowed to move the four touch areas on the physical port strip.
static void arrange_home(void){
 layout=home_pages[style_id];
 position_panel(metrics,layout->battery);
 position_panel(orb,layout->gauge);
 position_label(g_scui.cap_val[0],layout->percent);
 position_label(g_scui.cap_val[1],layout->capacity);
 position_label(g_scui.cap_val[5],layout->voltage);
#if BQ_DETAILS
 position_label(home_current,layout->current);
 home_span=0;
#endif
 position_label(battery_watts,layout->watts);
#ifdef SOLIS_PANEL
 bool m=meter_style();
 for(int i=0;i<3;i++)visibility(meter_shortcut[i],m);
 for(int i=0;i<2;i++)visibility(meter_names[i],m);
 if(m)meter_routes();
 visibility(net_dir,!m);visibility(net_source,!m);
 visibility(meter_state,m);visibility(meter_eta,m);visibility(meter_mark,m);
 visibility(direction_badge,!m);
 visibility(g_scui.cap_val[4],!m);
 if(m)visibility(eta_clock,false);
 if(home_time){
    lv_obj_set_pos(home_time,m?172:99,m?115:119);
    lv_obj_set_width(home_time,m?68:50);
    lv_obj_set_style_text_font(home_time,m?&meter_16:&home_OPPO_12,0);
 }
 position_label(flow_text,m?(label_bounds){1,5,54}:(label_bounds){24,6,31});
 lv_obj_set_style_text_align(flow_text,m?LV_TEXT_ALIGN_CENTER:LV_TEXT_ALIGN_LEFT,0);
 lv_obj_set_style_text_font(flow_text,m?&meter_14:&home_OPPO_12,0);
 lv_obj_set_style_text_font(meter_avg,m?&meter_14:&home_OPPO_12,0);
 lv_obj_set_style_text_font(meter_cycles,m?&meter_14:&home_OPPO_12,0);
 lv_obj_set_style_text_font(bal_text,m?&meter_14:&home_OPPO_12,0);
 lv_obj_set_y(bal_text,m?4:6);
 meter_words();
 lv_obj_set_style_text_font(g_scui.cap_val[0],m?&meter_36:&home_montserrat_24,0);
 lv_obj_set_style_text_align(g_scui.cap_val[0],m?LV_TEXT_ALIGN_LEFT:LV_TEXT_ALIGN_CENTER,0);
 lv_obj_set_style_text_align(g_scui.cap_val[1],m?LV_TEXT_ALIGN_RIGHT:LV_TEXT_ALIGN_CENTER,0);
 lv_obj_set_style_text_align(battery_watts,m?LV_TEXT_ALIGN_RIGHT:LV_TEXT_ALIGN_CENTER,0);
 lv_obj_set_style_text_font(g_scui.cap_val[1],m?&meter_14:&home_montserrat_14,0);
  lv_obj_set_height(g_scui.cap_val[1],m?meter_14.line_height:home_montserrat_14.line_height);
 lv_obj_set_style_text_font(g_scui.cap_val[5],m?&meter_16:&home_montserrat_16,0);
 lv_obj_set_style_text_font(home_current,m?&meter_16:&home_montserrat_16,0);
 lv_obj_set_style_text_font(battery_watts,m?&meter_24:&pack_font,0);
 lv_obj_set_height(battery_watts,m?meter_24.line_height:pack_font.line_height);
 for(int k=0;k<6;k++){
    char name[]={m?'#':'C',(char)('1'+k),0};
    home_text(id_label[k],name);
    lv_obj_set_style_text_font(id_label[k],m?&meter_12:&home_OPPO_12,0);
    lv_obj_set_style_text_font(cell_value[k],m?&meter_12:&home_OPPO_12,0);
 }
#endif
 position_panel(lv_obj_get_parent(totals[0]),layout->power);
 position_panel(thermal,layout->heat);
 position_panel(gear_button,layout->gear);
 position_panel(power_axis,layout->divider);
 lv_obj_set_pos(rec_dot,layout->record.x,layout->record.y);
 for(int i=0;i<2;i++){
  position_label(totals[i],layout->total[i]);
  lv_obj_set_style_text_font(totals[i],layout->total_font,0);
  lv_obj_set_pos(traces[i],layout->trace[i].x,layout->trace[i].y);
#ifdef SOLIS_PANEL
  // The shaded baseline and the point never extend beyond the invalidated
  // line bounds, even when all 60 samples are at the top of the scale.
  lv_obj_set_size(traces[i],m?104:LV_SIZE_CONTENT,m?layout->trace_height+2:LV_SIZE_CONTENT);
#endif
  lv_obj_set_pos(power_tag[i],layout->tag[i].x,layout->tag[i].y);
  lv_obj_set_style_radius(power_tag[i],layout->tag_radius,0);
  if(meter_style())
    lv_obj_set_style_bg_color(power_tag[i],lv_color_mix(sol(i?GREEN:AMBER),sol(PANEL),44),0);
  else lv_obj_remove_local_style_prop(power_tag[i],LV_STYLE_BG_COLOR,0);
 }
 const port_layout *p=&layout->port;
 lv_obj_set_style_bg_opa(ports,layout->port_background?0:255,0);
 for(int i=0;i<4;i++){
  lv_obj_set_style_radius(lv_obj_get_parent(g_scui.ch_dir[i]),layout->port_radius,0);
  if(i)lv_obj_set_style_bg_opa(port_divider[i],layout->port_background?0:255,0);
#ifdef SOLIS_PANEL
  lv_obj_set_style_text_font(g_scui.ch_p[i],m?&meter_24:&home_montserrat_24,0);
  lv_obj_set_height(g_scui.ch_p[i],m?meter_24.line_height:home_montserrat_24.line_height);
  lv_obj_set_style_text_font(g_scui.ch_v[i],m?&meter_14:&home_montserrat_14,0);
  lv_obj_set_height(g_scui.ch_v[i],m?meter_14.line_height:home_montserrat_14.line_height);
  lv_obj_set_style_text_font(g_scui.ch_i[i],m?&meter_14:&home_montserrat_14,0);
  lv_obj_set_height(g_scui.ch_i[i],m?meter_14.line_height:home_montserrat_14.line_height);
  if(!m){
    lv_obj_remove_local_style_prop(g_scui.ch_v[i],LV_STYLE_TEXT_COLOR,0);
    lv_obj_remove_local_style_prop(g_scui.ch_i[i],LV_STYLE_TEXT_COLOR,0);
  }
  if(!m){
    home_text(idle_name[i],((const char *[]){"USB1","USB2","USB3","XT30"})[i]);
    position_label(idle_name[i],(label_bounds){0,17,PORT_WIDTH});
    lv_obj_set_height(idle_name[i],home_montserrat_24.line_height);
    lv_obj_set_style_text_font(idle_name[i],&home_montserrat_24,0);
    lv_obj_set_style_text_color(idle_name[i],sol(SUB),0);
    lv_obj_set_style_text_font(g_scui.ch_dir[i],&home_OPPO_12,0);
    lv_obj_set_style_text_font(g_scui.ch_pill[i],&home_OPPO_12,0);
  }
#endif
  position_label(g_scui.ch_pill[i],p->protocol);
  lv_obj_set_y(g_scui.ch_p[i],p->power_y);
  lv_obj_set_y(g_scui.ch_v[i],p->electrical_y);
  lv_obj_set_y(g_scui.ch_i[i],p->electrical_y);
 }
 update_traces();
}
static void apply(void){
 refresh_palette();
 update_water_colors();
 lv_disp_t *disp=lv_disp_get_default();
 lv_disp_set_theme(disp,lv_theme_default_init(disp,sol(ACTION),sol(WARN),is_dark(),LV_FONT_DEFAULT));
 for(int j=0;j<COUNT;j++){
  lv_style_set_bg_color(&bg[j],sol(j));lv_style_set_text_color(&fg[j],sol(j));
  lv_style_set_img_recolor(&fg[j],sol(j));
 }
 paint_status();
 lv_obj_set_style_bg_color(home,sol(PAPER),0);
#ifdef SOLIS_PANEL
 if(meter_style()){
    const int tones[]={AMBER,GREEN,SUB};
    for(unsigned i=0;i<3;i++)for(int k=0;k<METER_SHADES;k++)
        meter_fill[i][k]=lv_color_mix(sol(tones[i]),sol(PANEL),(METER_SHADES-k)*(night?11:8));
 }
#endif
 for(int i=0;i<2;i++){
    lv_obj_set_style_line_color(traces[i],sol(i?GREEN:AMBER),0);
    if(meter_style())
        lv_obj_set_style_bg_color(power_tag[i],lv_color_mix(sol(i?GREEN:AMBER),sol(PANEL),44),0);
 }
 lv_obj_set_style_text_color(totals[0],style_id==UI_CLASSIC?solis_input_color(selected,surface):sol(INK),0);
 for(int i=0;i<4;i++)paint_port(i);
 show_cells(cell_value,bq_status,true);
 lv_obj_report_style_change(NULL);
 lv_obj_invalidate(home);
}
#if SOLIS_DEV_MODE
void solis_set_balance(solis_balance_t b){
 if(b.blue>6 || b.green>6)return;
 if(b.blue==balance.blue && b.green==balance.green)return;
 balance=b;
 apply();
#ifndef SOLIS_NO_CONFIG
 // Use the SDK's display padding byte, leaving DC and theme storage intact.
 g_sys_config.reserved_bri[0]=display_slot(b.blue,b.green,usb_upgrade_enabled(g_sys_config.reserved_bri[0]));
 sys_config_save();
#endif
}
#endif
static void save_style(void){
#ifndef SOLIS_NO_CONFIG
 uint8_t *tag=g_sys_config.reserved_sleep;
 tag[0]='U';
 tag[1]=meter_style()?(night?7:6):style_id==UI_APPLE?(night?2:1):(night?3:0);
 sys_config_save();
#endif
}
void solis_set_style(ui_style_id id){
 if((unsigned)id>=UI_STYLE_COUNT || id==style_id)return;
 style_id=id;
 arrange_home();
 apply();
 save_style();
}
void solis_set_night(bool dark){
 if(style_id==UI_CLASSIC || night==dark)return;
 night=dark;
 apply();
 save_style();
}
static uint8_t theme_code(void){
#if SOLIS_DEV_MODE
 if(selected==SOLIS_CLAY && solis_white_editable(surface) && white_index)
  return (surface==SOLIS_VIVID ? 0xb0 : 0xc0)+white_index;
 if(selected==SOLIS_CLAY && surface!=SOLIS_VIVID)return 0xe0+surface;
#else
 if(selected==SOLIS_CLAY)return 0xe3;
#endif
 return theme_codes[selected];
}
#if SOLIS_DEV_MODE
void solis_set_white(unsigned index){
 if(selected!=SOLIS_CLAY || !solis_white_editable(surface) || index>=SOLIS_WHITES || white_index==index)return;
 white_index=index;
 apply();
 g_sys_config.reserved_future[16]=theme_code();
 sys_config_save();
}
void solis_set_surface(unsigned index){
 if(selected!=SOLIS_CLAY || index>=SOLIS_SURFACES || surface==index)return;
 surface=index;
 apply();
 g_sys_config.reserved_future[16]=theme_code();
 sys_config_save();
}
#endif
void solis_set_theme(solis_theme_t theme){
 if(style_id!=UI_CLASSIC || (unsigned)theme>=SOLIS_THEMES || theme==selected)return;
 selected=theme;
 apply();
#ifndef SOLIS_NO_CONFIG
 g_sys_config.reserved_future[16]=theme_code();
 sys_config_save();
#endif
}
#ifdef SOLIS_SIM
void check_theme_config(void){
 for(int w=0;w<=6;w++)for(int t=0;t<=6;t++){
  solis_balance_t b={w,t},decoded=unpack_balance(pack_balance(b));
  assert(decoded.blue==w && decoded.green==t);
  for(int theme=0;theme<SOLIS_THEMES;theme++)
   assert(palette_row(theme,b)<sizeof palette565/sizeof *palette565);
#if SOLIS_DEV_MODE
  unsigned previous=0;
  for(unsigned n=1;n<256;n++){
   unsigned gray=solis_gray(n,b).full;
   assert(gray>=previous);
   previous=gray;
  }
#endif
 }
 assert(unpack_balance(0).blue==4 && unpack_balance(255).green==3);
#if SOLIS_DEV_MODE
 assert(solis_gray(255,(solis_balance_t){0,0}).full==0xffff);
#endif
#ifdef SOLIS_PANEL
 if(meter_style()){
    for(int i=0;i<COUNT;i++)assert(sol(i).full==meter_color(night,i).full);
    assert(style_code()==(night?7:6));
    return;
 }
#endif
 for(int i=0;i<COUNT;i++)assert(sol(i).full==(style_id==UI_APPLE?solis_apple_color(night,i):solis_swatch(selected,i)).full);
 assert(decode_theme(0)==SOLIS_DAY && decode_theme(255)==SOLIS_DAY);
 assert(decode_theme(0xd2)==SOLIS_DAY && decode_theme(0xd3)==SOLIS_GRAPHITE);
 assert(decode_theme(0xd4)==SOLIS_WALNUT && decode_theme(0xd5)==SOLIS_GRAPHITE);
 assert(decode_theme(0xd6)==SOLIS_CLAY);
 assert(decode_theme(g_sys_config.reserved_future[16])==selected);
 assert((style_code()==1 || style_code()==2)==(style_id==UI_APPLE));
 assert((style_code()>=2)==night);
 assert(is_dark()==(style_id==UI_APPLE?night:selected>=SOLIS_GRAPHITE));
}
#endif
void screen_C_ui_build(lv_ui*ui){
 if(!initialized){for(int i=0;i<COUNT;i++){lv_style_init(&fg[i]);lv_style_init(&bg[i]);}initialized=true;}
 memset(&g_scui,0,sizeof(g_scui));
#ifndef SOLIS_NO_CONFIG
 uint8_t code=g_sys_config.reserved_future[16];
 selected=decode_theme(code);
 style_id=style_code()==1 || style_code()==2 ? UI_APPLE : UI_CLASSIC;
 night=style_code()>=2;
#ifdef SOLIS_PANEL
 if(style_code()>=6){style_id=UI_METER;night=style_code()==7;}
#endif
#if SOLIS_DEV_MODE
 white_index=custom_white(code)?code&15:0;
 if(custom_white(code))surface=(code>>4)-10;
 else if(fixed_surface_code(code))surface=code-0xe0;
 else surface=SOLIS_VIVID;
#endif
 balance=unpack_balance(g_sys_config.reserved_bri[0]);
#else
 balance=solis_default_balance;
#endif
 layout=home_pages[style_id];
 refresh_palette();
 lv_obj_t*root=home=ui->screen_C;
#if BMS_LINK
 lv_obj_add_event_cb(root,la_leave_home,LV_EVENT_SCREEN_UNLOAD_START,NULL);
#endif
 lv_obj_remove_style_all(root);
 lv_obj_set_size(root,480,320);
 lv_obj_clear_flag(root,LV_OBJ_FLAG_SCROLLABLE);
 lv_obj_set_style_bg_opa(root,255,0);
 lv_obj_t*b=metrics=home_panel(root,layout->battery,PANEL);
 lv_obj_add_flag(b,LV_OBJ_FLAG_CLICKABLE);
#if BQ_DETAILS
 lv_obj_add_event_cb(b,open_bq,LV_EVENT_CLICKED,NULL);
#else
 lv_obj_add_event_cb(b,solis_details,LV_EVENT_CLICKED,(void*)(intptr_t)4);
#endif
 charge=101;
 orb=home_panel(b,layout->gauge,PANEL);
 lv_obj_set_style_bg_opa(orb,LV_OPA_TRANSP,0);
 lv_obj_add_event_cb(orb,draw_charge,LV_EVENT_DRAW_MAIN,NULL);
 lv_timer_create(wave_tick,WAVE_MS,NULL);

 g_scui.cap_val[0]=txt(b,0,0,ORB_SIZE,16,INK,"--%",1);
 lv_obj_set_style_text_font(g_scui.cap_val[0],&home_montserrat_24,0);
 box(b,94,90,1,14,0,LINE);
 g_scui.cap_val[5]=txt(b,96,15,90,16,INK,"--",1);
 lv_obj_set_style_text_font(g_scui.cap_val[5],&home_montserrat_16,0);
#if BQ_DETAILS
 home_current=txt(b,96,41,90,16,INK,"--",1);
 lv_obj_set_style_text_font(home_current,&home_montserrat_16,0);
#else
 glyph(b,115,88,&heart_icon,GREEN);
 health_label=txt(b,137,87,52,16,INK,"--",0);
#endif
 g_scui.cap_val[1]=text_leaf(b,0,0,layout->capacity.w,&home_montserrat_14,SUB,"--",1,true);
 pack_font=lv_font_OPPO_30;
 pack_font.get_glyph_dsc=pack_digit;
 pack_font.fallback=&home_montserrat_16;
 battery_watts=text_leaf(b,0,0,layout->watts.w,&pack_font,ACCENT,"--",1,true);
 for(int i=2;i<=3;i++){
  g_scui.cap_val[i]=txt(b,0,0,1,12,SUB,"--",0);
  lv_obj_add_flag(g_scui.cap_val[i],LV_OBJ_FLAG_HIDDEN);
 }
 cell_grid(b);
#ifdef SOLIS_PANEL
 meter_mark=box(b,12,10,10,10,2,SUB);
 meter_state=report_text(b,25,5,56,&meter_14,INK,"",0);
 meter_eta=report_text(b,81,5,102,&meter_14,SUB,"",2);
#endif
 lv_obj_t *power=home_panel(root,layout->power,PANEL);
 lv_obj_add_flag(power,LV_OBJ_FLAG_CLICKABLE);
 lv_obj_add_event_cb(power,solis_chart,LV_EVENT_CLICKED,NULL);
 power_axis=home_panel(power,layout->divider,LINE);
 for(int i=0;i<2;i++){
  int x=14+i*132;
  totals[i]=txt(power,x-10,5,124,30,INK,"0W",1);
  lv_obj_set_style_text_font(totals[i],&home_montserrat_36,0);
  traces[i]=lv_line_create(power);
#ifdef SOLIS_PANEL
  lv_obj_add_event_cb(traces[i],solis_meter_plot,LV_EVENT_DRAW_MAIN_BEGIN,NULL);
#endif
  lv_obj_set_pos(traces[i],x,54);
  lv_obj_set_style_line_width(traces[i],2,0);
  // Older samples pass behind the opaque tag. The current end stays visible.
  int w=i?36:26;
  lv_obj_t *tag=power_tag[i]=box(power,x-2,51,w,18,4,SOFT);
  txt(tag,0,1,w,12,i?GREEN:AMBER,i?"OUT":"IN",1);
#ifdef SOLIS_PANEL
  meter_names[i]=report_text(power,132*i+50,7,71,&meter_14,SUB,"",2);
#endif
 }
 rec_dot=box(power,128,87,9,9,5,RED);
 solis_recording(false);
 box(power,14,108,236,1,0,LINE);
 net_source=txt(power,10,119,42,12,INK,"",1);
 lv_obj_set_style_text_font(net_source,&home_montserrat_12,0);
 net_dir=txt(power,60,119,39,12,SUB,"",0);
#if BMS_LINK
 lv_obj_t *clock_label=txt(power,99,119,50,12,INK,"--:--",1);
#ifdef SOLIS_PANEL
 home_time=clock_label;
#endif
 lv_timer_ready(lv_timer_create(refresh_clock,500,clock_label));
#endif

 eta_clock=glyph(power,157,118,&clock_icon,SUB);
 lv_obj_add_flag(eta_clock,LV_OBJ_FLAG_HIDDEN);
 g_scui.cap_val[4]=txt(power,149,119,101,12,SUB,"--",2);
#ifdef SOLIS_PANEL
 for(int i=0;i<2;i++){
    lv_obj_t *key=meter_shortcut[i]=report_key(power,3+i*80,103,80,41,PANEL,
                                          i?solis_energy_log:solis_bus_open,NULL);
    lv_obj_set_style_bg_opa(key,LV_OPA_TRANSP,0);
    lv_obj_set_style_bg_opa(key,LV_OPA_70,LV_STATE_PRESSED);
    lv_obj_t *pill=box(key,4,6,72,30,9,SOFT);
    lv_obj_add_event_cb(pill,shortcut_icon,LV_EVENT_DRAW_MAIN,(void *)(intptr_t)i);
    meter_caption[i]=report_text(pill,29,5,37,&meter_14,ACCENT,"",1);
 }
 meter_shortcut[2]=report_key(power,163,103,101,41,PANEL,solis_clock_open,NULL);
 lv_obj_set_style_bg_opa(meter_shortcut[2],LV_OPA_TRANSP,0);
 lv_obj_set_style_bg_opa(meter_shortcut[2],LV_OPA_60,LV_STATE_PRESSED);
 report_text(meter_shortcut[2],73,13,16,&lv_font_montserrat_14,SUB,LV_SYMBOL_RIGHT,1);
#endif
 lv_obj_t *heat=thermal=home_panel(root,layout->heat,PANEL);
 lv_obj_add_flag(heat,LV_OBJ_FLAG_CLICKABLE);
 lv_obj_add_event_cb(heat,solis_details,LV_EVENT_CLICKED,(void*)(intptr_t)3);
 text_leaf(heat,2,4,36,&home_montserrat_12,SUB,"°C",1,true);
 txt(heat,2,22,36,12,SUB,"MOS",1);
 txt(heat,2,41,36,12,SUB,"IC",1);
 const char *names[]={"Q1","Q2","Q3"};
 for(int i=0;i<3;i++){
  int x=38+i*44;
  txt(heat,x,4,44,12,SUB,names[i],1);
  mos_temp[i]=text_leaf(heat,x,20,44,&home_montserrat_14,INK,"--",1,true);
  ic_temp[i]=text_leaf(heat,x,39,44,&home_montserrat_14,INK,"--",1,true);
 }
 box(heat,171,8,1,47,0,LINE);
 fan_mark=glyph(heat,180,12,&fan_icon,SUB);
 fan_label=txt(heat,172,36,36,12,SUB,"--",1);
 lv_obj_t *gear=gear_button=home_panel(root,layout->gear,SOFT);
 lv_obj_add_flag(gear,LV_OBJ_FLAG_CLICKABLE);
 lv_obj_add_event_cb(gear,settings_btn_cb,LV_EVENT_CLICKED,NULL);
 lv_obj_t *icon=lv_label_create(gear);
 lv_label_set_text(icon,LV_SYMBOL_SETTINGS);
 lv_obj_set_style_text_font(icon,&lv_font_montserrat_16,0);
 lv_obj_add_style(icon,&fg[ACCENT],0);lv_obj_center(icon);
 lv_obj_t*r=ports=box(root,8,PORT_Y,4*PORT_WIDTH,PORT_HEIGHT,12,PANEL);
 lv_obj_add_event_cb(r,draw_port_background,LV_EVENT_DRAW_MAIN,NULL);
 const char *port_names[]={"USB1","USB2","USB3","XT30"};
 for(int i=0;i<4;i++){
  int w=PORT_WIDTH;
  lv_obj_t *row=box(r,i*w,0,w,PORT_HEIGHT,0,SOFT);
  lv_obj_set_style_bg_opa(row,0,0);
  lv_obj_set_style_bg_opa(row,160,LV_STATE_PRESSED);
  lv_obj_add_flag(row,LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(row,solis_details,LV_EVENT_CLICKED,(void*)(intptr_t)i);
  direction[i]=2;connected[i]=0;
  if(i)port_divider[i]=box(row,0,9,1,PORT_HEIGHT-18,0,LINE);
  idle_name[i]=text_leaf(row,0,17,w,&home_montserrat_24,SUB,port_names[i],1,true);
  g_scui.ch_dir[i]=txt(row,0,0,w,12,SUB,"IDLE",1);
  g_scui.ch_pill[i]=txt(row,0,0,w,12,SUB,"",1);
  g_scui.ch_p[i]=text_leaf(row,0,0,w,&home_montserrat_24,INK,"--.-W",1,true);
  g_scui.ch_v[i]=text_leaf(row,0,0,w/2,&home_montserrat_14,INK,"--.-V",1,true);
  g_scui.ch_i[i]=text_leaf(row,w/2,0,w/2,&home_montserrat_14,INK,"--.-A",1,true);
#ifdef SOLIS_PANEL
  if(i==3){
    core_label=text_leaf(row,0,62,w,&meter_12,SUB,"MCU --",1,true);
    lv_obj_add_flag(core_label,LV_OBJ_FLAG_HIDDEN);
  }
#endif
 }
 arrange_home();
 apply();
#ifdef SOLIS_SIM
 lv_obj_update_layout(home);
 for(unsigned v=0;v<=3000;v++){
  char buf[12];
  if(v<1000)snprintf(buf,sizeof(buf),"%u.%uW",v/10,v%10);
  else snprintf(buf,sizeof(buf),"%uW",(v+5)/10);
  for(int j=0;j<UI_STYLE_COUNT;j++){
   const home_page *l=home_pages[j];
   assert(lv_txt_get_width(buf,strlen(buf),l->total_font,0,LV_TEXT_FLAG_NONE)<=l->total[0].w);
  }
  assert(lv_txt_get_width(buf,strlen(buf),&home_montserrat_24,0,LV_TEXT_FLAG_NONE)<=PORT_WIDTH-8);
 }
 assert(lv_txt_get_width("88.8V",5,&home_montserrat_14,0,LV_TEXT_FLAG_NONE)<=PORT_WIDTH/2-6);
 assert(lv_txt_get_width("8.88A",5,&home_montserrat_14,0,LV_TEXT_FLAG_NONE)<=PORT_WIDTH/2-6);
 assert(lv_txt_get_width("188.8",5,&home_montserrat_14,0,LV_TEXT_FLAG_NONE)<=44);
 if(!meter_style())assert(lv_txt_get_width("reserved",8,&home_OPPO_12,0,LV_TEXT_FLAG_NONE)<=layout->port.protocol.w);
 assert(lv_indev_search_obj(home,&(lv_point_t){231,65})==power);
 assert(lv_indev_search_obj(home,&(lv_point_t){370,65})==power);
 assert(lv_indev_search_obj(home,&(lv_point_t){263,74})==power);
 assert(lv_indev_search_obj(home,&(lv_point_t){379,188})==heat);
 assert(lv_indev_search_obj(home,&(lv_point_t){448,181})==gear);
#endif
}
#ifdef SOLIS_SIM
void water_bounds(lv_area_t *r){
 assert(layout->wave);
 lv_obj_get_coords(orb,r);
 assert(lv_area_get_width(r)==ORB_SIZE && lv_area_get_height(r)==ORB_SIZE);
}
void check_missing_temp(void){
 solis_live(0,true,true,0,98,(int[]){-1,0,415,2500,510,482},(int[]){41,0,201},false);
 const char *mos[]={"51.0","41.5","NA"},*ic[]={"41","NA","NA"};
 for(int i=0;i<3;i++){
  assert(!strcmp(lv_label_get_text(mos_temp[i]),mos[i]));
  assert(!strcmp(lv_label_get_text(ic_temp[i]),ic[i]));
 }
 assert(!strcmp(lv_label_get_text(fan_label),"OFF"));
}
void verify_pack_power(void){
 const int temperatures[6]={385,371,462,440,408,437},ic[3]={41,51,39};
 assert(lv_obj_get_parent(battery_watts)==metrics);
 lv_obj_update_layout(home);
 lv_area_t gauge,watts,volts,cells,capacity;
 lv_obj_get_coords(g_scui.cap_val[1],&capacity);
 lv_obj_get_coords(orb,&gauge);
 lv_obj_get_coords(lv_obj_get_parent(cell_strip),&cells);
 lv_obj_get_coords(battery_watts,&watts);
 lv_obj_get_coords(g_scui.cap_val[5],&volts);
 assert(gauge.x2<watts.x1 && gauge.y2<cells.y1);
 assert(lv_txt_get_width("100%",4,&home_montserrat_24,0,LV_TEXT_FLAG_NONE)<=layout->percent.w);
 assert(lv_obj_get_style_text_font(battery_watts,0)==&pack_font);
 assert(watts.y2<capacity.y1 && capacity.y2<volts.y1 && capacity.x1==watts.x1 && capacity.x2==watts.x2);
 assert(lv_txt_get_width("88888mAh",8,&home_montserrat_14,0,LV_TEXT_FLAG_NONE)<=layout->capacity.w);
#if BQ_DETAILS
 lv_area_t amps;
 lv_obj_get_coords(home_current,&amps);
 assert(gauge.y2<volts.y1 && volts.y1==amps.y1 && volts.x2<amps.x1 && amps.y2<cells.y1);
#endif
 for(int v=0;v<=3000;v++){
  char text[16];
  format_pack_power(text,sizeof text,v*0.1f,true);
  assert(lv_txt_get_width(text,strlen(text),&pack_font,0,LV_TEXT_FLAG_NONE)<=layout->watts.w);
 }
 solis_live(300,true,true,10,98,temperatures,ic,true);
 assert(!strcmp(lv_label_get_text(battery_watts),"300W"));
 assert(lv_obj_get_style_text_font(battery_watts,0)==&pack_font);
 solis_live(99.9f,true,true,10,98,temperatures,ic,true);
 assert(!strcmp(lv_label_get_text(battery_watts),"99.9W"));
 solis_live(13.4f,true,true,68,98,temperatures,ic,true);
 assert(lv_obj_get_parent(g_scui.cap_val[1])==metrics);
 assert(!strcmp(lv_label_get_text(totals[0]),"100W"));
 assert(!strcmp(lv_label_get_text(totals[1]),"83.0W"));
 assert(!strcmp(lv_label_get_text(battery_watts),"13.4W"));
 solis_live(-69.26f,true,true,30,98,temperatures,ic,true);
 assert(!strcmp(lv_label_get_text(battery_watts),"69.3W"));
 assert(!strcmp(lv_label_get_text(net_dir),"OUT"));
 solis_live(0,true,false,0,98,temperatures,ic,true);
 assert(!strcmp(lv_label_get_text(battery_watts),"--"));
 assert(!strcmp(lv_label_get_text(totals[0]),"100W"));
 solis_live(13.4f,true,true,68,98,temperatures,ic,true);
 assert(!strcmp(lv_label_get_text(net_dir),"IN"));
}
void verify_ports(unsigned mask){
 lv_obj_update_layout(home);
 assert(lv_indev_search_obj(home,&(lv_point_t){105,214})==metrics);
 assert(lv_indev_search_obj(home,&(lv_point_t){330,214})==thermal);
 assert(lv_indev_search_obj(home,&(lv_point_t){447,214})==gear_button);
 assert(lv_indev_search_obj(home,&(lv_point_t){379,188})==thermal);
 assert(lv_indev_search_obj(home,&(lv_point_t){448,181})==gear_button);
 assert(lv_indev_search_obj(home,&(lv_point_t){310,80})==lv_obj_get_parent(totals[0]));
 for(int i=0;i<4;i++){
  bool active=(mask&(1u<<i))!=0;
  lv_obj_t *tile=lv_obj_get_parent(g_scui.ch_dir[i]);
  assert(!lv_obj_has_flag(g_scui.ch_dir[i],LV_OBJ_FLAG_HIDDEN));
  lv_obj_t *data[]={g_scui.ch_p[i],g_scui.ch_pill[i],g_scui.ch_v[i],g_scui.ch_i[i]};
  for(int j=0;j<4;j++){
    bool show=active && !(meter_style() && i==3 && j==1);
    assert(lv_obj_has_flag(data[j],LV_OBJ_FLAG_HIDDEN)!=show);
  }
  if(i<3){
   const char *ics[]={"41","51","39"},*mos[]={"43.7","46.2","38.5"};
   assert(lv_obj_get_parent(mos_temp[i])==thermal && lv_obj_get_parent(ic_temp[i])==thermal);
   assert(!strcmp(lv_label_get_text(ic_temp[i]),ics[i]));
   assert(!strcmp(lv_label_get_text(mos_temp[i]),mos[i]));
  }
  assert(lv_obj_has_flag(idle_name[i],LV_OBJ_FLAG_HIDDEN)==(active&&!meter_style()));
  if(meter_style() && active)assert(lv_obj_get_x(idle_name[i])+lv_obj_get_width(idle_name[i])<=lv_obj_get_x(g_scui.ch_dir[i]));
  if(!active){
   const char *names[]={"USB1","USB2","USB3","XT30"};
   const char *lanes[]={"C1","C2","C3","XT30"};
   assert(!strcmp(lv_label_get_text(idle_name[i]),meter_style()?lanes[i]:names[i]));
   assert(!strcmp(lv_label_get_text(g_scui.ch_dir[i]),"IDLE"));
   lv_area_t name,status;
   lv_obj_get_coords(idle_name[i],&name);
   lv_obj_get_coords(g_scui.ch_dir[i],&status);
   if(meter_style())assert(name.x2<status.x1 && name.y1+name.y2==status.y1+status.y2);
   else assert(name.y2<status.y1 && name.x1==status.x1 && name.x2==status.x2);
#ifdef SOLIS_PANEL
   if(i==3 && meter_style()){
     lv_area_t core;
     lv_obj_get_coords(core_label,&core);
     assert(!lv_obj_has_flag(core_label,LV_OBJ_FLAG_HIDDEN) && status.y2<core.y1 && core.y2<320);
   }
#endif
  }else{
   assert(lv_obj_get_style_text_font(data[0],0)->line_height<lv_obj_get_style_text_font(totals[0],0)->line_height);
   lv_area_t power,voltage,dir,protocol;
   lv_obj_get_coords(data[0],&power);
   lv_obj_get_coords(data[1],&protocol);
   lv_obj_get_coords(data[2],&voltage);
   lv_obj_get_coords(g_scui.ch_dir[i],&dir);
   assert(power.y2<voltage.y1);
   if(!meter_style() || i!=3)assert(dir.x2<protocol.x1);
   assert(dir.y2<power.y1 || dir.y1>voltage.y2);
   assert(protocol.y1==dir.y1 && protocol.y2==dir.y2);
   assert(LV_MIN(dir.y1,power.y1)>=PORT_Y+4 && LV_MAX(dir.y2,voltage.y2)<PORT_Y+PORT_HEIGHT-4);
  }
  // Check both sides of every physical port boundary in both styles.
  int x=8+i*116;
  lv_area_t r;
  lv_obj_get_coords(tile,&r);
  assert(r.x1==x && r.x2==x+115 && r.y1==225 && r.y2==313);
  assert(lv_indev_search_obj(home,&(lv_point_t){x+58,r.y1})==tile);
  assert(lv_indev_search_obj(home,&(lv_point_t){x+58,r.y2})==tile);
  assert(lv_indev_search_obj(home,&(lv_point_t){x,256})==tile);
  assert(lv_indev_search_obj(home,&(lv_point_t){x+115,256})==tile);
  assert(lv_indev_search_obj(home,&(lv_point_t){x+58,298})==tile);
 }
}
#endif
