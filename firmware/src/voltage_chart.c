#include "solis.h"
#include "wall_clock.h"
/* Per-cell average voltage by sample index. Sampling continues across screens. */
#include "voltage_chart.h"
#include "lvgl.h"
#include "language.h"
#include "sys_config.h"
#include "SW6306.h"
#include "INA226.h"
#include "xt30.h"
#include "BQ40Z80.h"
#include "gui_guider.h"
#include "FreeRTOS.h"
#include "task.h"
#include "at32f435_437_flash.h"
#include <stdio.h>
#include <string.h>

LV_FONT_DECLARE(lv_font_SourceHanSerifSC_Regular_20);

vc_state_t g_vc_state;
extern INA226 ina226_dev;

/* Flash存当前组数据点: 元数据2B + volt_mv[512]=1024B + cap_uah[512]=2048B = 3084B
 * AT32F435 Bank2扇区=2KB, 要擦2个扇区(0x0839F000+0x0839F800) */
#define VC_FLASH_ADDR           0x0839F000U
#define VC_FLASH_SECTOR_SIZE    2048U /* Bank2扇区大小 */
#define VC_FLASH_SECTORS        2 /* 3084B要占2个扇区 */
#define VC_FLASH_MAGIC          0x56434801U

typedef struct {
    uint32_t magic; /* 魔数校验 */
    uint8_t  cur_group; /* 当前组号 */
    uint8_t  reserved1; /* 对齐填充 */
    uint16_t point_count; /* 数据点数量 */
    int32_t  cap_accum_uah; /* 累计容量 */
    int16_t  volt_mv[VC_MAX_POINTS]; /* 电压值数组(mV) */
    int32_t  cap_uah[VC_MAX_POINTS]; /* 容量值数组(uAh) */
#if BMS_LINK
    // Append only. Older records have no date and keep their original offsets.
    uint32_t started,inverse;
#endif
} vc_flash_data_t;
_Static_assert(sizeof(vc_flash_data_t)<=VC_FLASH_SECTOR_SIZE*VC_FLASH_SECTORS,"chart storage");
#if BMS_LINK
static uint32_t group_start[VC_MAX_GROUPS];
static lv_obj_t *start_label;
#endif

static uint8_t g_interval_min = 1;
/* Flash写入缓冲区,用静态全局变量避免占用任务栈(aux任务栈仅2KB) */
static vc_flash_data_t g_flash_buf;


static void save_to_flash(void);
static void load_from_flash(void);
static void render(void);
static void command(lv_event_t *e);
static void record_btn_cb(lv_event_t *e);
static lv_obj_t *chart_screen,*plot,*data_list,*curve,*marker,*empty,*tabs[2];
static lv_obj_t *stats[3],*ticks_y[3],*ticks_x[5],*group,*interval,*rec,*controls[5];
static lv_point_t line[VC_MAX_POINTS];
static bool table;
enum { GRAPH, TABLE, PREV, NEXT, LATEST, MINUS, PLUS, RECORD };
static lv_obj_t *box(lv_obj_t *p,int x,int y,int w,int h,int radius,int color){
    lv_obj_t *o=lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_clear_flag(o,LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(o,x,y);
    lv_obj_set_size(o,w,h);
    lv_obj_set_style_radius(o,radius>=8 && solis_controls()->chart_radius?solis_controls()->chart_radius:radius,0);
    lv_obj_set_style_bg_opa(o,LV_OPA_COVER,0);
    lv_obj_set_style_bg_color(o,sol(color),0);
    return o;
}
static lv_obj_t *text(lv_obj_t *p,const char *s,int x,int y,const lv_font_t *font,int role){
    lv_obj_t *o=lv_label_create(p);
    lv_obj_set_style_text_font(o,font,0);
    lv_obj_set_style_text_color(o,sol(role),0);
    lv_label_set_text(o,s);
    lv_obj_set_pos(o,x,y);
    return o;
}
static lv_obj_t *button(lv_obj_t *p,int x,int y,int w,int h,const char *s,const lv_font_t *font,int action){
    lv_obj_t *b=box(p,x,y,w,h,10,PANEL);
    lv_obj_add_flag(b,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(b,sol(LINE),LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(b,sol(PAPER),LV_STATE_DISABLED);
    lv_obj_center(text(b,s,0,0,font,INK));
    lv_obj_add_event_cb(b,command,LV_EVENT_CLICKED,(void*)(intptr_t)action);
    return b;
}
static void color_button(lv_obj_t *b,int color,int fg){
    lv_obj_set_style_bg_color(b,sol(color),0);
    lv_obj_set_style_text_color(lv_obj_get_child(b,0),sol(fg),0);
}
static void visible(lv_obj_t *o,bool show){
    if(show)lv_obj_clear_flag(o,LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(o,LV_OBJ_FLAG_HIDDEN);
}
static void enabled(lv_obj_t *o,bool enable){
    lv_obj_set_style_text_color(lv_obj_get_child(o,0),sol(enable?INK:LINE),0);
    if(enable)lv_obj_clear_state(o,LV_STATE_DISABLED);
    else lv_obj_add_state(o,LV_STATE_DISABLED);
}
static void go_home(lv_event_t *e){
    (void)e;
    extern void bg_selector_back_to_main(void);
    bg_selector_back_to_main();
    voltage_chart_close();
}
void voltage_chart_init(void){
    memset(&g_vc_state,0,sizeof(g_vc_state));
#if BMS_LINK
    memset(group_start,0,sizeof group_start);
#endif
    load_from_flash();
}
void voltage_chart_close(void){
    if(chart_screen)lv_obj_del(chart_screen);
    chart_screen=NULL;
}

#define LEFT 58
#define TOP 19
#define WIDTH 382
#define HEIGHT 90
static void axes(void){
    for(int i=0;i<3;i++){
        box(plot,LEFT,TOP+i*HEIGHT/2,WIDTH+1,1,0,LINE);
        ticks_y[i]=text(plot,"",7,TOP+i*HEIGHT/2-7,&lv_font_montserrat_12,SUB);
    }
    for(int i=0;i<5;i++){
        int x=LEFT+WIDTH*i/4;
        if(i && i!=4)box(plot,x,TOP,1,HEIGHT,0,LINE);
        ticks_x[i]=text(plot,"",0,0,&lv_font_montserrat_12,SUB);
        lv_obj_align(ticks_x[i],LV_ALIGN_TOP_MID,x-232,TOP+HEIGHT+7);
    }
    curve=lv_line_create(plot);
    lv_obj_set_pos(curve,0,0);
    lv_obj_set_style_line_width(curve,2,0);
    lv_obj_set_style_line_color(curve,sol(ACCENT),0);
    marker=box(plot,0,0,8,8,4,ACCENT);
}

void voltage_chart_open(void){
    if(chart_screen){lv_scr_load(chart_screen);return;}
    table=false;
    chart_screen=box(NULL,0,0,480,320,0,PAPER);
    solis_back(chart_screen,go_home,0,0,52,48);
    const lv_font_t *font=solis_menu_font();
    text(chart_screen,solis_tr("充放电记录","充放電記錄","Charge log"),56,13,font,INK);
#if BMS_LINK
    start_label=text(chart_screen,"",0,0,&lv_font_montserrat_12,SUB);
    lv_obj_set_style_text_align(start_label,LV_TEXT_ALIGN_RIGHT,0);
    lv_obj_align(start_label,LV_ALIGN_TOP_RIGHT,-204,9);
#endif
    tabs[0]=button(chart_screen,289,4,89,42,solis_tr("曲线","曲線","Curve"),font,GRAPH);
    tabs[1]=button(chart_screen,383,4,89,42,solis_tr("明细","明細","Samples"),font,TABLE);
    lv_obj_t *card=box(chart_screen,8,52,464,205,13,PANEL);
    const char *names[]={solis_tr("单体均压","單體均壓","Avg cell"),solis_tr("累计电量","累計電量","Total"),solis_tr("采样","採樣","Samples")};
    for(int i=0;i<3;i++){
        int x=12+155*i;
        if(i)box(card,x-11,11,1,40,0,LINE);
        text(card,names[i],x,3,font,SUB);
        stats[i]=text(card,"--",x,26,&lv_font_montserrat_24,i?INK:ACCENT);
    }
    box(card,12,56,440,1,0,LINE);
    plot=box(card,0,58,464,147,0,PANEL);
    axes();
    data_list=box(card,4,60,456,144,0,PANEL);
    empty=text(card,"",0,0,font,SUB);
    lv_obj_align(empty,LV_ALIGN_CENTER,0,28);
    const lv_font_t *icon=&lv_font_montserrat_16;
    controls[0]=button(chart_screen,8,264,42,48,LV_SYMBOL_LEFT,icon,PREV);
    group=text(chart_screen,"",0,0,icon,INK);
    lv_obj_align(group,LV_ALIGN_CENTER,-170,128);
    controls[1]=button(chart_screen,90,264,42,48,LV_SYMBOL_RIGHT,icon,NEXT);
    controls[2]=button(chart_screen,137,264,42,48,LV_SYMBOL_NEXT,icon,LATEST);
    controls[3]=button(chart_screen,189,264,42,48,LV_SYMBOL_MINUS,icon,MINUS);
    interval=text(chart_screen,"",0,0,&lv_font_montserrat_14,INK);
    lv_obj_align(interval,LV_ALIGN_CENTER,27,128);
    controls[4]=button(chart_screen,303,264,42,48,LV_SYMBOL_PLUS,icon,PLUS);
    rec=button(chart_screen,355,264,117,48,"",font,RECORD);
    lv_scr_load(chart_screen);
    render();
}
#ifdef SOLIS_SERVICES
#include "acquisition.h"
static uint16_t record_snapshot(bool stop)
{
    uint16_t mv;
    record_integral r=acquisition_record_snapshot(stop,&mv);
    g_vc_state.cap_accum_uah=record_uah(r.ua_ms);
    g_vc_state.last_current_tick=r.last_ms;
    return mv;
}
#endif
static void end_record(void)
{
    g_vc_state.recording=0;
#ifdef SOLIS_SERVICES
    record_snapshot(true);
#endif
}

/* 休眠触发时调用,停止记录并保存数据到Flash */
void voltage_chart_stop_and_save(void)
{
    if(g_vc_state.recording)
    {
        end_record();
        save_to_flash();
        g_vc_state.need_refresh=1;
    }
}


/* Use a minimum 200 mV span so small fluctuations do not fill the plot. */
static void draw_curve(const vc_group_t *g,int n){
    int lo=g->points[0].volt_mv,hi=lo;
    for(int i=1;i<n;i++){
        int v=g->points[i].volt_mv;
        lo=LV_MIN(lo,v); hi=LV_MAX(hi,v);
    }
    int bottom=LV_MAX(0,(lo-20)/100*100);
    int top=LV_MAX(bottom+200,(hi+119)/100*100);
    for(int i=0;i<3;i++){
        int mv=top-(top-bottom)*i/2;
        lv_label_set_text_fmt(ticks_y[i],"%d.%02dV",mv/1000,mv/10%100);
    }
    int last=-1;
    for(int i=0;i<5;i++){
        int sample=(n-1)*i/4;
        visible(ticks_x[i],sample!=last);
        lv_label_set_text_fmt(ticks_x[i],"#%d",sample+1);
        lv_obj_set_x(ticks_x[i],LEFT-232+WIDTH*sample/LV_MAX(1,n-1));
        last=sample;
    }
    for(int i=0;i<n;i++){
        int v=LV_MAX(bottom,(int)g->points[i].volt_mv);
        line[i].x=LEFT+i*WIDTH/LV_MAX(1,n-1);
        line[i].y=TOP+HEIGHT-(v-bottom)*HEIGHT/(top-bottom);
    }
    visible(curve,n>1);
    if(n>1)lv_line_set_points(curve,line,n);
    lv_obj_set_pos(marker,line[n-1].x-4,line[n-1].y-4);
}

/* A short virtual list keeps 512 samples within the LVGL coordinate range. */
#define VC_ROW_H 24
#define VC_ROWS 6
#define SCROLL_STEP 15
static lv_obj_t *cells[VC_ROWS][3];
static uint16_t view_count;
static int first_row;
static lv_obj_t *column(lv_obj_t *parent, int col, int row)
{
    const int left[] = {0,82,238}, width[] = {82,156,218};
    lv_obj_t *label = lv_label_create(parent);
    lv_obj_set_size(label,width[col],VC_ROW_H);
    lv_obj_set_pos(label,left[col],row<0?0:row*VC_ROW_H);
    lv_obj_set_style_text_align(label,LV_TEXT_ALIGN_RIGHT,0);
    lv_obj_set_style_pad_right(label,14,0);
    lv_obj_set_style_pad_top(label,4,0);
    lv_obj_set_style_text_font(label,&lv_font_montserrat_14,0);
    lv_obj_set_style_bg_opa(label,255,0);
    lv_obj_set_style_bg_color(label,sol(row<0?SOFT:row%2?PANEL:INSET),0);
    lv_obj_set_style_text_color(label,sol(row<0?ACCENT:INK),0);
    return label;
}

static void show_samples(int first)
{
    if(first==first_row) return;
    first_row=first;
    vc_group_t *g=&g_vc_state.groups[g_vc_state.view_group];
    for(int j=0;j<VC_ROWS;j++){
        int i=first+j;
        for(int k=0;k<3;k++){
            lv_obj_t *label=cells[j][k];
            if(i>=view_count) { lv_obj_add_flag(label,LV_OBJ_FLAG_HIDDEN); continue; }
            lv_obj_clear_flag(label,LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_y(label,first*SCROLL_STEP+j*VC_ROW_H);
        }
        if(i>=view_count) continue;
        lv_label_set_text_fmt(cells[j][0],"%u",(unsigned)(i+1));
        lv_label_set_text_fmt(cells[j][1],"%d",(int)g->points[i].volt_mv);
        lv_label_set_text_fmt(cells[j][2],"%d",(int)(g->points[i].cap_uah/1000));
    }
}
static void table_scroll(lv_event_t *e)
{
    int y=lv_obj_get_scroll_y(lv_event_get_target(e));
    show_samples(y<0?0:y/SCROLL_STEP);
}

static void refresh_data_list(void)
{
    if(!data_list) return;
    int first=-1;
    if(lv_obj_get_child_cnt(data_list)){
        lv_obj_t *old=lv_obj_get_child(data_list,-1);
        if(lv_obj_get_scroll_bottom(old)>0)first=lv_obj_get_scroll_y(old)/SCROLL_STEP;
    }
    lv_obj_clean(data_list);
    vc_group_t *grp=&g_vc_state.groups[g_vc_state.view_group];
    view_count=grp->valid?LV_MIN(grp->count,VC_MAX_POINTS):0;
    const char *title[]={"#","mV","mAh"};
    for(int k=0;k<3;k++)lv_label_set_text(column(data_list,k,-1),title[k]);
    lv_obj_t *scroll=lv_obj_create(data_list);
    lv_obj_remove_style_all(scroll);
    lv_obj_set_size(scroll,456,5*VC_ROW_H);
    lv_obj_set_pos(scroll,0,VC_ROW_H);
    lv_obj_set_scroll_dir(scroll,LV_DIR_VER);
    lv_obj_clear_flag(scroll,LV_OBJ_FLAG_SCROLL_ELASTIC);
    lv_obj_set_scrollbar_mode(scroll,LV_SCROLLBAR_MODE_ACTIVE);
    lv_obj_t *body=lv_obj_create(scroll);
    lv_obj_remove_style_all(body);
    lv_obj_set_size(body,456,5*VC_ROW_H+LV_MAX(0,(int)view_count-5)*SCROLL_STEP);
    lv_obj_clear_flag(body,LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE);
    for(int j=0;j<VC_ROWS;j++)
        for(int k=0;k<3;k++)cells[j][k]=column(body,k,j);
    first_row=-1;
    if(first<0 || first+5>view_count)first=LV_MAX(0,(int)view_count-5);
    show_samples(first);
    lv_obj_add_event_cb(scroll,table_scroll,LV_EVENT_SCROLL,NULL);
    lv_obj_scroll_to_y(scroll,first*SCROLL_STEP,LV_ANIM_OFF);
}


static void render(void){
    vc_group_t *g=&g_vc_state.groups[g_vc_state.view_group];
    int n=g->valid?LV_MIN(g->count,VC_MAX_POINTS):0;
    bool busy=g_vc_state.recording;
#if BMS_LINK
    uint32_t stamp=group_start[g_vc_state.view_group];
    if(stamp){
        uint8_t p[6];wall_split(stamp,p);
        char line[32];
        snprintf(line,sizeof line,"20%02u-%02u-%02u\n%02u:%02u:%02u",p[0],p[1],p[2],p[3],p[4],p[5]);
        lv_label_set_text(start_label,line);
    }else lv_label_set_text(start_label,n || busy?"----/--/--\n--:--:--":"");
#endif
    solis_recording(busy);
    lv_label_set_text_fmt(group,"G%d",g_vc_state.view_group+1);
    lv_label_set_text_fmt(interval,"%d min",g_interval_min);
    lv_label_set_text_fmt(stats[2],"%d / %d",n,VC_MAX_POINTS);
    color_button(tabs[0],table?PANEL:ACTION,table?SUB:WHITE);
    color_button(tabs[1],table?ACTION:PANEL,table?WHITE:SUB);
    color_button(rec,busy?WARN:ACTION,WHITE);
    lv_label_set_text(lv_obj_get_child(rec,0),busy?solis_tr("停止","停止","Stop"):solis_tr("开始","開始","Start"));
    enabled(controls[0],!busy);
    enabled(controls[1],!busy);
    enabled(controls[2],!busy && g_vc_state.view_group!=g_vc_state.cur_group);
    enabled(controls[3],g_interval_min>1);
    enabled(controls[4],g_interval_min<10);
    visible(plot,n && !table);
    visible(data_list,n && table);
    visible(empty,!n);
    if(!n){
        lv_obj_set_style_text_font(stats[1],&lv_font_montserrat_24,0);
        lv_label_set_text(stats[0],"-- V");
        lv_label_set_text(stats[1],"-- mAh");
        lv_label_set_text(empty,busy?solis_tr("等待首次采样","等待首次採樣","Waiting for first sample"):
            solis_tr("暂无记录","暫無記錄","No samples"));
        return;
    }
    int mv=g->points[n-1].volt_mv;
    lv_obj_set_style_text_font(stats[1],g->points[n-1].cap_uah>=10000000?&lv_font_montserrat_16:&lv_font_montserrat_24,0);
    if(mv>0)lv_label_set_text_fmt(stats[0],"%d.%03d V",mv/1000,mv%1000);
    else lv_label_set_text(stats[0],"-- V");
    lv_label_set_text_fmt(stats[1],"%d mAh",(int)(g->points[n-1].cap_uah/1000));
    if(table)refresh_data_list();
    else draw_curve(g,n);
}
/* ---------- Flash持久化 ---------- */
static void save_to_flash(void)
{
    /* Starting and then cancelling before the first sample must not erase the last log. */
    if(!g_vc_state.groups[g_vc_state.cur_group].count)return;
    /* 使用静态全局缓冲区g_flash_buf,避免3KB局部变量撑爆aux任务栈(仅2KB) */
    memset(&g_flash_buf, 0, sizeof(g_flash_buf));
    g_flash_buf.magic = VC_FLASH_MAGIC;
    g_flash_buf.cur_group = g_vc_state.cur_group;
#if BMS_LINK
    g_flash_buf.reserved1=0x54;
    g_flash_buf.started=group_start[g_vc_state.cur_group];
    g_flash_buf.inverse=~g_flash_buf.started;
#endif
    vc_group_t * grp = &g_vc_state.groups[g_vc_state.cur_group];
    g_flash_buf.point_count = grp->count;
    g_flash_buf.cap_accum_uah = g_vc_state.cap_accum_uah;
    for(uint16_t i = 0; i < grp->count && i < VC_MAX_POINTS; i++)
    {
        g_flash_buf.volt_mv[i] = grp->points[i].volt_mv;
        g_flash_buf.cap_uah[i] = grp->points[i].cap_uah;
    }

    flash_unlock();
    /* 擦除2个扇区(每个2KB),因为vc_flash_data_t=3084B > 2KB */
    flash_sector_erase(VC_FLASH_ADDR);
    flash_sector_erase(VC_FLASH_ADDR + VC_FLASH_SECTOR_SIZE);
    uint32_t * src = (uint32_t *)&g_flash_buf;
    for(uint32_t i = 0; i < (sizeof(vc_flash_data_t) + 3) / 4; i++)
    {
        flash_word_program(VC_FLASH_ADDR + i * 4, src[i]);
    }
    flash_lock();
}

static void load_from_flash(void)
{
    /* 从Flash恢复当前组的实际数据点 */
#ifdef SOLIS_SIM
    vc_flash_data_t *fdata=&g_flash_buf;
#else
    vc_flash_data_t *fdata=(vc_flash_data_t *)VC_FLASH_ADDR;
#endif
    if(fdata->magic != VC_FLASH_MAGIC) return;
    if(fdata->cur_group >= VC_MAX_GROUPS) return;
    if(fdata->point_count > VC_MAX_POINTS || fdata->cap_accum_uah<0) return;

    uint8_t g = fdata->cur_group;
#if BMS_LINK
    if(fdata->reserved1==0x54 && fdata->inverse==~fdata->started &&
       fdata->started>=820540800u && fdata->started<3155760000u)group_start[g]=fdata->started;
#endif
    g_vc_state.cur_group = g;
    g_vc_state.view_group = g;
    g_vc_state.cap_accum_uah = fdata->cap_accum_uah;
    g_vc_state.groups[g].valid = 1;
    g_vc_state.groups[g].count = fdata->point_count;
    for(uint16_t i = 0; i < fdata->point_count; i++)
    {
        g_vc_state.groups[g].points[i].volt_mv = fdata->volt_mv[i];
        g_vc_state.groups[g].points[i].cap_uah = fdata->cap_uah[i];
    }
}

static void record_btn_cb(lv_event_t * e)
{
    (void)e;
    if(g_vc_state.recording)
    {
        end_record();
        save_to_flash();
    }
    else
    {
        if(g_vc_state.groups[g_vc_state.cur_group].count)
            g_vc_state.cur_group = (g_vc_state.cur_group + 1) % VC_MAX_GROUPS;
        g_vc_state.groups[g_vc_state.cur_group].count = 0;
        g_vc_state.groups[g_vc_state.cur_group].valid = 1;
#if BMS_LINK
        group_start[g_vc_state.cur_group]=wall_now();
#endif
        g_vc_state.view_group = g_vc_state.cur_group;
        g_vc_state.cap_accum_uah = 0;
        g_vc_state.last_current_tick = xTaskGetTickCount();
        g_vc_state.last_save_tick = xTaskGetTickCount();
#ifdef SOLIS_SERVICES
        acquisition_record_start();
#endif
        g_vc_state.recording = 1;
    }
    lv_obj_clean(data_list);
    render();
}
static void replace_group(void){
    if(!g_vc_state.recording)record_btn_cb(NULL);
}
static void command(lv_event_t *e){
    int id=(intptr_t)lv_event_get_user_data(e);
    if(id==RECORD){
        int next=(g_vc_state.cur_group+1)%VC_MAX_GROUPS;
        if(!g_vc_state.recording && g_vc_state.groups[g_vc_state.cur_group].count &&
           g_vc_state.groups[next].count){
            char title[68],summary[50];
            snprintf(title,sizeof(title),solis_tr("覆盖 G%d 的记录？","覆蓋 G%d 的記錄？","Replace log G%d?"),next+1);
            snprintf(summary,sizeof(summary),"%d / %d",g_vc_state.groups[next].count,VC_MAX_POINTS);
            solis_confirm(title,summary,replace_group);
        }else record_btn_cb(NULL);
        return;
    }
    if(id==GRAPH || id==TABLE)table=id==TABLE;
    if(id>=PREV && id<=LATEST){
        if(g_vc_state.recording)return;
        int i=g_vc_state.view_group;
        g_vc_state.view_group=id==LATEST?g_vc_state.cur_group:(i+VC_MAX_GROUPS+(id==NEXT?1:-1))%VC_MAX_GROUPS;
        lv_obj_clean(data_list);
    }
    if(id==MINUS && g_interval_min>1)g_interval_min--;
    if(id==PLUS && g_interval_min<10)g_interval_min++;
    render();
}

#ifndef SOLIS_SERVICES
static float terminal_current(void){
    /* 计算总电流(带符号): 放电为负, 充电为正 (符合BQ40Z80规范) */
    float total_current_a = 0.0f;

    /* SW6306 Dev1: 放电为负, 充电为正 */
    if(SW6306_Dev1.data.sys_state.discharge)
        total_current_a -= SW6306_Dev1.data.adc_data[3];
    else if(SW6306_Dev1.data.sys_state.charge)
        total_current_a += SW6306_Dev1.data.adc_data[3];

    /* SW6306 Dev2: 放电为负, 充电为正 */
    if(SW6306_Dev2.data.sys_state.discharge)
        total_current_a -= SW6306_Dev2.data.adc_data[3];
    else if(SW6306_Dev2.data.sys_state.charge)
        total_current_a += SW6306_Dev2.data.adc_data[3];

    /* SW6306 Dev3: 放电为负, 充电为正 */
    if(SW6306_Dev3.data.sys_state.discharge)
        total_current_a -= SW6306_Dev3.data.adc_data[3];
    else if(SW6306_Dev3.data.sys_state.charge)
        total_current_a += SW6306_Dev3.data.adc_data[3];

    /* INA226: 硬件接线方向和SW6306相反,需取反使方向一致(充电为正,放电为负) */
    total_current_a -= (float)ina226_dev.Result.Current_uA / 1000000.0f;
    return total_current_a;
}

#endif
/* 采样, 在aux任务里调: 间隔g_interval_min分钟, 只更新RAM并置need_refresh
 * recording=1就一直采, 跨页面不中断 */
void voltage_chart_task(void)
{
    if(!g_vc_state.recording) return;

    uint32_t now = xTaskGetTickCount();

#ifdef SOLIS_SERVICES
    // Integrate on publication. This task only takes a snapshot for the log.
    uint16_t mv=record_snapshot(false);
    if(!mv || mv==UINT16_MAX)return;
#else
    /* === 1. 容量累加(每次调用都执行,500ms一次=每秒2次) === */
    uint32_t dt_ms = (now - g_vc_state.last_current_tick) * portTICK_PERIOD_MS;
    g_vc_state.last_current_tick = now;
    /* 限制dt防止异常(如刚启动记录或任务被阻塞恢复后dt过大) */
    if(dt_ms > 5000) dt_ms = 500;

    float total_current_a,batt_v;
    if(xt30_internal()){
        xt30_sample_t s=xt30_sample();
        if(!s.valid)return; // No stale voltage sample or integration through a data gap.
        total_current_a=xt30_pack_ma(s,bq40z80_is_online(),g_bq_cur_ma)/1000.0f;
        batt_v=s.mv/1000.0f;
    }else{
        total_current_a=terminal_current();
        batt_v=(float)ina226_dev.Result.BusVoltage_uV/1000000.0f;
    }

    /* 累计容量(uAh): 无论充电还是放电,容量都按绝对值递增 */
    /* 横轴是采样序号。累计电量在摘要和明细中展示。 */
    /* 公式: Q(uAh) = |I(A)| * t(ms) / 3.6 */
    float abs_current_a = (total_current_a >= 0.0f) ? total_current_a : -total_current_a;
    float delta=abs_current_a*(float)dt_ms/3.6f;
    if(delta>0){
        if(delta>=(float)(INT32_MAX-g_vc_state.cap_accum_uah))g_vc_state.cap_accum_uah=INT32_MAX;
        else g_vc_state.cap_accum_uah+=(int32_t)delta;
    }

#endif
    /* === 2. 检查是否到达保存时间 === */
    uint32_t save_interval_ms = (uint32_t)g_interval_min * 60 * 1000;
    if((now - g_vc_state.last_save_tick) < pdMS_TO_TICKS(save_interval_ms))
        return;

    g_vc_state.last_save_tick = now;

    /* === 3. 保存数据点到Flash === */
    vc_group_t * grp = &g_vc_state.groups[g_vc_state.cur_group];
    if(grp->count >= VC_MAX_POINTS)
    {
        end_record();
        save_to_flash();
        g_vc_state.need_refresh = 1;
        return;
    }

    /* 采样电压: 使用INA226总线电压(电池总电压),除以电池串数得到单体电压 */

    uint8_t cells = g_sys_config.cell_count;
    if(cells < 2) cells = 2;
#ifdef SOLIS_SERVICES
    int16_t volt_mv = mv / cells;
#else
    float cell_v = batt_v / (float)cells;
    int16_t volt_mv = (int16_t)(cell_v * 1000.0f);

#endif
    grp->points[grp->count].volt_mv = volt_mv;
    grp->points[grp->count].cap_uah = g_vc_state.cap_accum_uah;
    grp->count++;
    if(grp->count==VC_MAX_POINTS)end_record();

    save_to_flash();

    g_vc_state.need_refresh = 1;
}

void voltage_chart_refresh(void){
    if(!g_vc_state.need_refresh)return;
    g_vc_state.need_refresh=0;
    solis_recording(g_vc_state.recording);
    if(chart_screen)render();
}
#ifdef SOLIS_SIM
static void tap(int x,int y){
    lv_obj_update_layout(chart_screen);
    lv_point_t point={x,y};
    lv_obj_t *o=lv_indev_search_obj(chart_screen,&point);
    if(!o)abort();
    lv_event_send(o,LV_EVENT_CLICKED,NULL);
}
void check_chart(void){
    memset(&g_vc_state,0,sizeof(g_vc_state));
    vc_group_t*g=&g_vc_state.groups[0];g->count=VC_MAX_POINTS;g->valid=1;
    for(int i=0;i<VC_MAX_POINTS;i++){g->points[i].volt_mv=3400+i*8/5+(i%8)*5;g->points[i].cap_uah=i*10000;}
    lv_point_t power={386,60};
    lv_event_send(lv_indev_search_obj(lv_scr_act(),&power),LV_EVENT_CLICKED,NULL);
    if(!chart_screen || lv_scr_act()!=chart_screen)abort();
    snap("chart");
    if(strcmp(lv_label_get_text(ticks_y[0]),"4.30V") ||
       strcmp(lv_label_get_text(ticks_y[2]),"3.30V") ||
       line[511].x!=LEFT+WIDTH || line[511].y!=TOP+5)abort();
    tap(430,22);snap("samples");
    lv_obj_t *scroll=lv_obj_get_child(data_list,-1);
    if(first_row!=507||strcmp(lv_label_get_text(cells[4][0]),"512"))abort();
    lv_obj_scroll_to_y(scroll,0,LV_ANIM_OFF);
    if(first_row!=0)abort();
    lv_obj_scroll_to_y(scroll,200*SCROLL_STEP+10,LV_ANIM_OFF);
    if(first_row!=200)abort();
    tap(110,289);snap("chart-empty");
    tap(152,289);
    if(first_row!=507)abort();
    tap(322,290);if(g_interval_min!=2)abort();
    tap(210,290);tap(330,20);
    tap(400,290);snap("record");
    if(!g_vc_state.recording || g_vc_state.cur_group!=1)abort();
    tap(24,21);
    if(chart_screen || !g_vc_state.recording)abort();
    voltage_chart_open();
    g=&g_vc_state.groups[1];
    ina226_dev.Result.BusVoltage_uV=23220000;
    g_vc_state.cap_accum_uah=25000;
    g_vc_state.last_save_tick=xTaskGetTickCount()-pdMS_TO_TICKS(60000);
    voltage_chart_task();voltage_chart_refresh();snap("chart-first");
    if(g->count!=1 || lv_obj_has_flag(marker,LV_OBJ_FLAG_HIDDEN))abort();
    tap(400,290);
    if(g_vc_state.recording)abort();
    g_vc_state.groups[2].count=1;
    tap(400,290);snap("replace");solis_test_answer(false);
    if(g_vc_state.recording || g_vc_state.groups[2].count!=1)abort();
    tap(400,290);solis_test_answer(true);
    if(!g_vc_state.recording || g_vc_state.cur_group!=2)abort();
    g=&g_vc_state.groups[2];
    g->count=VC_MAX_POINTS-1;
    ina226_dev.Result.BusVoltage_uV=23640000;
    g_vc_state.last_save_tick=xTaskGetTickCount()-pdMS_TO_TICKS(60000);
    voltage_chart_task();
    voltage_chart_refresh();
    if(g_vc_state.recording || g->count!=VC_MAX_POINTS ||
        g->points[VC_MAX_POINTS-1].volt_mv<3939 || g->points[VC_MAX_POINTS-1].volt_mv>3941)abort();
    tap(24,21);
    voltage_chart_init();
#if BMS_LINK
    if(!group_start[2] || group_start[2]!=wall_now() || group_start[1])abort();
    g_flash_buf.reserved1=0;
    voltage_chart_init();
    if(group_start[2])abort();
#endif
    if(g_vc_state.cur_group!=2 || g_vc_state.groups[2].count!=VC_MAX_POINTS ||
       g_vc_state.groups[1].valid || g_vc_state.recording)abort();
    memset(&g_vc_state,0,sizeof(g_vc_state));
}
#endif
