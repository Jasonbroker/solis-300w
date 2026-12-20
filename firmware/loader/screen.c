// Same strip renderer on the MCU and in the host preview. Coordinates use
// inclusive starts and exclusive ends. Only changed strips cross SPI1.
#include "screen.h"
#ifdef BL2_PROBE
#include "probe.h"
#endif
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
    label(x+26,39,TEXT,u"BL2",SUB);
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
    }else if(v.phase<=STALLED){
        int left=442-label(0,0,TEXT,u" 秒后退出",0)-number(0,0,TEXT,v.seconds,0);
        x=number(left,216,TEXT,v.seconds,SUB);
        label(x,216,TEXT,u" 秒后退出",SUB);
    }else{
        const uint16_t *s=v.phase==CHECKING ? u"验证签名":
                         v.phase==VERIFIED ? u"即将重启":u"保留原固件";
        label(442-label(0,0,TEXT,s,0),216,TEXT,s,accent);
    }
    present();
}

static void footer(screen_view v){
    begin(246,74);
    int x=label(23,290,TEXT,u"当前",SUB);
    rect(x+9,268,32,30,7,CARD);
    draw(x+19,290,SLOT,'A'+v.current,WHITE);
    x+=55;
    rect(x,282,24,2,0,SUB);
    for(int i=0;i<=7;i++){
        rect(x+22-i,282-i,3,2,0,SUB);
        rect(x+22-i,282+i,3,2,0,SUB);
    }
    x=label(x+39,290,TEXT,u"目标",SUB);
    rect(x+9,268,32,30,7,AMBER);
    draw(x+19,290,SLOT,'B'-v.current,INK);
    const uint16_t *s=v.phase==WAIT_USB?u"请连接电脑":v.phase==WAIT_IMAGE?u"请从电脑发送固件":
        v.phase==STALLED?u"等待数据":v.phase==VERIFIED?u"准备试运行":
        failed(v.phase)?u"即将返回原版本":u"请勿断电或拔线";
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
    if(phase || v.current!=prev.current)footer(v);
    if(!painted)panel_light();
    painted=true;
    prev=v;
}

#ifdef BL2_PROBE
static void row(int base,const uint16_t *name,unsigned result,unsigned mib){
    label(37,base,TEXT,name,SUB);
    const uint16_t *s;
    unsigned color=GREEN;
    switch(result){
        case P_OK:s=u"通过";break;
        case P_FAIL:s=u"未通过";color=RED;break;
        case P_ABSENT:s=u"未发现";color=SUB;break;
        case P_EMPTY:s=u"空白";color=SUB;break;
        case P_SLOT_A:s=u"A 区";break;
        case P_SLOT_B:s=u"B 区";break;
        default:s=u"待检查";color=SUB;break;
    }
    if(mib){
        int x=442-label(0,0,TEXT,u" MiB",0)-number(0,0,TEXT,mib,0);
        x=number(x,base,TEXT,mib,GREEN);
        label(x,base,TEXT,u" MiB",GREEN);
    }else label(442-label(0,0,TEXT,s,0),base,TEXT,s,color);
}

void probe_display(const probe_status *p,bool connected){
    static bool lit;
    header(connected);
    begin(62,92);
    row(99,u"硬件授权",p->auth,0);
    row(140,u"片外存储",p->spi,p->mib);
    present();
    begin(154,92);
    row(181,u"启动记录",p->journal,0);
    row(222,u"A 区验签",p->image,0);
    present();
    begin(246,74);
    label(22,291,HAN,BIG("引导程序已启动"),WHITE);
    const uint16_t *msg=p->step==STOPPED?u"P01  只读诊断":p->step==AUTH?u"正在验证授权":
        p->step==SPI?u"正在初始化存储":p->step==JOURNAL?u"正在读取记录":u"正在验证固件";
    label(458-label(0,0,TEXT,msg,0),290,TEXT,msg,AMBER);
    present();
    if(!lit){panel_light();lit=true;}
}
#endif
