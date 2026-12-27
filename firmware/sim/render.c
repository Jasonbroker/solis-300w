#include <string.h>
#include "BQ40Z80.h"
#include <stdlib.h>
#include "screen_C_ui.h"
#include <stdio.h>
#include "solis.h"
#include "sys_config.h"
#include "xt30.h"

static lv_color_t pix[480*320],buf[480*40];
static unsigned pixels_sent,flushes;
static void flush(lv_disp_drv_t*d,const lv_area_t*a,lv_color_t*c){
 pixels_sent+=(a->x2-a->x1+1)*(a->y2-a->y1+1);
 flushes++;
 for(int y=a->y1;y<=a->y2;y++)for(int x=a->x1;x<=a->x2;x++)pix[y*480+x]=*c++;
 lv_disp_flush_ready(d);
}
#ifdef SOLIS_DEV_SLOT
#include "refresh_slice.h"
#include <assert.h>
static void check_slices(void){
 lv_disp_t *d=lv_disp_get_default();
 static lv_color_t expected[480*320];
 lv_refr_now(NULL);
 memcpy(expected,pix,sizeof pix);
 memset(pix,0,sizeof pix);
 lv_obj_invalidate(lv_scr_act());
 lv_timer_set_cb(d->refr_timer,refresh_slice);
 for(unsigned i=0;i<20;i++){
  pixels_sent=0;
  lv_tick_inc(20);
  lv_timer_handler();
  assert(pixels_sent==SLICE_PIXELS);
 }
 assert(memcmp(expected,pix,sizeof pix)==0);
 lv_obj_t *home=lv_scr_act(),*other=lv_obj_create(NULL);
 lv_scr_load(other);
 refresh_slice(d->refr_timer);
 lv_scr_load(home);
 lv_obj_del(other);
 for(unsigned i=0;i<60;i++){
  if(!d->inv_p && painting.next==painting.count)break;
  pixels_sent=0;
  refresh_slice(d->refr_timer);
  assert(pixels_sent<=SLICE_PIXELS);
  if(i==12)lv_obj_invalidate(g_scui.cap_val[1]);
 }
 assert(!d->inv_p && painting.next==painting.count);
 assert(memcmp(expected,pix,sizeof pix)==0);
 puts("Sliced LCD: full frame, page replacement and pending invalidation OK");
}
#endif
// Count actual LVGL flush rectangles, not desktop time or estimated MCU cycles.
// Warm up each scenario first, including 60 samples of power history.
static void bench_home(void){
 const int ntc[]={385,371,462,440,408,437},ic[]={41,51,39};
 const char *cases[]={"static","wave","changing"};
 for(unsigned scenario=0;scenario<3;scenario++){
  solis_soc(scenario?78:100);
  for(unsigned j=0;j<60;j++){lv_tick_inc(500);solis_totals(18,4);}
  solis_live(14,true,true,68,98,ntc,ic,true);
  solis_home_cells(592);
  lv_timer_handler();lv_refr_now(NULL);
  pixels_sent=flushes=0;
  unsigned hash=2166136261u;
  // 20000 LVGL ticks per window. In +57 the board generates ~2 ticks/ms.
  for(unsigned tick=10;tick<=20000;tick+=10){
   lv_tick_inc(10);
   int delta=scenario==2?(tick/400)%5:0;
   if(tick%400==0){
    g_bq_cell_mv[0]=3940+delta;
    solis_live(14+delta*0.1f,true,true,68,98,ntc,ic,true);
    solis_home_cells(592+delta*5);
   }
   if(tick%500==0)solis_totals(18+delta*0.1f,4);
   lv_timer_handler();
   // Compare the displayed buffer over time, including animation frames.
   if(tick%50==0)
    for(unsigned i=0;i<480*320;i++)hash=(hash^pix[i].full)*16777619u;
  }
  printf("%s pixels=%u flushes=%u frames_digest=%08x\n",cases[scenario],pixels_sent,flushes,hash);
#ifdef SOLIS_PANEL
  if(meter_style() && scenario<2 && (pixels_sent || flushes))abort();
#endif
 }
}
static const char *modes[SOLIS_THEMES]={"day","clay","apricot","wheat","graphite","walnut","carbon","dune"};
#ifdef SOLIS_PANEL
#include "compact_fonts.inc"
static void check_incident_ui(void);static void check_energy_ui(void);
static void check_report_variants(void);
static void check_bus_ui(void);
#endif
int main(int argc,char **argv){
#ifdef SOLIS_PANEL
 if(argc!=4 && !(argc==2 && (!strcmp(argv[1],"--meter") || !strcmp(argv[1],"--meter-bench"))))
   g_sys_config.reserved_sleep[0]='U'; // old-layout migration and reference checks
#endif
 if(argc==4){
  unsigned tag=strtoul(argv[3],NULL,0);
  g_sys_config.reserved_sleep[0]=tag>>8;
  g_sys_config.reserved_sleep[1]=tag;
 }
 if(argc==6)g_sys_config.reserved_bri[0]=strtoul(argv[3],NULL,0);
 if(argc>=3)g_sys_config.reserved_future[16]=strtoul(argv[1],NULL,0);
 lv_init();
 if(lv_fs_get_drv('S'))abort();
#ifdef SOLIS_PANEL
 if(argc==2 && !strcmp(argv[1],"--meter"))check_compact_fonts();
#endif
 lv_disp_draw_buf_t db;
#ifdef SOLIS_DEV_SLOT
 lv_disp_draw_buf_init(&db,buf,NULL,SLICE_PIXELS);
#else
 lv_disp_draw_buf_init(&db,buf,NULL,480*40);
#endif
 lv_disp_drv_t drv;lv_disp_drv_init(&drv);drv.hor_res=480;drv.ver_res=320;drv.draw_buf=&db;drv.flush_cb=flush;lv_disp_drv_register(&drv);
 guider_ui.screen_C=lv_scr_act();screen_C_ui_build(&guider_ui);bg_selector_set_main_screen_only(guider_ui.screen_C);
#ifdef SOLIS_DEV_SLOT
 if(argc==2 && !strcmp(argv[1],"--slices")){check_slices();return 0;}
#endif
 if(argc>=3){
  unsigned tag=argc==4?strtoul(argv[3],NULL,0):0;
  if((solis_style()==UI_APPLE)!=(tag==0x5501 || tag==0x5502))abort();
  if(solis_night()!=(tag==0x5502 || tag==0x5503 || tag==0x5507))abort();
#ifdef SOLIS_PANEL
  if(meter_style()!=(tag==0x5506 || tag==0x5507))abort();
#endif
  solis_balance_t active=solis_get_balance();
  if(argc==6 && (active.blue!=atoi(argv[4]) || active.green!=atoi(argv[5])))abort();
  lv_refr_now(NULL);
  if(solis_theme()!=atoi(argv[2]) || sim_config_saves || pix[0].full!=sol(PAPER).full)abort();
  if((g_sys_config.reserved_future[16]==0xe3 || (!SOLIS_DEV_MODE && solis_theme()==SOLIS_CLAY)) &&
     (solis_surface()!=SOLIS_IVORY || sol(PAPER).full!=0xf6d7 || sol(PANEL).full!=0xff5a ||
      sol(INSET).full!=sol(SOFT).full || sol(SOFT).full!=0xff18))abort();
  printf("Boot %s -> %s, no save\n",argv[1],modes[solis_theme()]);
  return 0;
 }
 const char*bat[]={"78%","9360mAh","126","98%","1h08m","23.64V"};
 for(int i=0;i<6;i++)lv_label_set_text(g_scui.cap_val[i],bat[i]);
 solis_soc(78);solis_live(13.4f,true,true,68,98,(int[]){385,371,462,440,408,437},(int[]){41,51,39},true);
#ifdef SOLIS_PANEL
 if(argc==2 && !strcmp(argv[1],"--meter")){
   extern void run_meter(void);
   run_meter();check_bus_ui();check_incident_ui();check_energy_ui();check_report_variants();return 0;
 }
 if(argc==2 && !strcmp(argv[1],"--meter-bench")){bench_home();return 0;}
#endif
 if(argc==2 && !strcmp(argv[1],"--home-bench")){bench_home();return 0;}
 run_pages();
}
static void check_glyphs(lv_obj_t *o,const char *page){
 if(lv_obj_has_flag(o,LV_OBJ_FLAG_HIDDEN))return;
 bool dd=lv_obj_check_type(o,&lv_dropdown_class);
 if(lv_obj_check_type(o,&lv_label_class) || dd){
  const char *s=dd?lv_dropdown_get_options(o):lv_label_get_text(o);
  const lv_font_t *f=lv_obj_get_style_text_font(o,0);
#ifdef SOLIS_PANEL
  if(!dd && meter_style() && *s){
   int w=lv_obj_get_content_width(o);
   lv_point_t text;
   lv_txt_get_size(&text,s,f,lv_obj_get_style_text_letter_space(o,0),
       lv_obj_get_style_text_line_space(o,0),lv_label_get_long_mode(o)==LV_LABEL_LONG_WRAP?w:LV_COORD_MAX,0);
   if((text.x>w || text.y>lv_obj_get_content_height(o)) && w>0){
    fprintf(stderr,"overflow %s %dx%d vs %dx%d (%s)\n",page,text.x,text.y,w,lv_obj_get_content_height(o),s);
    abort();
   }
  }
#endif
  uint32_t i=0;
  while(s[i]){
   uint32_t c=_lv_txt_encoded_next(s,&i);
   lv_font_glyph_dsc_t d;
   if(c>32 && !lv_font_get_glyph_dsc(f,&d,c,0)){
    fprintf(stderr,"Missing glyph U+%04X on %s (%s)\n",(unsigned)c,page,s);
    abort();
   }
  }
 }
 for(uint32_t i=0;i<lv_obj_get_child_cnt(o);i++)check_glyphs(lv_obj_get_child(o,i),page);
}
void snap(const char*name){
 char path[160];
 sprintf(path,"preview/%s-%s.ppm",modes[solis_theme()],name);
 lv_tick_inc(40);lv_timer_handler();lv_refr_now(NULL);
#ifdef SOLIS_DEV_SLOT
 // Replay a complete sliced refresh at the same tick, with the actual
 // display buffer size. Compare against the unsliced LVGL reference.
 if(meter_style()||!strncmp(name,"meter-",6)||!strcmp(name,"port-link")||!strcmp(name,"protocols-pd")||!strcmp(name,"apple-home")||!strncmp(name,"battery",7)||!strcmp(name,"archive")||!strcmp(name,"fault")||!strncmp(name,"cells",5)){
  static lv_color_t expected[480*320];
  lv_disp_t *d=lv_disp_get_default();
  memcpy(expected,pix,sizeof pix);
  memset(pix,0,sizeof pix);
  lv_obj_invalidate(lv_scr_act());
  for(unsigned i=0;i<20;i++){
   pixels_sent=0;
   refresh_slice(d->refr_timer);
   assert(pixels_sent==SLICE_PIXELS);
  }
  if(painting.next!=painting.count || memcmp(expected,pix,sizeof pix)){
   int minx=480,miny=320,maxx=-1,maxy=-1,total=0;
   for(int i=0;i<480*320;i++)if(expected[i].full!=pix[i].full){
    minx=LV_MIN(minx,i%480);miny=LV_MIN(miny,i/480);
    maxx=LV_MAX(maxx,i%480);maxy=LV_MAX(maxy,i/480);total++;
   }
   fprintf(stderr,"Sliced redraw on %s differs at %d pixels (%d,%d)-(%d,%d) %u/%u\n",
           name,total,minx,miny,maxx,maxy,painting.next,painting.count);
   abort();
  }
 }
#endif
 check_glyphs(lv_scr_act(),name);
 lv_mem_monitor_t mem;lv_mem_monitor(&mem);
 printf("%s free=%u\n",path,(unsigned)mem.free_size);fflush(stdout);
 FILE*f=fopen(path,"wb");fprintf(f,"P6\n480 320\n255\n");
 for(int k=0;k<480*320;k++){unsigned v=lv_color_to32(pix[k]);fputc(v>>16,f);fputc(v>>8,f);fputc(v,f);}fclose(f);
}

// Capture the actual LVGL timer, including the percentage above the water.
// The preview encoder only stores pixels that change between frames.
static void capture_water(const char *name){
 char path[160];
 sprintf(path,"preview/%s-%s.rgb",modes[solis_theme()],name);
 FILE *f=fopen(path,"wb");
 if(!f)abort();
 lv_area_t r;
 water_bounds(&r);
 fprintf(f,"%d %d %d %d\n",r.x1,r.y1,lv_area_get_width(&r),lv_area_get_height(&r));
 for(int frame=0;frame<60;frame++){
  lv_tick_inc(60);
  lv_timer_handler();
  lv_refr_now(NULL);
  for(int y=r.y1;y<=r.y2;y++)for(int x=r.x1;x<=r.x2;x++){
   unsigned v=lv_color_to32(pix[y*480+x]);
   fputc(v>>16,f);fputc(v>>8,f);fputc(v,f);
  }
 }
 fclose(f);
}

void check_water(void){
 for(unsigned n=0;n<=100;n++){
  solis_soc(n);
  lv_tick_inc(60);
  lv_timer_handler();
  lv_refr_now(NULL);
  char label[8];snprintf(label,sizeof(label),"%u%%",n);
  if(strcmp(label,lv_label_get_text(g_scui.cap_val[0])))abort();
 }
 solis_soc(255);
 if(strcmp("--%",lv_label_get_text(g_scui.cap_val[0])))abort();
 const struct {unsigned pct,mv;const char *name;} samples[]={
  {100,4200,"full"},{50,3800,"half"},{30,3630,"yellow"},
  {20,3520,"red"},{0,3100,"empty"},{78,3940,"home"}
 };
 for(unsigned j=0;j<sizeof(samples)/sizeof(samples[0]);j++){
  unsigned n=samples[j].pct,mv=samples[j].mv;
  solis_soc(n);
  lv_label_set_text_fmt(g_scui.cap_val[1],"%umAh",n*120);
  lv_label_set_text_fmt(g_scui.cap_val[5],"%u.%02uV",mv*6/1000,mv*6/10%100);
  for(int i=0;i<6;i++)g_bq_cell_mv[i]=mv+((int[]){0,2,1,-2,0,-1})[i];
  solis_live(n==100?0:13.4f,true,true,(100-n)*68/22,98,(int[]){385,371,462,440,408,437},(int[]){41,51,39},true);
  solis_home_cells(567);
  snap(samples[j].name);
  if(n && n<100)capture_water(samples[j].name);
 }
}

// Exercise each port in both states with the same layout used on the device.
static void port_sample(unsigned mask){
 static const char *values[4][5]={
  {"OUT","65.0W","PD PPS","20.0V","3.25A"},
  {"IN","100W","PD FIX","20.0V","5.00A"},
  {"OUT","18.0W","QC3","9.00V","2.00A"},
  {"OUT","11.8W","XT30","23.6V","0.50A"}
 };
 static const char *idle[]={"IDLE","--.-W","","--.-V","--.-A"};
 for(int i=0;i<4;i++){
  bool active=mask&(1u<<i);
  lv_obj_t*o[]={g_scui.ch_dir[i],g_scui.ch_p[i],g_scui.ch_pill[i],g_scui.ch_v[i],g_scui.ch_i[i]};
  for(int j=0;j<5;j++)lv_label_set_text(o[j],active?values[i][j]:idle[j]);
  solis_port(i,active?(i==1):2,active);
 }
}
// Exercise LVGL all the way to the host flush callback. Areas exclude text,
// round edges, shadows, charts and the moving wave.
static void check_opaque_surfaces(void){
 static const struct {int x,y,w,h,role;} samples[]={
  {116,77,68,12,PANEL}, {250,52,68,5,PANEL}, {386,52,65,5,PANEL},
  {20,229,92,12,PANEL}, {97,156,25,34,INSET}, {432,164,30,8,SOFT}
 };
 uint16_t grounds[]={0x0000,0xffff,0x07e0,0xf81f,sol(PAPER).full};
 for(unsigned pass=0;pass<sizeof grounds/sizeof *grounds;pass++){
  lv_obj_set_style_bg_color(guider_ui.screen_C,(lv_color_t){.full=grounds[pass]},0);
  lv_obj_invalidate(guider_ui.screen_C);
  lv_refr_now(NULL);
  if(pix[90*480+204].full!=grounds[pass])abort();
  unsigned tested=0;
  for(unsigned n=0;n<sizeof samples/sizeof *samples;n++){
   for(int y=samples[n].y;y<samples[n].y+samples[n].h;y++)
    for(int x=samples[n].x;x<samples[n].x+samples[n].w;x++){
     uint16_t actual=pix[y*480+x].full,want=sol(samples[n].role).full;
     if(actual!=want){
      fprintf(stderr,"Unexpected pixel %d,%d: %04x expected %04x\n",x,y,actual,want);
      abort();
     }
     tested++;
    }
  }
  printf("Opacity %s background=%04x panel=%04x inset=%04x gear=%04x pixels=%u\n",
     modes[solis_theme()],grounds[pass],sol(PANEL).full,sol(INSET).full,sol(SOFT).full,tested);
 }
}

void color_reference(void){
 port_sample(0);
 for(int j=0;j<60;j++){lv_tick_inc(500);solis_totals(0,0);}
 // A 4S pack with no BQ and no load, matching the field reference.
 solis_soc(81);
 lv_label_set_text(g_scui.cap_val[1],"8100mAh");
 lv_label_set_text(g_scui.cap_val[2],"0");
 lv_label_set_text(g_scui.cap_val[5],"15.71V");
 solis_live(0,false,true,0,100,(int[]){390,370,354,330,326,342},(int[]){33,35,35},true);
 solis_home_cells(0);
 if(solis_theme()==SOLIS_CLAY){
#if SOLIS_DEV_MODE
  solis_set_surface(SOLIS_IVORY);
#else
  if(solis_surface()!=SOLIS_IVORY)abort();
#endif
  snap("ivory-idle");
  // Confirm actual rendered large digits, without altering caption or gear colors.
  unsigned orange=0;
  for(int y=12;y<53;y++)for(int x=222;x<339;x++)
   if(pix[y*480+x].full==0xcb22)orange++;
  if(!orange || sol(AMBER).full!=0xb243 || sol(ACCENT).full!=0xba43)abort();
  check_opaque_surfaces();
#if SOLIS_DEV_MODE
  solis_set_surface(SOLIS_VIVID);
#endif
 }
#if SOLIS_DEV_MODE
 for(int pass=0;pass<2;pass++){
  solis_set_balance(pass?solis_default_balance:(solis_balance_t){0,0});
  snap(pass?"corrected":"neutral");
  check_opaque_surfaces();
  char path[160];
  sprintf(path,"preview/%s-%s.rgb565",modes[solis_theme()],pass?"corrected":"neutral");
  FILE *fp=fopen(path,"w");
  if(!fp)abort();
  for(int k=0;k<COUNT;k++)fprintf(fp,"%06x\n",lv_color_to32(sol(k))&0xffffffu);
  fclose(fp);
 }
#endif
 solis_soc(78);
 lv_label_set_text(g_scui.cap_val[1],"9360mAh");
 lv_label_set_text(g_scui.cap_val[2],"126");
 lv_label_set_text(g_scui.cap_val[5],"23.64V");
}

static void check_masks(void){
 for(int mask=0;mask<16;mask++){
  port_sample(mask);
  verify_ports(mask);
 }
}
static void idle_sample(const char *name){
 port_sample(0);
 for(int j=0;j<60;j++){lv_tick_inc(500);solis_totals(0,0);}
 solis_live(0,true,true,0,98,(int[]){385,371,462,440,408,437},(int[]){41,51,39},true);
 solis_home_cells(0);
 snap(name);
 verify_ports(0);
}
static void restore_load(void){
 port_sample(7);
 for(int i=0;i<60;i++){
  lv_tick_inc(500);
  solis_totals(i<15?25:i<29?62:100,i<20?18:i<36?45:83);
 }
 solis_live(13.4f,true,true,68,98,(int[]){385,371,462,440,408,437},(int[]){41,51,39},true);
 solis_home_cells(567);
 verify_ports(7);
}
void check_apple_ports(void){
 check_masks();
 idle_sample("apple-idle");
 restore_load();
 lv_label_set_text(g_scui.cap_val[1],"12000mAh");solis_soc(100);snap("apple-full");
 lv_label_set_text(g_scui.cap_val[1],"0mAh");solis_soc(0);snap("apple-empty");
 lv_label_set_text(g_scui.cap_val[1],"--");solis_soc(101);snap("apple-unknown");
 lv_label_set_text(g_scui.cap_val[1],"9360mAh");solis_soc(78);
}
#ifdef SOLIS_PANEL
#include "incident_test.inc"
#include "home_panel_test.inc"
#include "energy_test.inc"
#endif
void check_port_states(void){
 check_missing_temp();
 idle_sample("idle");
 static const struct {int mask;const char *name;float in,out,bat;} scenarios[]={
  {15,"active",100,94.8f,1.8f},{10,"mixed",100,11.8f,80.0f}
 };
 for(unsigned i=0;i<sizeof scenarios/sizeof *scenarios;i++){
  port_sample(scenarios[i].mask);
  for(int j=0;j<60;j++){
   lv_tick_inc(500);
   float load=j<18?0.45f:j<40?0.7f:1.0f;
   solis_totals(scenarios[i].in*load,scenarios[i].out*load);
  }
  solis_live(scenarios[i].bat,true,true,0,98,(int[]){385,371,462,440,408,437},(int[]){41,51,39},true);
  solis_home_cells((int)(scenarios[i].bat*1000/23.64f));
  snap(scenarios[i].name);
  verify_ports(scenarios[i].mask);
 }
 check_masks();
 restore_load();
}

void check_internal_home(void){
 xt30_set_internal(true);
 port_sample(1);
 g_sys_config.bq_connected=0;
 for(int j=0;j<60;j++){
  lv_tick_inc(500);
  solis_totals(0,j<20?15:j<40?45:65);
 }
 xt30_publish(23640000,-2930000);
 solis_xt30_card();
 solis_live(-2.93f*23.64f,false,true,183,98,(int[]){385,371,462,440,408,437},(int[]){41,51,39},true);
 solis_home_cells(-2930);
 snap("internal-home");
 g_sys_config.bq_connected=1;
 xt30_set_internal(false);
}
