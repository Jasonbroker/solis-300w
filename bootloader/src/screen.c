// Same strip renderer on the MCU and in the host preview. Coordinates use
// inclusive starts and exclusive ends. Only changed strips cross SPI1.
#include "screen.h"
#include <stddef.h>

enum face { HAN, NOTE, TEXT, LOGO, DIGIT, PERCENT, SLOT };
typedef struct {
    uint16_t code, offset;
    uint8_t face, w, h;
    int8_t x, y, advance;
} glyph;
#include "screen_font.h"

#define RGB(x) ((((x)>>8)&0xf800)|(((x)>>5)&0x07e0)|(((x)>>3)&31))
#define BIG(s) u##s
enum {
    BG=RGB(0x19191a), CARD=RGB(0x2a2929), TRACK=RGB(0x484542),
    WHITE=RGB(0xfff6e8), SUB=RGB(0xc4bbb2), AMBER=RGB(0xffaf69),
    GREEN=RGB(0x91dfa9), RED=RGB(0xff8b7e), INK=RGB(0x352417)
};
static uint16_t strip[480*96] __attribute__((aligned(4)));
static unsigned origin, rows;

static uint16_t mix(uint16_t a,uint16_t b,unsigned alpha){
    unsigned inv=15-alpha;
    return (((a>>11)*inv+(b>>11)*alpha+7)/15<<11) |
           ((((a>>5)&63)*inv+((b>>5)&63)*alpha+7)/15<<5) |
           (((a&31)*inv+(b&31)*alpha+7)/15);
}

static void pixel(int x,int y,unsigned color,unsigned alpha){
    if((unsigned)x>=480 || (unsigned)y-origin>=rows)return;
    uint16_t *dst=&strip[(y-origin)*480+x];
    *dst=alpha==15?color:mix(*dst,color,alpha);
}

// Squared distance to the corner, with a one-pixel antialiased edge.
static void rect(int x,int y,int w,int h,int r,unsigned color){
    for(int j=0;j<h;j++){
        if((unsigned)(y+j)-origin>=rows)continue;
        int dy=j<r?r-1-j:j>=h-r?j-h+r:0;
        for(int i=0;i<w;i++){
            int dx=i<r?r-1-i:i>=w-r?i-w+r:0;
            int d=dx*dx+dy*dy;
            if(!r || d<=(r-1)*(r-1))pixel(x+i,y+j,color,15);
            else if(d<r*r)pixel(x+i,y+j,color,15*(r*r-d)/(2*r-1));
        }
    }
}

static const glyph *lookup(unsigned face,unsigned code){
    if(face==TEXT && code>127)face=NOTE;
    for(unsigned i=0;i<sizeof glyphs/sizeof *glyphs;i++)
        if(glyphs[i].face==face && glyphs[i].code==code)return &glyphs[i];
#ifdef SCREEN_TEST
    __builtin_trap();
#endif
    return NULL;
}

static int draw(int x,int base,unsigned face,unsigned code,unsigned color){
    const glyph *g=lookup(face,code);
    if(!g)return x;
    if(base){
        unsigned k=0;
        for(int j=0;j<g->h;j++)for(int i=0;i<g->w;i++,k++){
            unsigned a=atlas[g->offset+k/2];
            a=(k&1)?(a&15):(a>>4);
            if(a)pixel(x+i+g->x,base+j+g->y,color,a);
        }
    }
    return x+g->advance;
}
static int label(int x,int base,unsigned face,const uint16_t *s,unsigned color){
    for(;*s;s++)x=draw(x,base,face,*s,color)+(face==LOGO?2:0);
    return x;
}
static int number(int x,int base,unsigned face,unsigned n,unsigned color){
    if(n>=10)x=number(x,base,face,n/10,color);
    return draw(x,base,face,'0'+n%10,color);
}

static void begin(unsigned y,unsigned h){
    origin=y;
    rows=h;
    for(unsigned i=0;i<h*480;i++)strip[i]=BG;
    if(y>=62 && y<246)rect(16,62,448,184,19,CARD);
}
static void present(void){ panel_send(origin,rows,strip); }

static void header(bool connected){
    begin(0,62);
    // Solis sunrise
    rect(25,20,25,25,12,AMBER);
    rect(25,33,25,14,0,BG);
    rect(19,35,37,3,1,AMBER);
    rect(24,41,27,3,1,AMBER);
    int x=label(66,40,LOGO,u"SOLIS",WHITE);
    rect(x+12,23,1,18,0,TRACK);
    label(x+26,39,TEXT,u"Next BL",SUB);
    const uint16_t *s=connected?u"USB 已连接":u"USB 未连接";
    int left=458-label(0,0,TEXT,s,0);
    rect(left-20,27,10,10,5,connected?GREEN:SUB);
    label(left,39,TEXT,s,connected?GREEN:SUB);
    present();
}

static bool failed(enum screen_phase p){return p>=BAD_PACKET;}

static void heading(screen_view v,unsigned accent){
    begin(62,88);
    const uint16_t *title;
    switch(v.phase){
        case WAIT_USB: title=BIG("等待连接");break;
        case WAIT_IMAGE: title=BIG("等待固件");break;
        case WRITING: title=BIG("正在写入固件");break;
        case STALLED: title=BIG("传输中断");break;
        case CHECKING: title=BIG("正在校验");break;
        case VERIFIED: title=BIG("校验通过");break;
        case BAD_PACKET: title=BIG("数据包异常");break;
        case BAD_IMAGE: title=BIG("固件不匹配");break;
        case BAD_WRITE: title=BIG("写入失败");break;
        case BAD_SIGNATURE: title=BIG("校验失败");break;
        case BAD_RECORD: title=BIG("状态保存失败");break;
        default: title=BIG("等待超时");break;
    }
    label(38,125,HAN,title,failed(v.phase)?RED:WHITE);
    int left=440-draw(0,0,PERCENT,'%',0)-5-number(0,0,DIGIT,v.percent,0);
    int x=number(left,135,DIGIT,v.percent,accent);
    draw(x+5,134,PERCENT,'%',accent);
    present();
}

static void progress(screen_view v,unsigned accent){
    begin(150,96);
    rect(38,161,404,16,8,TRACK);
    unsigned w=v.percent*404/100;
    if(w)rect(38,161,w,16,w<16?w/2:8,accent);
    int x=38;
    if(v.total_kib){
        x=number(x,216,TEXT,v.written_kib,WHITE);
        x=label(x,216,TEXT,u" / ",SUB);
        x=number(x,216,TEXT,v.total_kib,SUB);
        label(x,216,TEXT,u" KiB",SUB);
    }else label(x,216,TEXT,u"固件升级",SUB);
    if(v.phase==WRITING){
        int left=442-label(0,0,TEXT,u" KiB/s",0)-number(0,0,TEXT,v.speed_kib,0);
        x=number(left,216,TEXT,v.speed_kib,WHITE);
        label(x,216,TEXT,u" KiB/s",SUB);
    }else if(v.phase<=WAIT_IMAGE && !v.seconds){
        const uint16_t *s=u"按键返回应用";
        label(442-label(0,0,TEXT,s,0),216,TEXT,s,SUB);
    }else if(v.phase<=STALLED){
        int left=442-label(0,0,TEXT,u" 秒后退出",0)-number(0,0,TEXT,v.seconds,0);
        x=number(left,216,TEXT,v.seconds,SUB);
        label(x,216,TEXT,u" 秒后退出",SUB);
    }else{
        const uint16_t *s=v.phase==CHECKING ? u"验证签名":
                         v.phase==VERIFIED ? u"即将重启":v.first?u"安装未完成":v.rewrite?u"更新未完成":u"保留原固件";
        label(442-label(0,0,TEXT,s,0),216,TEXT,s,accent);
    }
    present();
}

static void footer(screen_view v){
    begin(246,74);
    int x;
    if(v.first){
        x=label(23,290,TEXT,u"首次安装至",SUB);
    }else{
        x=label(23,290,TEXT,u"当前",SUB);
        rect(x+9,268,32,30,7,CARD);
        draw(x+19,290,SLOT,'A'+v.current,WHITE);
        x+=55;
        rect(x,282,24,2,0,SUB);
        for(int i=0;i<=7;i++){
            rect(x+22-i,282-i,3,2,0,SUB);
            rect(x+22-i,282+i,3,2,0,SUB);
        }
        x=label(x+39,290,TEXT,u"目标",SUB);
    }
    rect(x+9,268,32,30,7,AMBER);
    draw(x+19,290,SLOT,v.first?'A':v.rewrite?'A'+v.current:'B'-v.current,INK);
    const uint16_t *s=v.phase==WAIT_USB?u"请连接电脑":v.phase==WAIT_IMAGE?u"等待直传，随后打开升级盘":
        v.phase==STALLED?u"等待数据":v.phase==VERIFIED?(v.first?u"准备启动应用":u"准备试运行"):
        failed(v.phase) && v.first?u"请检查固件和连接":
        failed(v.phase)?(v.rewrite?u"即将重启":u"即将返回原版本"):u"请勿断电或拔线";
    label(457-label(0,0,TEXT,s,0),290,TEXT,s,failed(v.phase)?RED:SUB);
    present();
}

void screen_render(screen_view v){
    static bool painted;
    static screen_view prev;
    unsigned accent=failed(v.phase)?RED:v.phase==VERIFIED?GREEN:AMBER;
    bool phase=!painted || v.phase!=prev.phase;
    if(!painted || v.connected!=prev.connected)header(v.connected);
    if(phase || v.percent!=prev.percent)heading(v,accent);
    if(phase || v.percent!=prev.percent || v.written_kib!=prev.written_kib ||
       v.total_kib!=prev.total_kib || v.seconds!=prev.seconds ||
       v.speed_kib!=prev.speed_kib)progress(v,accent);
    if(phase || v.current!=prev.current || v.first!=prev.first || v.rewrite!=prev.rewrite)footer(v);
    if(!painted)panel_light();
    painted=true;
    prev=v;
}


// Centred Solis sunrise. The panel is black after LCD_Init; keep all motion
// inside two strips and update the key hint only when it changes.
static unsigned ease(unsigned t,unsigned duration){
    if(t>=duration)return 256;
    unsigned x=t*256/duration;
    return x*x*(768-2*x)/65536;
}
static void black_strip(unsigned y,unsigned height){
    origin=y;
    rows=height;
    for(unsigned i=0;i<height*480;i++)strip[i]=0;
}
static void centre(int base,const uint16_t *s,unsigned color){
    label(240-label(0,0,TEXT,s,0)/2,base,TEXT,s,color);
}
static void sunrise(unsigned ms){
    unsigned rise=ease(ms,730);
    unsigned light=ease(ms,520)*15/256;
    unsigned extent=12+ease(ms,610)*44/256;
    int y=157-28*rise/256;
    black_strip(80,80);
    // Draw the visible disc above the horizon with subpixel edge coverage.
    for(int j=89;j<135;j++)for(int i=202;i<278;i++){
        int dx=2*i-479,dy=2*(j-y)+1;
        int d=dx*dx+dy*dy;
        if(d>=75*75)continue;
        unsigned a=d<=73*73?15:(75*75-d)*15/296;
        pixel(i,j,mix(0xff36,AMBER,(j-89)/3),a*light/15);
    }
    rect(240-extent,140,extent*2,5,3,mix(0,AMBER,light));
    rect(240-extent*3/4,151,extent*3/2,4,2,mix(0,AMBER,light));
    present();
}

void splash_frame(unsigned ms,unsigned hold){
    static bool lit,holding;
    if(ms<820 || !lit)sunrise(ms);
    if(ms<1120 || !lit){
        unsigned fade=ms>390?ease(ms-390,630):0;
        black_strip(160,54);
        int x=240-label(0,0,LOGO,u"SOLIS",0)/2;
        label(x,193+6*(256-fade)/256,LOGO,u"SOLIS",mix(0,WHITE,fade*15/256));
        present();
    }
    if(!lit){panel_light();lit=true;}
    if(hold || holding || ms<90){
        black_strip(243,48);
        if(hold){
            centre(261,u"长按进入恢复菜单",WHITE);
            rect(164,278,152,4,2,TRACK);
            unsigned n=hold>=1000?152:152*hold/1000;
            if(n)rect(164,278,n,4,n<4?n/2:2,AMBER);
        }
        holding=hold!=0;
        present();
    }
}

void splash_status(enum boot_message stage){
    const uint16_t *msg;
    switch(stage){
        case VALIDATING:msg=u"Next BL  U02   正在验证固件";break;
        case START_A:msg=u"正在启动 A 区";break;
        case START_B:msg=u"正在启动 B 区";break;
        case AUTH_ERROR:msg=u"硬件授权失败";break;
        case NO_IMAGE:msg=u"未找到有效固件";break;
        case MEDIA_ERROR:msg=u"启动记录不可用";break;
        case SCAN_MEDIA:msg=u"正在检查片外存储";break;
        default:msg=u"正在进入刷机模式";break;
    }
    black_strip(243,48);
    centre(271,msg,stage>=AUTH_ERROR && stage<=MEDIA_ERROR?RED:SUB);
    present();
}

/* BL recovery. Uses the same 480x320 strip renderer.
 * The mock has no USB, reset, update or Flash backend. */
#include "recovery.h"
static void menu_icon(unsigned item, int y, unsigned fg, unsigned bg) {
    if (item == DISK) {
        rect(44,y-15,16,12,2,fg);
        rect(46,y-13,12,8,0,bg);
        rect(48,y-11,2,4,0,fg);
        rect(54,y-11,2,4,0,fg);
        rect(41,y-5,22,21,5,fg);
        rect(47,y+7,10,3,1,bg);
    } else if (item == DIRECT) {
        for (int i=0; i<9; i++) {
            rect(36+i,y-1-i,4,3,1,fg);
            rect(36+i,y-1+i,4,3,1,fg);
            rect(64-i,y-1-i,4,3,1,fg);
            rect(64-i,y-1+i,4,3,1,fg);
        }
        for (int i=0;i<23;i++) rect(54-i/3,y-11+i,3,2,0,fg);
    } else {
        rect(40,y-12,25,25,6,fg);
        rect(43,y-9,19,19,3,bg);
        for (int i=0; i<9; i++) rect(49+i,y-6+i*2/3,1,13-2*(i*2/3),0,fg);
    }
}

static void menu_strip(unsigned y, unsigned h) {
    origin=y; rows=h;
    for (unsigned i=0;i<h*480;i++) strip[i]=BG;
}

/* Resident recovery menu. */
#include "input.h"
static void u_header(const inputs *s,bool usb){
    menu_strip(0,62);
    rect(19,23,22,19,4,AMBER);
    rect(22,15,16,20,8,AMBER);
    rect(25,18,10,9,5,BG);
    rect(28,30,4,6,2,BG);
    label(54,39,TEXT,s->reason>=6?u"固件升级":u"恢复模式",AMBER);
    rect(136,23,1,18,0,TRACK);
    label(151,39,TEXT,u"Next BL  U02",SUB);
    const uint16_t *txt=usb?u"USB 已连接":u"USB 未连接";
    int x=458-label(0,0,TEXT,txt,0);
    rect(x-20,27,10,10,5,usb?GREEN:SUB);
    label(x,39,TEXT,txt,usb?GREEN:SUB);
    present();
}
static void u_home(const inputs *s){
    const uint16_t *names[]={BIG("U 盘升级"),BIG("开发直传"),BIG("启动应用")};
    const uint16_t *hints[]={u"拷入 .sdev",u"USB 自动刷 B 区",u"长按按键确认"};
    for(unsigned i=0;i<OPTIONS;i++){
        int top=62+i*70,center=top+31;
        bool chosen=s->key.selected==i;
        unsigned fg=chosen?INK:WHITE,bg=chosen?AMBER:CARD;
        menu_strip(top,70);
        rect(16,top,448,62,14,bg);
        menu_icon(i,center,chosen?INK:SUB,bg);
        label(87,center+9,HAN,names[i],fg);
        if(i==DISK){
            rect(196,center-13,48,26,6,chosen?INK:TRACK);
            label(204,center+6,TEXT,u"默认",chosen?AMBER:WHITE);
        }
        const uint16_t *hint=i==LEAVE && s->probe==TEST_OK?u"B 区已校验":hints[i];
        label(440-label(0,0,TEXT,hint,0),center+6,TEXT,hint,chosen?INK:SUB);
        present();
    }
    menu_strip(272,48);
    rect(19,280,61,27,6,TRACK);
    label(27,300,TEXT,u"KEY0",WHITE);
    label(92,300,TEXT,u"短按切换",SUB);
    const uint16_t *tip=s->key.selected==LEAVE?u"长按一秒并松开":u"长按确认";
    label(457-label(0,0,TEXT,tip,0),300,TEXT,tip,WHITE);
    present();
}
void board_draw(const inputs *s,bool usb){
    u_header(s,usb);
    if(s->view==V_HOME)u_home(s);
    else{
        bool disk=s->view==V_DISK,link=s->view==V_LINK,check=s->view==V_VERIFY;
        const uint16_t *title=disk?BIG("U 盘升级"):link?BIG("开发直传"):
            check?BIG("正在校验"):s->probe==TEST_BAD?BIG("升级未完成"):BIG("启动已阻止");
        const uint16_t *msg=disk?u"将一个 B 区 .sdev 拷入 SOLIS U02":
            link?(s->probe==ACTIVE?u"等待电脑发送 B 区签名固件":u"当前不可写入"):
            check?(s->probe==ACTIVE?u"正在校验升级盘中的签名固件":u"正在确认启动状态及签名"):
            s->probe==TEST_BAD?u"请检查签名固件和连接":
            s->reason==AUTH_DENIED?u"设备授权异常":
            s->reason==STORAGE_FAULT?u"升级盘或启动记录不可用":u"应用校验失败";
        begin(62,88);
        label(39,123,HAN,title,s->view==V_BLOCKED?RED:AMBER);
        if(disk)label(393,121,TEXT,u"4 MiB",WHITE);
        present();
        begin(150,96);
        label(39,174,TEXT,msg,WHITE);
        if(disk)label(39,215,TEXT,u"安全弹出后自动校验并升级",AMBER);
        else if(link){
            int x=label(39,215,TEXT,u"短按  ",SUB);
            number(x,215,TEXT,s->shorts,WHITE);
            x=label(177,215,TEXT,u"长按  ",SUB);
            number(x,215,TEXT,s->holds,WHITE);
            x=label(312,215,TEXT,u"点按  ",SUB);
            number(x,215,TEXT,s->taps,WHITE);
        }else label(39,215,TEXT,check?u"请保持供电":u"不会自动启动",SUB);
        present();
        menu_strip(246,74);
        if(!check){
            rect(16,254,448,57,13,CARD);
            label(36,289,TEXT,disk?u"取消升级":u"返回菜单",WHITE);
            const uint16_t *tip=disk?u"取消将丢弃本次文件":u"点按或短按 KEY0";
            label(441-label(0,0,TEXT,tip,0),289,TEXT,tip,SUB);
        }
        present();
    }
    panel_light();
}
