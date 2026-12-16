#include "solis.h"
/* Per-cell average voltage over elapsed recording time (sample index for legacy logs). Sampling continues across screens. */
#include "voltage_chart.h"
#include "lvgl.h"
#include "language.h"
#include "sys_config.h"
#include "SW6306.h"
#include "INA226.h"
#include "gui_guider.h"
#include "FreeRTOS.h"
#include "task.h"
#include "at32f435_437_flash.h"
#include <stdio.h>
#include <string.h>

LV_FONT_DECLARE(lv_font_SourceHanSerifSC_Regular_20);

vc_state_t g_vc_state;
extern INA226 ina226_dev;

/* Preserve the 3084-byte legacy prefix. The time extension fits the same two sectors. */
#define VC_FLASH_ADDR           0x0839F000U
#define VC_FLASH_SECTOR_SIZE    2048U /* Bank2扇区大小 */
#define VC_FLASH_SECTORS        2
#define VC_TIME_TAG 0x54494D01U
#define VC_FLASH_MAGIC          0x56434801U

typedef struct {
    uint32_t magic; /* 魔数校验 */
    uint8_t  cur_group; /* 当前组号 */
    uint8_t  reserved1; /* 对齐填充 */
    uint16_t point_count; /* 数据点数量 */
    int32_t  cap_accum_uah; /* 累计容量 */
    int16_t  volt_mv[VC_MAX_POINTS]; /* 电压值数组(mV) */
    int32_t  cap_uah[VC_MAX_POINTS]; /* 容量值数组(uAh) */
    uint8_t delta_min[VC_MAX_POINTS]; /* minutes since previous sample or start */
    uint32_t time_tag;
} vc_flash_data_t;
_Static_assert(sizeof(vc_flash_data_t)<=VC_FLASH_SECTOR_SIZE*VC_FLASH_SECTORS,"log exceeds its flash allocation");

/* Zero first minute identifies a group without reliable timing. */
static uint16_t minutes[VC_MAX_GROUPS][VC_MAX_POINTS];
static uint32_t carry_ticks;
static const uint16_t *view_time(void){
    return minutes[g_vc_state.view_group];
}
#ifdef SOLIS_SIM
void simulate_charge_log(void){
    static const int knots[]={3400,3560,3650,3690,3710,3735,3715,3760,3790,
                             3825,3875,3950,4030,4130,4210,4245,4252};
    vc_group_t *g=&g_vc_state.groups[0];
    g->valid=1;g->count=VC_MAX_POINTS;
    for(int i=0;i<VC_MAX_POINTS;i++){
        int k=i/32;
        int mv=knots[k]+(knots[k+1]-knots[k])*(i%32)/32;
        if(i && i<480)mv+=((i*37 ^ (i*13>>2))%9)-4;
        g->points[i].volt_mv=i==511?4252:mv;
        g->points[i].cap_uah=i*10000;
        minutes[0][i]=i+1;
    }
}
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
static lv_obj_t *stats[3],*ticks_y[5],*ticks_x[5],*group,*interval,*rec,*controls[5];
static lv_point_t line[VC_MAX_POINTS];
static bool table;
enum { GRAPH, TABLE, PREV, NEXT, LATEST, MINUS, PLUS, RECORD };
static lv_obj_t *box(lv_obj_t *p,int x,int y,int w,int h,int radius,int color){
    lv_obj_t *o=lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_clear_flag(o,LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(o,x,y);
    lv_obj_set_size(o,w,h);
    lv_obj_set_style_radius(o,radius,0);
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
    lv_obj_t *b=box(p,x,y,w,h,5,action>=PREV?PAPER:PANEL);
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
    memset(minutes,0,sizeof(minutes));
    load_from_flash();
}
void voltage_chart_close(void){
    if(chart_screen)lv_obj_del(chart_screen);
    chart_screen=NULL;
}

/* Full-width plot. The grid, line and cursor share these local coordinates. */
enum { LEFT=60, TOP=13, WIDTH=398, NORMAL_H=128, LARGE_H=224, VC_ROW_H=28, ROWS=5 };
static lv_obj_t *tab_mark,*rec_dot,*units[2],*extreme[2],*cursor,*index_tag;
static lv_obj_t *header,*bar,*summary,*range,*expand,*grid[5],*guides[3],*avg;
static int plot_height;
static bool expanded;
static int selected;  /* -1 follows the newest point */
static int plot_count;
static uint8_t shade[WIDTH+1];

#ifdef SOLIS_WEB
__attribute__((export_name("log_view"))) int web_log_view(void){
    if(!chart_screen || chart_screen!=lv_scr_act())return 0;
    return expanded?2:table?3:1;
}
#endif

static void paint_area(lv_event_t *e){
    if(plot_count<2)return;
    lv_draw_ctx_t *ctx=lv_event_get_draw_ctx(e);
    lv_area_t a;
    lv_obj_get_coords(plot,&a);
    a.x1+=LEFT;a.y1+=TOP;
    a.x2=a.x1+WIDTH;a.y2=a.y1+plot_height;
    if(!_lv_area_is_on(&a,ctx->clip_area))return;

    // A flat tint avoids visible RGB565 bands, even on the dark palettes.
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color=lv_color_mix(sol(ACCENT),sol(PANEL),29);
    int end=LV_MIN(a.x2,ctx->clip_area->x2);
    for(int x=LV_MAX(a.x1,ctx->clip_area->x1);x<=end;){
        int y=shade[x-a.x1],start=x++;
        while(x<=end && shade[x-a.x1]==y)x++;
        if(a.y1+y<=ctx->clip_area->y2){
            lv_area_t band={start,a.y1+y,x-1,a.y2};
            lv_draw_rect(ctx,&d,&band);
        }
    }
}

static void readout(const vc_group_t *g,int i){
    int mv=i<0?0:g->points[i].volt_mv;
    int mah=i<0?0:g->points[i].cap_uah/1000;
    if(mv>0)lv_label_set_text_fmt(stats[0],"%d.%03d",mv/1000,mv%1000);
    else lv_label_set_text(stats[0],"--");
    if(i>=0)lv_label_set_text_fmt(stats[1],"%d",mah);
    else lv_label_set_text(stats[1],"--");
    const lv_font_t *fonts[]={mv>=10000?&lv_font_montserrat_24:&lv_font_montserrat_36,
        mah>=100000?&lv_font_montserrat_16:mah>=10000?&lv_font_montserrat_24:&lv_font_montserrat_36};
    for(int k=0;k<2;k++){
        const lv_font_t *f=fonts[k];
        int x=k?(expanded?166:185):14;
        char *s=lv_label_get_text(stats[k]);
        if(k && expanded && lv_txt_get_width(s,strlen(s),f,0,LV_TEXT_FLAG_NONE)>95)
            f=&lv_font_montserrat_24;
        lv_obj_set_style_text_font(stats[k],f,0);
        lv_obj_set_pos(stats[k],x,83-f->line_height+f->base_line);
        lv_obj_set_x(units[k],x+lv_txt_get_width(s,strlen(s),f,0,LV_TEXT_FLAG_NONE)+5);
    }
    lv_obj_set_x(avg,lv_obj_get_style_x(units[0],LV_PART_MAIN));
}
static void axis_label(lv_obj_t *obj,int value){
    if(!view_time()[0])lv_label_set_text_fmt(obj,"#%d",value);
    else if(value<60)lv_label_set_text_fmt(obj,"%dm",value);
    else lv_label_set_text_fmt(obj,"%dh%02dm",value/60,value%60);
}
static int axis_value(int k){
    int end=view_time()[0]?view_time()[plot_count-1]:plot_count-1;
    return (end*k+2)/4+(view_time()[0]?0:1);
}
static int axis_x(int k){
    int start=axis_value(0),span=axis_value(4)-start;
    return LEFT+(axis_value(k)-start)*WIDTH/LV_MAX(1,span);
}
static void position_cursor(void){
    int i=selected<0?plot_count-1:selected;
    int x=line[i].x,y=line[i].y;
    lv_obj_set_pos(marker,x-6,y-6);
    visible(cursor,selected>=0);
    visible(index_tag,selected>=0);
    if(selected>=0){
        lv_obj_set_x(cursor,x);
        lv_obj_set_pos(index_tag,LV_CLAMP(1,x-33,413),TOP+plot_height+4);
        axis_label(lv_obj_get_child(index_tag,0),view_time()[0]?view_time()[i]:i+1);
    }
    // Avoid collisions between the cursor badge and adjacent axis labels.
    int last=-1;
    for(int k=0;k<5;k++){
        int value=axis_value(k);
        int distance=LV_ABS(axis_x(k)-x);
        visible(ticks_x[k],value!=last && (selected<0 || distance>75));
        last=value;
    }
}
static void inspect_at(int x){
    if(plot_count<2)return;
    int lo=0,hi=plot_count-1;
    while(lo<hi){
        int mid=(lo+hi)/2;
        if(line[mid].x<x)lo=mid+1;
        else hi=mid;
    }
    int i=lo;
    if(i && x-line[i-1].x<line[i].x-x)i--;
    if(i==plot_count-1)i=-1;
    if(selected==i)return;
    selected=i;
    position_cursor();
    readout(&g_vc_state.groups[g_vc_state.view_group],i<0?plot_count-1:i);
    enabled(controls[2],selected>=0 || g_vc_state.view_group!=g_vc_state.cur_group);
}
static void inspect(lv_event_t *e){
    lv_indev_t *input=lv_indev_get_act();
    if(!input || lv_indev_get_type(input)!=LV_INDEV_TYPE_POINTER)return;
    lv_point_t p;
    lv_indev_get_point(input,&p);
    inspect_at(p.x-lv_obj_get_x(plot));
}
static void axes(void){
    lv_obj_add_flag(plot,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(plot,paint_area,LV_EVENT_DRAW_MAIN,NULL);
    lv_obj_add_event_cb(plot,inspect,LV_EVENT_PRESSING,NULL);
    lv_obj_add_event_cb(plot,inspect,LV_EVENT_PRESSED,NULL);
    for(int i=0;i<5;i++){
        int y=TOP+i*plot_height/4;
        grid[i]=box(plot,LEFT,y,WIDTH+1,1,0,LINE);
        ticks_y[i]=text(plot,"",2,y-8,&lv_font_montserrat_14,SUB);
        lv_obj_set_width(ticks_y[i],50);
        lv_obj_set_style_text_align(ticks_y[i],LV_TEXT_ALIGN_RIGHT,0);
        if(i>0 && i<4)guides[i-1]=box(plot,LEFT+WIDTH*i/4,TOP,1,plot_height,0,LINE);
        ticks_x[i]=text(plot,"",0,0,&lv_font_montserrat_12,SUB);
        lv_obj_align(ticks_x[i],LV_ALIGN_TOP_MID,0,TOP+plot_height+8);
    }
    curve=lv_line_create(plot);
    lv_obj_set_pos(curve,0,0);
    lv_obj_clear_flag(curve,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_line_width(curve,2,0);
    lv_obj_set_style_line_color(curve,sol(ACCENT),0);
    cursor=box(plot,0,TOP,1,plot_height,0,ACCENT);
    marker=box(plot,0,0,13,13,7,ACCENT);
    lv_obj_set_style_border_width(marker,2,0);
    lv_obj_set_style_border_color(marker,sol(PANEL),0);
    index_tag=box(plot,0,0,66,22,4,ACTION);
    lv_obj_center(text(index_tag,"",0,0,&lv_font_montserrat_14,WHITE));
}

static void draw_expand(lv_event_t *e){
    lv_draw_ctx_t *ctx=lv_event_get_draw_ctx(e);
    lv_area_t a;
    lv_obj_get_coords(expand,&a);
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.color=sol(INK);d.width=2;
    for(int dx=-1;dx<=1;dx+=2){
        for(int dy=-1;dy<=1;dy+=2){
            int outer=expanded?3:9,inner=expanded?9:3;
            int cx=a.x1+22,cy=a.y1+21;
            lv_point_t corner={cx+dx*outer,cy+dy*outer};
            lv_point_t h={cx+dx*inner,corner.y},v={corner.x,cy+dy*inner};
            lv_draw_line(ctx,&d,&h,&corner);
            lv_draw_line(ctx,&d,&v,&corner);
        }
    }
}
static void toggle_expand(lv_event_t *e){
    (void)e;
    expanded=!expanded;
    plot_height=expanded?LARGE_H:NORMAL_H;
    visible(header,!expanded);
    visible(bar,!expanded);
    lv_obj_set_y(summary,expanded?-42:0);
    lv_obj_set_x(range,expanded?305:349);
    lv_obj_set_pos(expand,expanded?434:246,expanded?4:0);
    lv_obj_set_y(plot,expanded?50:92);
    lv_obj_set_height(plot,plot_height+40);
    for(int i=0;i<5;i++){
        int y=TOP+i*plot_height/4;
        lv_obj_set_y(grid[i],y);
        lv_obj_set_y(ticks_y[i],y-8);
        lv_obj_set_y(ticks_x[i],TOP+plot_height+8);
        if(i<3)lv_obj_set_height(guides[i],plot_height);
    }
    lv_obj_set_height(cursor,plot_height);
    render();
}

void voltage_chart_open(void){
    if(chart_screen){lv_scr_load(chart_screen);return;}
    table=false;
    selected=-1;
    plot_count=0;
    expanded=false;
    plot_height=NORMAL_H;
    chart_screen=box(NULL,0,0,480,320,0,PANEL);
    header=box(chart_screen,0,0,480,43,0,PANEL);
    solis_back(header,go_home,0,0,50,42);
    const lv_font_t *font=solis_menu_font();
    const lv_font_t *icon=&lv_font_montserrat_16;
    text(header,solis_tr("充放电记录","充放電記錄","Charge log"),52,10,font,INK);
    rec_dot=box(header,156,17,8,8,4,RED);
    stats[2]=text(header,"",170,12,&lv_font_montserrat_14,SUB);
    tabs[0]=button(header,289,0,89,42,solis_tr("曲线","曲線","Curve"),font,GRAPH);
    tabs[1]=button(header,383,0,89,42,solis_tr("明细","明細","Samples"),font,TABLE);
    box(header,0,42,480,1,0,LINE);
    tab_mark=box(header,0,39,70,3,0,ACCENT);
    summary=box(chart_screen,0,0,480,92,0,PANEL);
    lv_obj_set_style_bg_opa(summary,LV_OPA_TRANSP,0);
    avg=text(summary,"AVG",0,51,&lv_font_montserrat_12,SUB);
    range=box(summary,349,46,122,46,0,PANEL);
    box(summary,159,55,1,30,0,LINE);
    box(range,0,9,1,30,0,LINE);
    for(int i=0;i<2;i++){
        stats[i]=text(summary,"--",0,0,icon,i?INK:ACCENT);
        units[i]=text(summary,i?"mAh":"V",0,67,icon,i?SUB:ACCENT);
        text(range,i?"LO":"HI",12,5+i*20,&lv_font_montserrat_12,SUB);
        extreme[i]=text(range,"",36,3+i*20,icon,INK);
        lv_obj_set_width(extreme[i],81);
        lv_obj_set_style_text_align(extreme[i],LV_TEXT_ALIGN_RIGHT,0);
    }
    expand=box(chart_screen,246,0,44,42,4,PANEL);
    lv_obj_add_flag(expand,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(expand,sol(SOFT),LV_STATE_PRESSED);
    lv_obj_add_event_cb(expand,draw_expand,LV_EVENT_DRAW_MAIN,NULL);
    lv_obj_add_event_cb(expand,toggle_expand,LV_EVENT_CLICKED,NULL);
    plot=box(chart_screen,0,92,480,168,0,PANEL);
    axes();
    data_list=box(chart_screen,0,93,480,168,0,PANEL);
    empty=text(chart_screen,"",0,0,font,SUB);
    lv_obj_align(empty,LV_ALIGN_CENTER,0,9);

    bar=box(chart_screen,0,262,480,58,0,PAPER);
    box(bar,0,0,480,1,0,LINE);
    box(bar,181,15,1,28,0,LINE);
    controls[0]=button(bar,3,5,44,48,LV_SYMBOL_LEFT,icon,PREV);
    group=text(bar,"",0,0,&lv_font_montserrat_16,INK);
    lv_obj_align(group,LV_ALIGN_CENTER,-173,0);
    controls[1]=button(bar,87,5,44,48,LV_SYMBOL_RIGHT,icon,NEXT);
    controls[2]=button(bar,132,5,44,48,LV_SYMBOL_NEXT,icon,LATEST);
    controls[3]=button(bar,185,5,44,48,LV_SYMBOL_MINUS,icon,MINUS);
    interval=text(bar,"",0,0,icon,INK);
    lv_obj_center(interval);
    lv_obj_set_x(interval,26);
    controls[4]=button(bar,304,5,44,48,LV_SYMBOL_PLUS,icon,PLUS);
    rec=button(bar,355,7,117,44,"",font,RECORD);
    lv_obj_set_style_radius(rec,7,0);
    lv_scr_load(chart_screen);
    render();
}

/* 休眠触发时调用,停止记录并保存数据到Flash */
void voltage_chart_stop_and_save(void)
{
    if(g_vc_state.recording)
    {
        g_vc_state.recording = 0;
        save_to_flash();
        g_vc_state.need_refresh=1;
    }
}


/* Even 50 mV multiples keep all five grid labels exact at 0.01 V precision. */
static void draw_curve(const vc_group_t *g,int n,int lo,int hi){
    int step=LV_MAX(1,(hi-lo+40+199)/200)*50;
    int bottom=LV_MAX(0,((lo+hi+50)/100)*50-2*step);
    if(bottom>lo)bottom=lo/50*50;
    int top=bottom+4*step;
    if(top<hi){step+=50;top=bottom+4*step;}
    plot_count=n;
    for(int i=0;i<5;i++){
        int mv=top-step*i;
        lv_label_set_text_fmt(ticks_y[i],"%d.%02d",mv/1000,mv/10%100);
    }
    memset(shade,plot_height,sizeof(shade));
    for(int i=0;i<n;i++){
        int v=LV_MAX(bottom,(int)g->points[i].volt_mv);
        const uint16_t *t=view_time();
        line[i].x=LEFT+(t[0]?t[i]*WIDTH/t[n-1]:i*WIDTH/LV_MAX(1,n-1));
        line[i].y=TOP+plot_height-(v-bottom)*plot_height/(top-bottom);
        // Keep every measured vertex in the stroke. Interpolate only the fill.
        int x0=i?line[i-1].x:LEFT;
        int dx=line[i].x-x0;
        if(dx){
            int y0=line[i-1].y;
            for(int x=0;x<dx;x++)shade[x0-LEFT+x]=y0-TOP+x*(line[i].y-y0)/dx;
        }
        shade[line[i].x-LEFT]=line[i].y-TOP;
    }
    for(int i=0;i<5;i++){
        int x=axis_x(i);
        axis_label(ticks_x[i],axis_value(i));
        lv_obj_set_x(ticks_x[i],LV_MIN(449,x)-240);
        if(i>0 && i<4){
            visible(guides[i-1],x!=axis_x(i-1) && x<LEFT+WIDTH);
            lv_obj_set_x(guides[i-1],x);
        }
    }
    visible(curve,n>1);
    if(n>1)lv_line_set_points(curve,line,n);
    position_cursor();
    lv_obj_invalidate(plot);
}

/* A short virtual list keeps 512 samples within the LVGL coordinate range. */
#define VC_ROWS (ROWS+1)
#define SCROLL_STEP 15
static lv_obj_t *cells[VC_ROWS][5];
static uint16_t view_count;
static int first_row;
static void locate_row(lv_event_t *e){
    int index=first_row+(int)(intptr_t)lv_event_get_user_data(e);
    if(index<0 || index>=view_count)return;
    selected=index;
    table=false;
    render();
}
static lv_obj_t *column(lv_obj_t *parent, int col, int row)
{
    const int left[] = {0,64,154,239,340}, width[] = {64,90,85,101,140};
    lv_obj_t *label = lv_label_create(parent);
    if(row>=0){
        lv_obj_add_flag(label,LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(label,locate_row,LV_EVENT_CLICKED,(void*)(intptr_t)row);
    }
    lv_obj_set_size(label,width[col],VC_ROW_H);
    lv_obj_set_pos(label,left[col],row<0?0:row*VC_ROW_H);
    lv_obj_set_style_text_align(label,LV_TEXT_ALIGN_RIGHT,0);
    lv_obj_set_style_pad_right(label,14,0);
    lv_obj_set_style_pad_top(label,row<0?5:4,0);
    lv_obj_set_style_text_font(label,row<0?&lv_font_montserrat_14:&lv_font_montserrat_16,0);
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
        for(int k=0;k<5;k++){
            lv_obj_t *label=cells[j][k];
            if(i>=view_count) { lv_obj_add_flag(label,LV_OBJ_FLAG_HIDDEN); continue; }
            lv_obj_clear_flag(label,LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_y(label,first*SCROLL_STEP+j*VC_ROW_H);
        }
        if(i>=view_count) continue;
        lv_label_set_text_fmt(cells[j][0],"%u",(unsigned)(i+1));
        int t=view_time()[i];
        if(view_time()[0])lv_label_set_text_fmt(cells[j][1],"%d:%02d",t/60,t%60);
        else lv_label_set_text(cells[j][1],"--");
        lv_label_set_text_fmt(cells[j][2],"%d",(int)g->points[i].volt_mv);
        if(i){
            int change=(int)g->points[i].volt_mv-g->points[i-1].volt_mv;
            lv_label_set_text_fmt(cells[j][3],change>0?"+%d":"%d",change);
        }else lv_label_set_text(cells[j][3],"--");
        lv_label_set_text_fmt(cells[j][4],"%d",(int)(g->points[i].cap_uah/1000));
        for(int k=0;k<5;k++){
            lv_obj_set_style_bg_color(cells[j][k],sol(i%2?PANEL:INSET),0);
            lv_obj_set_style_text_color(cells[j][k],sol(i==(selected<0?view_count-1:selected)?ACCENT:k==3?SUB:INK),0);
        }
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
    const char *title[]={"#","h:mm","mV","+/- mV","mAh"};
    for(int k=0;k<5;k++)lv_label_set_text(column(data_list,k,-1),title[k]);
    lv_obj_t *scroll=lv_obj_create(data_list);
    lv_obj_remove_style_all(scroll);
    lv_obj_set_size(scroll,480,ROWS*VC_ROW_H);
    lv_obj_set_pos(scroll,0,VC_ROW_H);
    lv_obj_set_scroll_dir(scroll,LV_DIR_VER);
    lv_obj_clear_flag(scroll,LV_OBJ_FLAG_SCROLL_ELASTIC);
    lv_obj_set_scrollbar_mode(scroll,LV_SCROLLBAR_MODE_ACTIVE);
    lv_obj_t *body=lv_obj_create(scroll);
    lv_obj_remove_style_all(body);
    lv_obj_set_size(body,480,ROWS*VC_ROW_H+LV_MAX(0,(int)view_count-5)*SCROLL_STEP);
    lv_obj_clear_flag(body,LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE);
    for(int j=0;j<VC_ROWS;j++)
        for(int k=0;k<5;k++)cells[j][k]=column(body,k,j);
    first_row=-1;
    if(first<0 && selected>=0)first=LV_MAX(0,selected-ROWS/2);
    if(first<0 || first+ROWS>view_count)first=LV_MAX(0,(int)view_count-ROWS);
    show_samples(first);
    lv_obj_add_event_cb(scroll,table_scroll,LV_EVENT_SCROLL,NULL);
    lv_obj_scroll_to_y(scroll,first*SCROLL_STEP,LV_ANIM_OFF);
}


static void render(void){
    vc_group_t *g=&g_vc_state.groups[g_vc_state.view_group];
    int n=g->valid?LV_MIN(g->count,VC_MAX_POINTS):0;
    bool busy=g_vc_state.recording;
    solis_recording(busy);
    lv_label_set_text_fmt(group,"G%d",g_vc_state.view_group+1);
    lv_label_set_text_fmt(interval,"%d min",g_interval_min);
    lv_label_set_text_fmt(stats[2],"%d / %d",n,VC_MAX_POINTS);
    visible(rec_dot,busy);
    lv_obj_set_x(tab_mark,table?392:298);
    color_button(tabs[0],PANEL,table?SUB:ACCENT);
    color_button(tabs[1],PANEL,table?ACCENT:SUB);
    color_button(rec,busy?WARN:ACTION,WHITE);
    lv_label_set_text(lv_obj_get_child(rec,0),busy?solis_tr("停止","停止","Stop"):solis_tr("开始","開始","Start"));
    enabled(controls[0],!busy);
    enabled(controls[1],!busy);
    enabled(controls[2],selected>=0 || (!busy && g_vc_state.view_group!=g_vc_state.cur_group));
    enabled(controls[3],g_interval_min>1);
    enabled(controls[4],g_interval_min<10);
    visible(expand,n && !table);
    visible(plot,n && !table);
    visible(data_list,n && table);
    visible(empty,!n);
    if(selected>=n)selected=-1;
    readout(g,selected>=0?selected:n-1);
    if(!n){
        for(int k=0;k<2;k++)lv_label_set_text(extreme[k],"--");
        lv_label_set_text(empty,busy?solis_tr("等待首次采样","等待首次採樣","Waiting for first sample"):
            solis_tr("暂无记录","暫無記錄","No samples"));
        return;
    }
    int lo=g->points[0].volt_mv,hi=lo;
    for(int i=1;i<n;i++){
        int v=g->points[i].volt_mv;
        lo=LV_MIN(lo,v);hi=LV_MAX(hi,v);
    }
    for(int k=0;k<2;k++){
        int v=k?lo:hi;
        if(v>0)lv_label_set_text_fmt(extreme[k],"%d.%03d",v/1000,v%1000);
        else lv_label_set_text(extreme[k],"--");
    }
    if(table)refresh_data_list();
    else draw_curve(g,n,lo,hi);
}
/* ---------- Flash持久化 ---------- */
static void save_to_flash(void)
{
    /* Starting and then cancelling before the first sample must not erase the last log. */
    if(!g_vc_state.groups[g_vc_state.cur_group].count)return;
    /* Keep this buffer off the 2 KB worker stack. */
    memset(&g_flash_buf, 0, sizeof(g_flash_buf));
    g_flash_buf.magic = VC_FLASH_MAGIC;
    g_flash_buf.cur_group = g_vc_state.cur_group;
    vc_group_t * grp = &g_vc_state.groups[g_vc_state.cur_group];
    g_flash_buf.point_count = grp->count;
    g_flash_buf.cap_accum_uah = g_vc_state.cap_accum_uah;
    for(uint16_t i = 0; i < grp->count && i < VC_MAX_POINTS; i++)
    {
        g_flash_buf.volt_mv[i] = grp->points[i].volt_mv;
        g_flash_buf.cap_uah[i] = grp->points[i].cap_uah;
    }

    const uint16_t *t=minutes[g_vc_state.cur_group];
    if(t[0]){
        for(int i=0;i<grp->count;i++)g_flash_buf.delta_min[i]=t[i]-(i?t[i-1]:0);
        g_flash_buf.time_tag=VC_TIME_TAG;
    }
    flash_unlock();
    /* Erase only the original pair of sectors. */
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
    g_vc_state.cur_group = g;
    g_vc_state.view_group = g;
    g_vc_state.cap_accum_uah = fdata->cap_accum_uah;
    if(fdata->time_tag==VC_TIME_TAG){
        unsigned sum=0;
        for(int i=0;i<fdata->point_count;i++){
            unsigned dt=fdata->delta_min[i];
            sum+=dt;
            if(!dt || dt>254 || sum>UINT16_MAX){
                minutes[g][0]=0;
                break;
            }
            minutes[g][i]=sum;
        }
    }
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
        g_vc_state.recording = 0;
        save_to_flash();
    }
    else
    {
        if(g_vc_state.groups[g_vc_state.cur_group].count)
            g_vc_state.cur_group = (g_vc_state.cur_group + 1) % VC_MAX_GROUPS;
        g_vc_state.groups[g_vc_state.cur_group].count = 0;
        g_vc_state.groups[g_vc_state.cur_group].valid = 1;
        g_vc_state.view_group = g_vc_state.cur_group;
        g_vc_state.cap_accum_uah = 0;
        g_vc_state.last_current_tick = xTaskGetTickCount();
        g_vc_state.last_save_tick = xTaskGetTickCount();
        minutes[g_vc_state.cur_group][0]=0;
        carry_ticks=pdMS_TO_TICKS(30000); /* round cumulative time, not each interval */
        g_vc_state.recording = 1;
    }
    selected=-1;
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
    if(id==GRAPH || id==TABLE){
        table=id==TABLE;
        if(!table)lv_obj_clean(data_list);
    }
    if(id>=PREV && id<=LATEST){
        if(g_vc_state.recording && id!=LATEST)return;
        selected=-1;
        int i=g_vc_state.view_group;
        g_vc_state.view_group=id==LATEST?g_vc_state.cur_group:(i+VC_MAX_GROUPS+(id==NEXT?1:-1))%VC_MAX_GROUPS;
        lv_obj_clean(data_list);
    }
    if(id==MINUS && g_interval_min>1)g_interval_min--;
    if(id==PLUS && g_interval_min<10)g_interval_min++;
    render();
}

/* 采样, 在aux任务里调: 间隔g_interval_min分钟, 只更新RAM并置need_refresh
 * recording=1就一直采, 跨页面不中断 */
void voltage_chart_task(void)
{
    if(!g_vc_state.recording) return;

    uint32_t now = xTaskGetTickCount();

    /* === 1. 容量累加(每次调用都执行,500ms一次=每秒2次) === */
    uint32_t dt_ms = (now - g_vc_state.last_current_tick) * portTICK_PERIOD_MS;
    g_vc_state.last_current_tick = now;
    /* 限制dt防止异常(如刚启动记录或任务被阻塞恢复后dt过大) */
    if(dt_ms > 5000) dt_ms = 500;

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

    /* 累计容量(uAh): 无论充电还是放电,容量都按绝对值递增 */
    /* 公式: Q(uAh) = |I(A)| * t(ms) / 3.6 */
    float abs_current_a = (total_current_a >= 0.0f) ? total_current_a : -total_current_a;
    float delta=abs_current_a*(float)dt_ms/3.6f;
    if(delta>0){
        if(delta>=(float)(INT32_MAX-g_vc_state.cap_accum_uah))g_vc_state.cap_accum_uah=INT32_MAX;
        else g_vc_state.cap_accum_uah+=(int32_t)delta;
    }

    /* === 2. 检查是否到达保存时间 === */
    uint32_t save_interval_ms = (uint32_t)g_interval_min * 60 * 1000;
    if((now - g_vc_state.last_save_tick) < pdMS_TO_TICKS(save_interval_ms))
        return;

    uint32_t elapsed=now-g_vc_state.last_save_tick;
    g_vc_state.last_save_tick = now;

    /* === 3. 保存数据点到Flash === */
    vc_group_t * grp = &g_vc_state.groups[g_vc_state.cur_group];
    if(grp->count >= VC_MAX_POINTS)
    {
        g_vc_state.recording = 0;
        save_to_flash();
        g_vc_state.need_refresh = 1;
        return;
    }

    /* 采样电压: 使用INA226总线电压(电池总电压),除以电池串数得到单体电压 */
    float batt_v = (float)ina226_dev.Result.BusVoltage_uV / 1000000.0f;
    uint8_t cells = g_sys_config.cell_count;
    if(cells < 2) cells = 2;
    float cell_v = batt_v / (float)cells;
    int16_t volt_mv = (int16_t)(cell_v * 1000.0f);

    grp->points[grp->count].volt_mv = volt_mv;
    grp->points[grp->count].cap_uah = g_vc_state.cap_accum_uah;
    uint16_t *t=minutes[g_vc_state.cur_group];
    const uint32_t minute=pdMS_TO_TICKS(60000);
    uint32_t elapsed_min=elapsed/minute;
    carry_ticks+=elapsed%minute;
    if(carry_ticks>=minute){elapsed_min++;carry_ticks-=minute;}
    uint32_t total=elapsed_min+(grp->count?t[grp->count-1]:0);
    if(elapsed_min && elapsed_min<=254 && total<=UINT16_MAX && (!grp->count || t[0]))t[grp->count]=total;
    else t[0]=0; /* cannot represent an exceptional delay, keep sample numbers */
    grp->count++;
    if(grp->count==VC_MAX_POINTS)g_vc_state.recording=0;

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
    vc_group_t *g;
    simulate_charge_log();
    lv_point_t power={386,60};
    lv_event_send(lv_indev_search_obj(lv_scr_act(),&power),LV_EVENT_CLICKED,NULL);
    if(!chart_screen || lv_scr_act()!=chart_screen)abort();
    snap("chart");
    if(strcmp(lv_label_get_text(ticks_y[0]),"4.35") ||
       strcmp(lv_label_get_text(ticks_y[4]),"3.35") ||
       line[511].x!=LEFT+WIDTH || line[511].y!=TOP+13)abort();
    inspect_at(LEFT+WIDTH/2);
    if(selected!=255 || strcmp(lv_label_get_text(stats[1]),"2550"))abort();
    if(strcmp(lv_label_get_text(ticks_x[4]),"8h32m") ||
       strcmp(lv_label_get_text(lv_obj_get_child(index_tag,0)),"4h16m"))abort();
    snap("inspect");
    tap(270,20);
    if(!expanded || selected!=255 || plot_height!=LARGE_H)abort();
    snap("expanded");
    tap(458,20);
    if(expanded || selected!=255)abort();
    tap(152,289);
    if(selected!=-1 || strcmp(lv_label_get_text(stats[1]),"5110"))abort();
    tap(430,22);snap("samples");
    lv_obj_t *scroll=lv_obj_get_child(data_list,-1);
    if(first_row!=507||strcmp(lv_label_get_text(cells[4][0]),"512"))abort();
    lv_obj_scroll_to_y(scroll,0,LV_ANIM_OFF);
    if(first_row!=0)abort();
    lv_obj_scroll_to_y(scroll,200*SCROLL_STEP+10,LV_ANIM_OFF);
    if(first_row!=200)abort();
    tap(158,191);
    if(table || selected!=202)abort();
    tap(430,22);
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
    if(g->count!=1 || lv_obj_has_flag(marker,LV_OBJ_FLAG_HIDDEN) || view_time()[0]!=1)abort();
    tap(322,290);
    g_vc_state.last_save_tick=xTaskGetTickCount()-pdMS_TO_TICKS(120000);
    voltage_chart_task();voltage_chart_refresh();
    if(g->count!=2 || view_time()[1]!=3 || line[0].x!=LEFT+WIDTH/3)abort();
    tap(210,290);
    tap(400,290);
    if(g_vc_state.recording)abort();
    voltage_chart_init();
    if(view_time()[0]!=1 || view_time()[1]!=3)abort();
    g_flash_buf.time_tag=UINT32_MAX; /* legacy, with no timestamps */
    voltage_chart_init();render();
    if(view_time()[0] || strcmp(lv_label_get_text(ticks_x[4]),"#2"))abort();
    g_vc_state.groups[2].count=1;
    tap(400,290);snap("replace");solis_test_answer(false);
    if(g_vc_state.recording || g_vc_state.groups[2].count!=1)abort();
    tap(400,290);solis_test_answer(true);
    if(!g_vc_state.recording || g_vc_state.cur_group!=2)abort();
    g=&g_vc_state.groups[2];
    g->count=VC_MAX_POINTS-1;
    for(int i=0;i<g->count;i++)minutes[2][i]=(i+1)*10;
    ina226_dev.Result.BusVoltage_uV=23640000;
    g_vc_state.last_save_tick=xTaskGetTickCount()-pdMS_TO_TICKS(60000);
    voltage_chart_task();
    voltage_chart_refresh();
    if(g_vc_state.recording || g->count!=VC_MAX_POINTS ||
        g->points[VC_MAX_POINTS-1].volt_mv<3939 || g->points[VC_MAX_POINTS-1].volt_mv>3941)abort();
    tap(24,21);
    voltage_chart_init();
    if(view_time()[511]!=5111 || g_vc_state.cur_group!=2 || g_vc_state.groups[2].count!=VC_MAX_POINTS ||
       g_vc_state.groups[1].valid || g_vc_state.recording)abort();
    memset(&g_vc_state,0,sizeof(g_vc_state));
}
#endif
