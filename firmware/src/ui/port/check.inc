// A guided, single-use check. Reuses normal port samples, optionally asks
// for one SafetyStatus word. No settings writes and no page subscription.
#include "charge_check.h"
#include "../../bms_link.h"
static lv_obj_t *check_sheet;
static bool check_waiting;
#ifdef SOLIS_SIM
static check_input simulated_check;
static check_reason simulated_advice;
#endif

static void check_copy(check_input *s,bool request){
#ifdef SOLIS_SIM
    (void)request;
    *s=simulated_check;
#else
    uint32_t now=xTaskGetTickCount();
    incident_check(&s->pack,request,now);
    acq_snapshot snap;
    acquisition_copy(current,&snap);
    s->port=snap.value.port;
    s->valid=snap.valid&~snap.failed&PORT_FIELDS;
    const uint32_t *period=power_strategy(current);
    for(unsigned m=s->valid;m;m&=m-1){
        unsigned b=__builtin_ctz(m);
        if(now-snap.last_ms[b]>period[b]*2+250)s->valid&=~(1u<<b);
    }
    s->limits=limits_get(current);
    s->limits_unknown=limits_state(current)==LIMIT_UNKNOWN || limits_state(current)==LIMIT_WAIT;
#endif
    s->channel=current;
    s->shared=current==USB_3 && (g_mppt_in_on || g_dc_in_on || g_dc_output_on);
}
static const char *check_heading(check_reason r,const incident *f,const char **code){
    *code="";
    switch(r){
    case CHECK_BMS:return incident_name(f,code);
    case CHECK_INCOMPLETE:return LT("端口读数不完整","連接埠讀數不完整","Missing port data");
    case CHECK_SHARED:return LT("DC 正在使用第三路","DC 正在使用第三路","DC on channel 3");
    case CHECK_EMPTY:return LT("尚未识别到设备","尚未辨識到裝置","No device detected");
    case CHECK_HANDSHAKE:return LT("连接方向待确认","連線方向待確認","Role not confirmed");
    case CHECK_FULL:return LT("电池接近充满","電池接近充滿","Nearly full");
    case CHECK_NET_OUT:return LT("有输入，电池仍在放电","有輸入，電池仍在放電","Battery is draining");
    case CHECK_WATTS:return LT("接近本口功率上限","接近本埠功率上限","Near power limit");
    case CHECK_AMPS:return LT("接近本口限流值","接近本埠限流值","Near current limit");
    case CHECK_SLOW:return LT("目前约为 5 V","目前約為 5 V","Running near 5 V");
    case CHECK_NO_POWER:return LT("已连接，输入接近零","已連線，輸入接近零","Almost no input");
    case CHECK_OUT_IDLE:return LT("设备取电很小","裝置取電很小","Low load");
    case CHECK_UNCERTAIN:return LT("限额尚未核实","限額尚未核實","Limits unverified");
    case CHECK_IN:return LT("本口正在输入","本埠正在輸入","Receiving power");
    case CHECK_OUT:return LT("本口正在输出","本埠正在輸出","Supplying power");
    }
    return "--";
}
static const char *check_advice(check_reason r,const incident *f){
    switch(r){
    case CHECK_BMS:return incident_help(f);
    case CHECK_INCOMPLETE:return LT("数据暂时缺失，不能判断停充。稍后重新检查。若持续中断，请查看端口诊断。",
      "資料暫時缺失，不能判斷停充。稍後重新檢查。若持續中斷，請查看連接埠診斷。",
      "Missing readings do not mean charging stopped. Recheck, then see Diagnostics.");
    case CHECK_SHARED:return LT("USB3 与 DC 共用一颗芯片。先检查 DC 与 MPPT 的工作状态，切勿同时接入两路电源。",
      "USB3 與 DC 共用一顆晶片。先檢查 DC 與 MPPT 的工作狀態，切勿同時接入兩路電源。",
      "USB3 and DC share a converter. Check DC and MPPT before connecting USB3.");
    case CHECK_EMPTY:return LT("检查接头是否插到底。用已知正常的线缆和设备单独测试本口，再查看异常记录。",
      "檢查接頭是否插到底。用已知正常的線材和裝置單獨測試本埠，再查看異常記錄。",
      "Check both plugs. Try this port alone with a known good cable and device. Check events.");
    case CHECK_HANDSHAKE:return LT("等待设备完成协商，再重新检查。反复切换时，先核对线材和对端供电方向。",
      "等待裝置完成協商，再重新檢查。反覆切換時，先核對線材和對端供電方向。",
      "Wait for negotiation, then recheck. Repeated changes may involve the cable or role.");
    case CHECK_FULL:return LT("接近充满时电流通常会降低。若电量异常或充电反复中断，查看电芯压差和保护记录。",
      "接近充滿時電流通常會降低。若電量異常或充電反覆中斷，查看電芯壓差和保護記錄。",
      "Current usually tapers near full. For repeated stops, check cell spread and events.");
    case CHECK_NET_OUT:return LT("先检查其他输出和设备耗电。减小负载后，再看电池电流是否转正。",
      "先檢查其他輸出和裝置耗電。減小負載後，再看電池電流是否轉正。",
      "Check other outputs and board consumption. Reduce loads, then check battery current.");
    case CHECK_WATTS:case CHECK_AMPS:return LT("核对本口功率设置、充电器和线缆能力。接近上限不能确定是限流，勿直接提高保护值。",
      "核對本埠功率設定、充電器和線材能力。接近上限不能確定是限流，勿直接提高保護值。",
      "Check port limits, charger and cable. This is a clue, not proof. Keep protections.");
    case CHECK_SLOW:return LT("5 V 可能是设备主动选择。先看端口诊断里的协议，再核对充电器和线材。",
      "5 V 可能是裝置主動選擇。先看連接埠診斷裡的協議，再核對充電器和線材。",
      "Check protocol support at both ends. A device may ask for 5 V. See Diagnostics.");
    case CHECK_NO_POWER:return LT("尚不能确认原因。先看电量和保护状态，再检查本口限额、充电器及线材。",
      "尚不能確認原因。先看電量和保護狀態，再檢查本埠限額、充電器及線材。",
      "Cause unknown. Check battery level, events, input limits, charger and cable.");
    case CHECK_OUT_IDLE:return LT("设备可能已充满。耳机或手环反复断充时，可检查本口小电流模式。",
      "裝置可能已充滿。耳機或手環反覆斷充時，可檢查本埠小電流模式。",
      "The device may be full. For earbuds and watches, check Low current mode.");
    case CHECK_UNCERTAIN:return LT("等待设置完成，再检查本口限额。请勿按旧限额判断当前结果。",
      "等待設定完成，再檢查本埠限額。請勿按舊限額判斷目前結果。",
      "Wait for settings to finish. Do not rely on an unverified limit.");
    case CHECK_IN:return LT("输入功率和电池实际充电功率会有差别。查看其他端口负载和整包电流，间歇掉电请看异常记录。",
      "輸入功率和電池實際充電功率會有差別。查看其他連接埠負載和整組電流，間歇掉電請看異常記錄。",
      "Port power differs from pack power. Check loads and battery current. See events for drops.");
    case CHECK_OUT:return LT("输出由设备申请。达不到标称功率时，检查设备电量、协议档位、线材和本口限额。",
      "輸出由裝置申請。達不到標稱功率時，檢查裝置電量、協議檔位、線材和本埠限額。",
      "The device requests power. Check device level, negotiated profile, cable and port limits.");
    }
    return "--";
}
// An observed 5 V contract warrants one read, never a renegotiation. A
// pre-existing chip view or a late result from another dialog is not evidence.
enum slow_hint { SLOW_GENERIC, SLOW_FAST_DISABLED, SLOW_PD_DISABLED, SLOW_UNKNOWN };
static enum slow_hint slow_reason;
static struct {
    uint16_t ticket;
    uint32_t at;
    uint8_t role;
    bool started;
} slow;
static enum slow_hint check_switches(const port_value *p,bool *pending){
    bool sink=(p->link>>6)==1;
    if(!slow.started){
        slow.role=p->link>>6;
        slow.ticket=(uint16_t)(protocols_view(current).revision+1u);
        slow.at=lv_tick_get();
        slow.started=protocols_request(current,POLICY_READ,(port_policy){0});
        if(!slow.started)return SLOW_UNKNOWN;
    }
    protocol_view v=protocols_view(current);
    if(v.action!=POLICY_READ || slow.role!=p->link>>6)return SLOW_UNKNOWN;
    if(v.status==PORT_SAVING && lv_tick_get()-slow.at<1200){*pending=true;return SLOW_UNKNOWN;}
    if(v.status!=POLICY_OK || v.revision!=slow.ticket)return SLOW_UNKNOWN;
    unsigned fast=RULE_BIT(sink?RULE_FAST_IN:RULE_FAST_OUT),pd=RULE_BIT(sink?RULE_PD_IN:RULE_PD);
    if((v.chip.mask&(fast|pd))!=(fast|pd))return SLOW_UNKNOWN;
    return !(v.chip.enabled&fast)?SLOW_FAST_DISABLED:
           !(v.chip.enabled&pd)?SLOW_PD_DISABLED:SLOW_GENERIC;
}
static const char *slow_note(bool sink){
    if(slow_reason==SLOW_UNKNOWN)
        return LT("未读到快充开关。稍后重查，5 V 也可能是设备主动选择。",
                  "未讀到快充開關。稍後重查，5 V 也可能是裝置主動選擇。",
                  "Could not verify protocol settings. Check again. Some devices request 5 V.");
    if(slow_reason==SLOW_FAST_DISABLED){
        return sink?LT("本口快充输入已关。请查看本口的快充协议，也要核对充电器支持的档位。",
                 "本埠快充輸入已關。請查看本埠的快充協議，也要核對充電器支援的檔位。",
                 "Fast input is off. Review Fast charging and check the adapter's voltage options."):
              LT("本口快充输出已关。请查看本口的快充协议，设备也可能只请求 5 V。",
                 "本埠快充輸出已關。請查看本埠的快充協議，裝置也可能只請求 5 V。",
                 "Fast output is off. Review Fast charging. The device may also prefer 5 V.");
    }
    if(slow_reason==SLOW_PD_DISABLED){
        return sink?LT("本口 PD 输入已关。检查本口的快充协议，并确认充电器支持 PD。",
                 "本埠 PD 輸入已關。檢查本埠的快充協議，並確認充電器支援 PD。",
                 "PD input is off. Check Fast charging and confirm that the adapter offers PD."):
              LT("本口 PD 输出已关。检查本口的快充协议。接收设备也可能只请求 5 V。",
                 "本埠 PD 輸出已關。檢查本埠的快充協議。接收裝置也可能只請求 5 V。",
                 "PD output is off. Check Fast charging. The device may also request 5 V.");
    }
    return NULL;
}
static void check_render(bool request){
    check_input s={0};
    check_copy(&s,request);
    charge_check *b=&s.pack;
    incident fault;
    check_reason r=charge_reason(&s,&fault);
#ifdef SOLIS_SIM
    simulated_advice=r;
#endif
    if(request)slow.started=false;
    check_waiting=b->pending;
    slow_reason=SLOW_GENERIC;
    if(!check_waiting && r==CHECK_SLOW)slow_reason=check_switches(&s.port,&check_waiting);
    lv_obj_clean(check_sheet);
    if(check_waiting){
        lv_obj_align(limit_label(check_sheet,!b->pending?LT("正在核对快充开关","正在核對快充開關","Checking protocols"):LT("正在核对保护状态","正在核對保護狀態","Checking BMS status"),0,0,ACCENT),
            LV_ALIGN_CENTER,0,0);
        return;
    }
    const char *code,*title=check_heading(r,&fault,&code);
    int role=r==CHECK_BMS?DANGER:r==CHECK_IN || r==CHECK_OUT || r==CHECK_FULL?ACCENT:AMBER;
    lv_obj_t *top=panel(check_sheet,0,0,464,101);
    lv_obj_t *name=limit_label(top,title,14,9,role);
    lv_obj_set_style_text_font(name,&meter_20,0);
    lv_obj_align(limit_label(top,code,0,0,role),LV_ALIGN_TOP_RIGHT,-14,12);
    char v[96];
    bool ready=(s.valid&(PORT_DIRECTION|PORT_LINK|PORT_VI))==(PORT_DIRECTION|PORT_LINK|PORT_VI);
    bool connected=ready && (s.port.link&2) && !s.shared;
    bool sink=connected && (s.port.link&0xc0)==0x40;
    if(connected){
        int dw=s.port.watts>=0 && s.port.watts<300?(int)(s.port.watts*10+.5f):0;
        int dv=s.port.volts>=0 && s.port.volts<50?(int)(s.port.volts*10+.5f):0;
        int ma=s.port.amps>=0 && s.port.amps<16?(int)(s.port.amps*100+.5f):0;
        const char *prefix=sink?"IN":(s.port.link&0xc0)==0x80?"OUT":"--";
        snprintf(v,sizeof v,"%s    %d.%d W     %d.%d V     %d.%02d A",prefix,dw/10,dw%10,dv/10,dv%10,ma/100,ma%100);
        if(!s.limits_unknown && r==CHECK_WATTS)
            snprintf(v+strlen(v),sizeof v-strlen(v),"    /   %u W",sink?s.limits.in_w:s.limits.out_w);
        if(!s.limits_unknown && r==CHECK_AMPS)
            snprintf(v+strlen(v),sizeof v-strlen(v),"    /   %u mA",50u*(sink?s.limits.in_bus:s.limits.out_bus));
    }else snprintf(v,sizeof v,"USB%u    %s",current+1,s.shared?"DC":ready?"IDLE":"--");
    limit_label(top,v,14,42,INK);
    if(b->seen)snprintf(v,sizeof v,LT("模块 %uS   保护板读数 %uS","模組 %uS   保護板讀數 %uS","Module %uS   BMS %uS"),b->configured,b->seen);
    else{
        const char *text=bt_mode()?LT("蓝牙保护码不可用","藍牙保護碼不可用","No Bluetooth fault codes"):
            !b->enabled?LT("未启用有线保护板","未啟用有線保護板","Wired BMS disabled"):
            !b->online?LT("保护板离线","保護板離線","BMS offline"):
            !b->safety_ok?LT("未读到保护状态","未讀到保護狀態","BMS status missing"):
            b->safety?LT("保护已触发","保護已觸發","BMS trip"):
            LT("未见保护触发","未見保護觸發","No active safety bits");
        snprintf(v,sizeof v,"%s",text);
        if(b->ma_ok)snprintf(v+strlen(v),sizeof v-strlen(v),"     BAT  %d mA",b->ma);
        if(b->soc_ok)snprintf(v+strlen(v),sizeof v-strlen(v),"     %d%%",b->percent);
    }
    lv_obj_set_style_text_font(limit_label(top,v,14,72,SUB),&meter_14,0);
    lv_obj_t *help=panel(check_sheet,0,107,464,100);
    lv_obj_set_style_text_font(limit_label(help,LT("下一步","下一步","Next step"),14,8,ACCENT),&meter_14,0);
    const char *tip=r==CHECK_SLOW?slow_note(sink):NULL;
    lv_obj_t *info=limit_label(help,tip?tip:check_advice(r,&fault),14,31,INK);
    lv_obj_set_width(info,436);
    lv_label_set_long_mode(info,LV_LABEL_LONG_WRAP);
}
static void check_again(lv_event_t *e){(void)e;if(!check_waiting)check_render(true);}
static void port_explain(lv_event_t *e){
    (void)e;
    if(port_sheet)return;
    port_sheet=panel(detail,0,0,480,320);
    lv_obj_set_style_radius(port_sheet,0,0);
    lv_obj_set_style_bg_color(port_sheet,sol(PAPER),0);
    solis_back(port_sheet,port_close,0,0,50,45);
    char title[64];
    snprintf(title,sizeof title,"USB%u   /   %s",current+1,LT("功率排查","功率排查","Power check"));
    limit_label(port_sheet,title,54,12,INK);
    lv_obj_t *note=limit_label(port_sheet,LT("检查时读数","檢查時讀數","Snapshot"),0,0,SUB);
    lv_obj_align(note,LV_ALIGN_TOP_RIGHT,-16,12);
    check_sheet=panel(port_sheet,8,48,464,207);
    lv_obj_set_style_bg_opa(check_sheet,LV_OPA_TRANSP,0);
    lv_obj_set_style_radius(check_sheet,0,0);
    limit_button(port_sheet,LT("异常记录","異常記錄","Events"),8,263,201,49,PANEL,INK,solis_incident_log,0);
    limit_button(port_sheet,LT("重新检查","重新檢查","Check again"),215,263,257,49,ACTION,WHITE,check_again,0);
    check_render(true);
}
