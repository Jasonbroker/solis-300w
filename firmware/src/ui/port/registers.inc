// Read a single named group, never poll or accept an arbitrary bus address.
static lv_obj_t *reg_sheet,*reg_body,*reg_key;
static unsigned reg_page,reg_id;
static bool reg_pending,reg_valid;

static const char *group_name(unsigned id){
    switch(id){
    case 0:return LT("实时状态","即時狀態","Status");
    case 1:return LT("链路状态","連線狀態","Links");
    case 2:return LT("模式与事件","模式與事件","Mode / events");
    case 3:return LT("强制控制","強制控制","Override");
    case 4:return LT("通路限额","通路限額","Path limits");
    case 5:return LT("库仑计","庫侖計","Coulomb");
    case 6:return LT("芯片电量","晶片電量","Gauge");
    case 7:return LT("外部计量","外部計量","External");
    case 8:return LT("输出与电芯","輸出與電芯","Output / cells");
    case 9:return LT("充电条件","充電條件","Charge");
    case 10:return LT("温控与变换","溫控與變換","Thermal");
    case 11:return LT("插拔检测","插拔偵測","Attach");
    case 12:return LT("快充模式","快充模式","Fast modes");
    case 13:return LT("UFCS","UFCS","UFCS");
    case 14:return LT("Type-C / PD","Type-C / PD","Type-C / PD");
    case 15:return LT("PD 固定档","PD 固定檔","PD Fixed");
    case 16:return LT("PPS 与 C2","PPS 與 C2","PPS / C2");
    case 17:return LT("设备标识","裝置識別","Identity");
    case 18:return LT("显示与保护","顯示與保護","Display / safety");
    default:return "--";
    }
}

static const char *register_name(unsigned address){
    switch(address){
    case 0x001:return LT("版本","版本","Revision");
    case 0x00e:return LT("充电电压","充電電壓","Charge voltage");
    case 0x00f:return LT("快充指示","快充指示","Fast charge");
    case 0x010:return LT("端口输入限流","連接埠輸入限流","IN bus limit");
    case 0x011:return LT("电池充电限流","電池充電限流","IN pack limit");
    case 0x012:return LT("工作模式","工作模式","Mode");
    case 0x013:return LT("空载","空載","Idle");
    case 0x014:return LT("显示状态","顯示狀態","Display");
    case 0x015:return LT("异常事件","異常事件","Events");
    case 0x018:return LT("系统","系統","System");
    case 0x019:return "Type-C";
    case 0x01a:return "NTC";
    case 0x01c:return LT("A / 快充输入","A / 快充輸入","A / fast input");
    case 0x01d:return LT("连接","連線","Attach");
    case 0x023:return LT("低功耗","低功耗","Power save");
    case 0x025:return LT("事件中断","事件中斷","IRQ mask");
    case 0x028:return LT("模式设置","模式設定","Mode");
    case 0x029:return "I/O";
    case 0x02a:return LT("异常 0","異常 0","Fault 0");
    case 0x02b:return LT("异常 1","異常 1","Fault 1");
    case 0x02c:return LT("异常 2","異常 2","Fault 2");
    case 0x04b:return LT("外显","外顯","Ext. display");
    case 0x04c:return LT("场景","場景","Scenario");
    case 0x050:return LT("快充输入","快充輸入","Fast input");
    case 0x040:return LT("启用位","啟用位","Enable");
    case 0x041:return "VOUT L";
    case 0x042:return "VOUT H";
    case 0x043:return "OUT IBUS";
    case 0x044:return "OUT IBAT";
    case 0x045:return "IN W";
    case 0x046:return "VBAT L";
    case 0x047:return "VBAT H";
    case 0x048:return LT("限压门限","限壓門檻","Voltage limit");
    case 0x049:return "IN IBUS";
    case 0x04a:return "IN IBAT";
    case 0x04f:return "OUT W";
    case 0x051:return LT("最大输出","最大輸出","OUT max");
    case 0x052:return LT("最大输入","最大輸入","IN max");
    case 0x086:return LT("满容量 L","滿容量 L","Full L");
    case 0x087:return LT("满容量 H","滿容量 H","Full H");
    case 0x088:return LT("当前容量 L","目前容量 L","Now L");
    case 0x089:return LT("当前容量 M","目前容量 M","Now M");
    case 0x08a:return LT("当前容量 H","目前容量 H","Now H");
    case 0x08b:return LT("电量","電量","SOC");
    case 0x08c:return LT("可用电量","可用電量","Usable");
    case 0x094:return LT("处理后电量","處理後電量","Filtered SOC");
    case 0x099:return LT("显示电量","顯示電量","Display SOC");
    case 0x0a2:return LT("学习状态","學習狀態","Learning");
    case 0x0a4:return LT("系统","系統","System");
    case 0x0a5:return "IBAT L";
    case 0x0a6:return "IBAT H";
    case 0x0a9:return LT("IBUS 限流","IBUS 限流","IBUS limit");
    case 0x0aa:return LT("IBAT 限流","IBAT 限流","IBAT limit");
    case 0x0ab:return "IBUS L";
    case 0x0ac:return "IBUS H";
    case 0x100:return LT("输出 / 温控","輸出 / 溫控","OUT / thermal");
    case 0x101:return LT("压降补偿","壓降補償","V offset");
    case 0x102:return LT("快充线补 / 过压","快充線補 / 過壓","Cable / OVP");
    case 0x103:return LT("限流 / 铁锂欠压","限流 / 鐵鋰欠壓","IBAT / LFP");
    case 0x104:return LT("三元欠压","三元欠壓","Li-ion UVLO");
    case 0x106:return LT("电感 / 温度","電感 / 溫度","Coil / NTC");
    case 0x107:return LT("输入功率","輸入功率","IN power");
    case 0x108:return LT("电芯 / 串数","電芯 / 串數","Cells / series");
    case 0x109:return "5V / 9V";
    case 0x10a:return "10V / 12V";
    case 0x10b:return "15V / 20V";
    case 0x10c:return LT("目标电压","目標電壓","Target V");
    case 0x10d:return LT("涓流","涓流","Trickle");
    case 0x10e:return LT("截止电流","截止電流","Termination");
    case 0x10f:return LT("接口 / 温度","介面 / 溫度","Ports / NTC");
    case 0x110:return "62368 A";
    case 0x111:return "62368 B";
    case 0x112:return "62368 C";
    case 0x113:return LT("充电温控","充電溫控","Thermal IN");
    case 0x114:return LT("频率 / 峰值","頻率 / 峰值","Freq. / peak");
    case 0x115:return "M2 Rdson";
    case 0x116:return LT("轻载 / 温度","輕載 / 溫度","Load / NTC");
    case 0x117:return LT("A 口接入","A 口接入","A attach");
    case 0x118:return LT("空载检测","空載偵測","Idle check");
    case 0x119:return LT("空载延时","空載延時","Idle delay");
    case 0x11a:return LT("拔出电流","拔出電流","Detach mA");
    case 0x11b:return LT("小电流模式","小電流模式","Low current");
    case 0x11d:return LT("C2 / 边充边放","C2 / 邊充邊放","C2 / bypass");
    case 0x11e:return LT("无线场景","無線場景","Wireless");
    case 0x11f:return LT("端口使能","連接埠啟用","Ports");
    case 0x120:return LT("输入电压","輸入電壓","Max VIN");
    case 0x122:return "D+ / D-";
    case 0x123:return "QC / AFC";
    case 0x124:return "SFCP / PE";
    case 0x12a:return "QC / SCP OUT";
    case 0x12b:return "PE / UFCS OUT";
    case 0x12c:return LT("协议输入","協議輸入","Fast IN");
    case 0x12d:return "UFCS OUT";
    case 0x12e:return "UFCS 5V";
    case 0x12f:return "UFCS 10V";
    case 0x130:return "UFCS 20V";
    case 0x132:return "C1 / VCONN";
    case 0x133:return "PD OUT";
    case 0x134:return "PPS / PDO";
    case 0x135:return "PPS / PD";
    case 0x136:return LT("PD 响应","PD 回應","PD response");
    case 0x137:return "PD IN";
    case 0x138:return "5V";
    case 0x139:return "9V";
    case 0x13a:return "12V";
    case 0x13b:return "15V";
    case 0x13c:return LT("固定档高位","固定檔高位","PDO high bits");
    case 0x13d:return "20V";
    case 0x13e:return "5A / PPS";
    case 0x13f:return "PPS0";
    case 0x140:return "PPS1";
    case 0x141:return "PPS2";
    case 0x142:return "PPS3";
    case 0x14b:return "Type-C 2";
    case 0x153:return LT("PPS 限流","PPS 限流","PPS limit");
    case 0x143:return "VID 0";
    case 0x144:return "VID 1";
    case 0x145:return "BCD 0";
    case 0x146:return "BCD 1";
    case 0x147:return "PID 0";
    case 0x148:return "PID 1";
    case 0x149:return "SVID 0";
    case 0x14a:return "SVID 1";
    case 0x14d:return LT("显示","顯示","Display");
    case 0x14e:return LT("电量计 0","電量計 0","Gauge 0");
    case 0x14f:return LT("电量计 1","電量計 1","Gauge 1");
    case 0x150:return LT("按键 0","按鍵 0","Key 0");
    case 0x151:return LT("按键 1","按鍵 1","Key 1");
    case 0x154:return LT("保护使能 1","保護啟用 1","Protection 1");
    case 0x155:return LT("保护使能 2","保護啟用 2","Protection 2");
    case 0x156:return LT("保护使能 3","保護啟用 3","Protection 3");
    default:return "--";
    }
}

static void register_menu(void);
static void register_read(lv_event_t *e);
static void register_back(lv_event_t *e){
    (void)e;
    reg_pending=false;
    reg_valid=false;
    if(reg_id<REGISTER_GROUPS)register_menu();
    else{
        lv_obj_del(reg_sheet);
        reg_sheet=reg_body=NULL;
    }
}
static void register_message(const char *s,int role){
    lv_obj_clean(reg_body);
    lv_obj_center(limit_label(reg_body,s,0,0,role));
}
static void register_update(void){
    if(!reg_pending)return;
    protocol_view v=protocols_view(current);
    if(v.status==PORT_SAVING)return;
    reg_pending=false;
    port_registers data;
    reg_valid=protocols_group(current,reg_id,&data);
    if(!reg_valid){
        register_message(v.status==POLICY_IO || v.status==POLICY_OK ?
          LT("读取失败，请重试","讀取失敗，請重試","Read failed. Try again"):chip_error(v.status),AMBER);
        return;
    }
    lv_obj_clean(reg_body);
    const uint16_t *r=power_addresses(reg_id);
    for(unsigned j=0;j<REGISTER_WIDTH && r[j];j++){
        lv_obj_t *row=panel(reg_body,0,33*j,464,32);
        lv_obj_set_style_bg_color(row,sol(j%2?PAPER:PANEL),0);
        lv_obj_set_style_radius(row,6,0);
        char s[16];
        snprintf(s,sizeof s,"0x%03X",r[j]);
        limit_label(row,s,8,5,SUB);
        limit_label(row,register_name(r[j]),86,5,INK);
        snprintf(s,sizeof s,"0x%02X",data.bytes[j]);
        limit_label(row,s,255,5,ACCENT);
        for(int k=0;k<8;k++)s[k+(k>=4)]=(data.bytes[j]&(128u>>k))?'1':'0';
        s[4]=' ';s[9]=0;
        lv_obj_t *bits=limit_label(row,s,336,5,SUB);
        lv_obj_set_style_text_letter_space(bits,2,0);
    }
}
static void register_read(lv_event_t *e){
    if(reg_pending)return;
    unsigned i=(uintptr_t)lv_event_get_user_data(e);
    if(i>=REGISTER_GROUPS)return;
    if(reg_id!=i){
        reg_id=i;
        lv_obj_clean(reg_sheet);
        solis_back(reg_sheet,register_back,0,0,50,46);
        char s[72];
        snprintf(s,sizeof s,"USB%d   /   %s",current+1,group_name(i));
        limit_label(reg_sheet,s,54,12,INK);
        limit_button(reg_sheet,LT("重新读取","重新讀取","Read again"),332,3,140,40,
            SOFT,ACCENT,register_read,i);
        reg_body=panel(reg_sheet,8,51,464,265);
        lv_obj_set_style_bg_opa(reg_body,LV_OPA_TRANSP,0);
        lv_obj_set_style_radius(reg_body,0,0);
    }
    reg_valid=false;
    reg_pending=protocols_request(current,POLICY_GROUP+i,(port_policy){0});
    if(reg_pending)register_message(LT("正在读取","正在讀取","Reading"),SUB);
    else register_message(LT("通道正忙，请稍后","通道正忙，請稍後","Port busy. Try later"),AMBER);
}
static void register_page(lv_event_t *e){
    reg_page=(uintptr_t)lv_event_get_user_data(e);
    register_menu();
}
static void register_menu(void){
    reg_id=REGISTER_GROUPS;reg_body=NULL;
    lv_obj_clean(reg_sheet);
    solis_back(reg_sheet,register_back,0,0,50,46);
    char s[72];
    snprintf(s,sizeof s,"USB%d   /   %s",current+1,LT("只读寄存器","唯讀暫存器","Read only"));
    limit_label(reg_sheet,s,54,12,INK);
    const char *tabs[]={"001-10F","110-156"};
    for(unsigned i=0;i<2;i++)
        limit_button(reg_sheet,tabs[i],276+i*100,3,96,40,i==reg_page?ACTION:PANEL,
                     i==reg_page?WHITE:SUB,register_page,i);
    for(unsigned j=0;j<10;j++){
        unsigned i=reg_page*10+j;
        if(i>=REGISTER_GROUPS)break;
        lv_obj_t *b=panel(reg_sheet,8+(j%2)*235,51+j/2*53,229,48);
        lv_obj_set_style_bg_color(b,sol(LINE),LV_STATE_PRESSED);
        lv_obj_add_event_cb(b,register_read,LV_EVENT_CLICKED,(void *)(uintptr_t)i);
        snprintf(s,sizeof s,"%03X",power_addresses(i)[0]);
        lv_obj_t *a=limit_label(b,s,10,15,ACCENT);
        lv_obj_set_style_text_font(a,&meter_14,0);
        limit_label(b,group_name(i),53,13,INK);
        lv_obj_align(label(b,LV_SYMBOL_RIGHT,0,0,SUB),LV_ALIGN_RIGHT_MID,-12,0);
    }
}
static void register_open(lv_event_t *e){
    (void)e;
    if(reg_sheet || writing)return;
    reg_sheet=panel(port_sheet,0,0,480,320);
    lv_obj_set_style_radius(reg_sheet,0,0);
    lv_obj_set_style_bg_color(reg_sheet,sol(PAPER),0);
    reg_page=0;
    register_menu();
}
