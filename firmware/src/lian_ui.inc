// The LiAn page is independent of BQ data flash and never modifies the
// converter profile. A new selection always invalidates the entire cache.
enum { L_QUICK,L_VOLT,L_TEMP,L_CURRENT,L_BALANCE,L_SYSTEM,L_INFO,L_HISTORY,L_STATUS,L_GROUPS };
enum { L_INT,L_SIGNED,L_CAP,L_CHEM,L_TENTH,L_SHUNT,L_XBB };
typedef struct {uint8_t page,offset,format;const char *unit,*zh,*tw,*en;} la_field;
#define F(page,word,fmt,unit,zh,tw,en) {LA_##page,word,L_##fmt,unit,zh,tw,en},
static const la_field la_fields[]={
#include "lian_fields.inc"
};
#undef F
static const uint8_t la_first[]={0,3,7,17,26,29,37};
_Static_assert(LEN(la_fields)==37,"LiAn groups");
static const char *la_title(int g){
    static const char *const names[][3]={
        {"快速设置","快速設定","Battery"},{"电压保护","電壓保護","Voltage"},{"温度保护","溫度保護","Temperature"},
        {"电流保护","電流保護","Current"},{"均衡参数","均衡參數","Balance"},{"系统参数","系統參數","System"},
        {"设备信息","設備資訊","Device info"},{"保护记录","保護記錄","History"},{"回路状态","迴路狀態","Circuits"}
    };
    return TR(names[g][0],names[g][1],names[g][2]);
}
static struct {
    bms_id id;
    int group,part,field;
    enum {LA_LIST,LA_EDIT,LA_REVIEW,LA_SEND,LA_DONE} view;
    uint32_t old,draft;
    uint8_t pin[4],digits,outcome;
    char entry[12];
    uint8_t data[LA_PAGES][32],waiting,error;
    uint32_t todo,valid;
} laui;
static unsigned la_u16(unsigned page,int word){
    const uint8_t *p=laui.data[page]+2*word;
    return ((unsigned)p[0]<<8)|p[1];
}
static uint32_t la_u32(unsigned page,int word){
    return (la_u16(page,word)<<16)|la_u16(page,word+1);
}
static const char *la_chem(unsigned v){
    switch(v){
    case 0:return TR("磷酸铁锂","磷酸鐵鋰","LiFePO4");
    case 1:return TR("三元锂","三元鋰","NMC");
    case 2:return TR("钛酸锂","鈦酸鋰","LTO");
    case 3:return TR("钠离子","鈉離子","Na-ion");
    default:return "--";
    }
}
static void la_format(char *s,unsigned size,int index){
    const la_field *f=la_fields+index;
    unsigned v=la_u16(f->page,f->offset);
    switch(f->format){
    case L_CHEM:
        if(v<4)snprintf(s,size,"%s",la_chem(v));
        else snprintf(s,size,"ID %u",v);
        break;
    case L_SIGNED:snprintf(s,size,"%d %s",(int16_t)v,f->unit);break;
    case L_TENTH:snprintf(s,size,"%u.%u V",v/10,v%10);break;
    case L_CAP:
        v=la_u32(f->page,f->offset);snprintf(s,size,"%u.%03u Ah",v/1000,v%1000);break;
    case L_SHUNT:case L_XBB:{
        uint32_t bits=la_u32(f->page,f->offset);
        float value;memcpy(&value,&bits,4);
        if(!isfinite(value)||value<=0||value>1000)snprintf(s,size,"--");
        else if(f->format==L_XBB)snprintf(s,size,"%.2f",(double)value);
        else snprintf(s,size,"%.3f mOhm",(double)value);
        break;
    }
    default:snprintf(s,size,"%u %s",v,f->unit);break;
    }
}
static void la_draw(void);
static void la_open(lv_event_t *e);
static void la_back(lv_event_t *e){
    (void)e;
    if(laui.view==LA_SEND && !laui.error)return;
    if(laui.waiting){bt_la_cancel();laui.waiting=0;laui.group=-1;render(MENU);return;}
    if(laui.view!=LA_LIST && !laui.error){
        memset(laui.pin,0,4);laui.digits=0;
        if(laui.view==LA_DONE){laui.group=-1;}
        laui.view=laui.view==LA_REVIEW?LA_EDIT:LA_LIST;
        la_draw();return;
    }
    if(laui.group<0 || laui.error){render(MENU);return;}
    laui.group=-1;la_draw();
}
static void la_turn(lv_event_t *e){
    laui.part+=arg(e)-1;la_draw();
}
static void la_header(const char *s){
    if(laui.view!=LA_SEND || laui.error)solis_back(ui.screen,la_back,0,0,50,48);
    label(ui.screen,s,20,INK,LV_ALIGN_TOP_LEFT,54,13);
    char text[32];
    snprintf(text,sizeof text,"%s  %05u",brand(3),bt_suffix(laui.id));
    label(ui.screen,text,16,ACCENT,LV_ALIGN_TOP_RIGHT,-16,15);
}
static void la_pair(int row,const char *name,const char *value,int role){
    lv_obj_t *o=box(ui.screen,12,51+row*43,456,40,PANEL);
    label(o,name,16,SUB,LV_ALIGN_LEFT_MID,12,0);
    label(o,value,16,role,LV_ALIGN_RIGHT_MID,-12,0);
}
static void la_info(int row,int i){
    static const char *const names[][3]={
        {"保护板","保護板","BMS ID"},{"电池编号","電池編號","Battery SN"},{"制造厂商","製造廠商","Maker"},
        {"厂商型号","廠商型號","Model"},{"客户名称","客戶名稱","Customer"},{"客户型号","客戶型號","Product"},
        {"版本日期","版本日期","Version"},{"循环次数","循環次數","Cycles"},{"满充容量","滿充容量","Full capacity"},
        {"最长未充电","最長未充電","Longest idle"},{"最近未充电","最近未充電","Last idle"},{"BT 码","BT 碼","BT"},{"激活日期","啟用日期","Activated"}
    };
    const uint8_t spans[][3]={{LA_NAME,0,17},{LA_ID,0,12},{LA_ID,12,8},{LA_ID,20,8},
        {LA_CLIENT,0,8},{LA_CLIENT,8,16},{LA_DATE,0,6},{0},{0},{0},{0},{LA_CODE,0,24},{0}};
    char text[40]={0};
    const uint8_t *span=spans[i];
    if(span[2]){
        for(int j=0;j<span[2];j++){
            uint8_t c=laui.data[span[0]][span[1]+j];
            if(c<32||c>126)break;
            text[j]=c;
        }
        if(!text[0]||strspn(text,"? ")==strlen(text))strcpy(text,"--");
    }else if(i==7)snprintf(text,sizeof text,"%u",la_u16(LA_PACK,1));
    else if(i==8)snprintf(text,sizeof text,"%lu mAh",(unsigned long)la_u32(LA_PACK,2));
    else if(i==12){
        unsigned v=la_u16(LA_ACTIVE_DATE,0),m=v>>5&15,d=v&31;
        if(m && m<=12 && d && d<=31)snprintf(text,sizeof text,"%u-%02u-%02u",2000+(v>>9),m,d);
        else strcpy(text,"--");
    }else snprintf(text,sizeof text,"%u h",la_u16(LA_PACK,i-3));
    la_pair(row,TR(names[i][0],names[i][1],names[i][2]),text,INK);
}
static uint32_t la_record(unsigned start,unsigned index){
    return la_u32(start+index/8,index%8*2);
}
static void la_history(int row,int i){
    uint32_t t=la_record(LA_TIME,i),kind=la_record(LA_EVENT,i);
    unsigned month=(t>>22)&15,day=(t>>17)&31,h=(t>>12)&31,m=(t>>6)&63,s=t&63;
    char stamp[40]="--",raw[24];
    if(month && month<=12 && day && day<=31 && h<24 && m<60 && s<60)
        snprintf(stamp,sizeof stamp,"%04u-%02u-%02u  %02u:%02u:%02u",2022u+(unsigned)(t>>26),month,day,h,m,s);
    snprintf(raw,sizeof raw,"#%lu",(unsigned long)kind);
    const char *desc=kind==1?TR("电压过充","電壓過充","Overvoltage"):
        kind==2?TR("电压过放","電壓過放","Undervoltage"):kind==3?TR("断线","斷線","Wire open"):raw;
    la_pair(row,stamp,desc,kind?DANGER:SUB);
}
static const char *la_error_text(unsigned reason){
    switch(reason){
    case LA_PROFILE:return TR("主板串数或类型不匹配","主板串數或類型不匹配","PD300 battery profile mismatch");
    case LA_LINK_LOST:return TR("保护板连接中断","保護板連線中斷","BMS connection lost");
    case LA_BUSY:return TR("蓝牙模块忙","藍牙模組忙","Receiver busy");
    case LA_BUS:return TR("主板与蓝牙模块通信失败","主板與藍牙模組通訊失敗","Receiver bus error");
    case LA_NO_REPLY:return TR("蓝牙模块应答超时","藍牙模組應答逾時","Receiver timeout");
    case LA_BAD_PIN:return TR("请重新输入保护板密码","請重新輸入保護板密碼","Enter BMS PIN again");
    default:return TR("保护板应答异常","保護板應答異常","BMS response error");
    }
}
#include "lian_editor.inc"
static void la_draw(void){
    lv_obj_clean(ui.screen);
    ui.view=LIAN;
    int g=laui.group;
    if(laui.view!=LA_LIST && !laui.error){la_editor();return;}
    la_header(g<0?TR("锂安设置","鋰安設定","LiAn settings"):la_title(g));
    if(laui.error || laui.waiting){
        const char *msg=laui.error?la_error_text(laui.error):TR("正在读取","正在讀取","Reading");
        label(ui.screen,msg,20,laui.error?DANGER:ACCENT,LV_ALIGN_CENTER,0,-18);
        if(laui.error){
            label(ui.screen,laui.view==LA_SEND?
                TR("结果未知，请先重新读取","結果未知，請先重新讀取","Result unknown. Read again first"):
                TR("未发送写入请求","未發送寫入請求","No write submitted"),16,SUB,LV_ALIGN_CENTER,0,22);
            if(g>=0)key(ui.screen,138,249,204,48,TR("重新读取","重新讀取","Refresh"),16,SOFT,ACCENT,la_open,g);
        }
    }else if(g<0){
        for(int i=0;i<L_GROUPS;i++)
            key(ui.screen,12+i%3*154,54+i/3*86,148,78,la_title(i),16,PANEL,INK,la_open,i);
    }else{
        int count=g==L_HISTORY?24:g==L_INFO?13:g==L_STATUS?4:la_first[g+1]-la_first[g];
        if(g==L_HISTORY){
            while(count&&!la_record(LA_TIME,count-1))--count;
            if(!count)label(ui.screen,TR("暂无记录","暫無記錄","No records"),16,SUB,LV_ALIGN_CENTER,0,0);
        }
        for(int row=0,i=laui.part*5;row<5&&i<count;row++,i++){
            if(g==L_INFO)la_info(row,i);
            else if(g==L_HISTORY)la_history(row,i);
            else if(g==L_STATUS){
                static const char *const flags[][3]={{"充电回路","充電迴路","Charge"},{"放电回路","放電迴路","Discharge"},
                    {"开关状态字","開關狀態字","Switch flags"},{"回路状态字","迴路狀態字","Circuit flags"}};
                const char *name=TR(flags[i][0],flags[i][1],flags[i][2]);
                if(i<2){
                    bool on=la_u16(LA_STATE,5)&(1u<<i);
                    la_pair(row,name,on?TR("开启","開啟","On"):TR("关闭","關閉","Off"),on?GREEN:SUB);
                }else{
                    char raw[20];snprintf(raw,sizeof raw,"0x%04X",la_u16(LA_STATE,i==2?2:5));
                    la_pair(row,name,raw,INK);
                }
            }else{
                int k=la_first[g]+i;
                const la_field *f=la_fields+k;
                char text[36];la_format(text,sizeof text,k);
                const char *name=TR(f->zh,f->tw,f->en);
                if(la_width(f->page,f->offset) && !memcmp(laui.data[LA_ID]+12,"LA-103",6) &&
                   !memcmp(laui.data[LA_ID]+20,"B103-30A",8)){
                    lv_obj_t *o=button(ui.screen,12,51+row*43,456,40,PANEL,la_edit,k);
                    label(o,name,16,INK,LV_ALIGN_LEFT_MID,12,0);
                    label(o,text,16,ACCENT,LV_ALIGN_RIGHT_MID,-37,0);
                    label(o,LV_SYMBOL_RIGHT,14,SUB,LV_ALIGN_RIGHT_MID,-12,0);
                }else la_pair(row,name,text,SUB);
            }
        }
        if(g==L_QUICK){
            unsigned full=la_u32(LA_PACK,2);
            char text[32];snprintf(text,sizeof text,"%u.%03u Ah",full/1000,full%1000);
            la_pair(3,TR("满充容量","滿充容量","Full capacity"),text,full==la_u32(LA_PACK,4)?INK:ACCENT);
        }
        int pages=(count+4)/5;
        if(laui.part)key(ui.screen,12,270,106,44,LV_SYMBOL_LEFT,16,SOFT,ACCENT,la_turn,0);
        if(laui.part+1<pages)key(ui.screen,362,270,106,44,LV_SYMBOL_RIGHT,16,SOFT,ACCENT,la_turn,2);
        char text[32];
        snprintf(text,sizeof text,"%d / %d   %s",laui.part+1,pages?pages:1,TR("重新读取","重新讀取","Refresh"));
        key(ui.screen,138,270,204,44,pages>1?text:TR("重新读取","重新讀取","Refresh"),16,SOFT,ACCENT,la_open,g);
    }
    if(lv_scr_act()!=ui.screen)lv_scr_load(ui.screen);
}
static void la_next(void){
    laui.waiting=0;
    for(unsigned p=0;p<LA_PAGES;p++)if(laui.todo&(1u<<p)){
        uint8_t r=bt_la_submit(&laui.id,p,LA_READ,0,0,NULL);
        if(r==LA_PENDING)laui.waiting=p+1;
        else laui.error=r;
        return;
    }
}
static void la_open(lv_event_t *e){
    int g=arg(e);
    memset(&laui,0,sizeof laui);
    laui.id=connecting;laui.group=g;
    if(g==L_INFO)laui.todo=(1u<<LA_ACTIVE_DATE)|(1u<<LA_ID)|(1u<<LA_CLIENT)|(1u<<LA_DATE)|(1u<<LA_NAME)|(1u<<LA_CODE)|(1u<<LA_PACK);
    else if(g==L_STATUS)laui.todo=1u<<LA_STATE;
    else if(g==L_HISTORY)laui.todo=63u<<LA_TIME;
    else if(g>=0){
        laui.todo=1u<<LA_ID;
        for(int i=la_first[g];i<la_first[g+1];i++)laui.todo|=1u<<la_fields[i].page;
    }
    la_next();la_draw();
}
static void la_poll(void){
    bms_info live;
    bt_copy(&live);
    if(laui.error || laui.view==LA_DONE)return;
    if(live.state!=BMS_LIVE || memcmp(&live.id,&laui.id,10)){
        bt_la_cancel();memset(laui.pin,0,4);laui.waiting=0;laui.error=LA_LINK_LOST;la_draw();return;
    }
    if(!laui.waiting)return;
    unsigned p=laui.waiting-1;
    uint8_t r=bt_la_result(laui.data[p]);
    if(r==LA_PENDING)return;
    laui.waiting=0;
    if(laui.view==LA_SEND){
        laui.view=LA_DONE;laui.outcome=r;
    }else if(r!=LA_OK)laui.error=r;
    else{
        laui.valid|=1u<<p;laui.todo&=~(1u<<p);la_next();
    }
    if(!laui.waiting)la_draw();
}
