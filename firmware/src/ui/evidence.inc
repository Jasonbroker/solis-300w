// The journal outlives the page and any one peripheral connection. Never
// merge a historical incident with the current contents of a live view.
static void report_detail(const incident *s,bool history);
static void evidence_back(lv_event_t *event){
    (void)event;
    report_detail(&reports.selected,reports.history);
}
static void show_evidence(lv_event_t *event);
static const char *permanent_fault(unsigned bit,const char **code){
    static const char *const short_name[32]={
        "SUV","SOV","SOCC","SOCD","SOT","COVL","SOTF","QIM",
        "CB","IMP","CD","VIMR","VIMA","AOLDL","ASCCL","ASCDL",
        "CFETF","DFETF","OCDL","FUSE","AFER","AFEC","2LVL","PTC",
        "IFC",NULL,"DFW",NULL,"TS1","TS2","TS3","TS4"
    };
    *code=short_name[bit];
    switch(bit){
    case 0:return MSG("电芯欠压","電芯欠壓","Cell undervoltage");
    case 1:case 5:return MSG("电芯过压","電芯過壓","Cell overvoltage");
    case 2:return MSG("充电过流","充電過流","Charge overcurrent");
    case 3:case 18:return MSG("放电过流","放電過流","Discharge overcurrent");
    case 4:return MSG("电芯过温","電芯過溫","Cell overtemperature");
    case 6:return MSG("保护管过温","保護管過溫","FET overtemperature");
    case 7:return MSG("电芯容量失衡","電芯容量失衡","QMax imbalance");
    case 8:return MSG("均衡故障","均衡故障","Cell balancing");
    case 9:return MSG("阻抗异常","阻抗異常","Impedance");
    case 10:return MSG("容量衰减","容量衰減","Capacity loss");
    case 11:return MSG("静置电压失衡","靜置電壓失衡","Voltage imbalance at rest");
    case 12:return MSG("工作电压失衡","工作電壓失衡","Voltage imbalance in use");
    case 13:return MSG("放电过载","放電過載","Discharge overload");
    case 14:return MSG("充电短路","充電短路","Charge short circuit");
    case 15:return MSG("放电短路","放電短路","Discharge short circuit");
    case 16:return MSG("充电保护管故障","充電保護管故障","Charge FET");
    case 17:return MSG("放电保护管故障","放電保護管故障","Discharge FET");
    case 19:return MSG("熔断器故障","熔斷器故障","Fuse failure");
    case 20:return MSG("模拟前端寄存器异常","類比前端暫存器異常","AFE register");
    case 21:return MSG("模拟前端通信异常","類比前端通訊異常","AFE communications");
    case 22:return MSG("二级保护器故障","二級保護器故障","Secondary protector");
    case 23:return MSG("热敏保护异常","熱敏保護異常","PTC fault");
    case 24:return MSG("程序存储校验异常","程式儲存校驗異常","Instruction flash checksum");
    case 26:return MSG("数据存储磨损","資料儲存磨損","Data flash wear");
    case 28:case 29:case 30:case 31:return MSG("温度探头断路","溫度探頭斷路","Open thermistor");
    default:return NULL;
    }
}
static void evidence_codes(lv_event_t *event){
    (void)event;
    const incident *s=&reports.selected;
    report_open();
    lv_obj_t *p=reports.sheet;
    solis_back(p,show_evidence,0,0,50,46);
    report_text(p,53,12,226,&meter_16,INK,s->kind==REPORT_SW?
        MSG("本口历史标志","本口歷史旗標","Latched port flags"):
        MSG("当次保护码","當次保護碼","Reported codes"),0);
    char raw[60];
    snprintf(raw,sizeof raw,"%s   0x%08X",s->kind==REPORT_PF?"PFStatus":
        s->kind==REPORT_SW?"SW6306":"SafetyStatus",(unsigned)s->flags);
    report_text(p,232,13,232,&meter_14,SUB,raw,2);
    lv_obj_t *list=box(p,8,46,464,215,0,PAPER);
    lv_obj_add_flag(list,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(list,LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list,LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_style_width(list,3,LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_color(list,sol(SUB),LV_PART_SCROLLBAR);
    unsigned row=0;
    for(uint32_t mask=s->flags;mask;mask&=mask-1){
        unsigned bit=__builtin_ctz(mask);
        const char *code=NULL,*name=NULL;
        if(s->kind==REPORT_SW){
            if(bit<20 && bit!=12)name=event_label(bit);
        }else if(s->kind==REPORT_PF)name=permanent_fault(bit,&code);
        else{
            incident part={.kind=REPORT_SAFETY,.flags=1u<<bit};
            name=incident_name(&part,&code);
        }
        lv_obj_t *item=box(list,0,54*row++,458,49,10,PANEL);
        snprintf(raw,sizeof raw,"%02u",bit);
        report_text(item,10,14,35,&meter_14,SUB,raw,1);
        if(code && *code)report_text(item,52,12,87,&meter_16,DANGER,code,0);
        else if(s->kind!=REPORT_SW)name=NULL;
        report_text(item,s->kind==REPORT_SW?52:142,12,312,&meter_16,INK,
            name?name:MSG("未定义标志","未定義旗標","Unrecognized flag"),0);
    }
    if(row==1 && s->kind!=REPORT_SW){
        lv_obj_t *more=box(list,0,55,458,152,10,PANEL);
        bool chgc=s->kind==REPORT_SAFETY && (s->flags&(1u<<23));
        report_text(more,14,11,424,&meter_16,ACCENT,chgc?
            MSG("为什么调高过流保护仍会停充？","為何調高過流保護仍會停充？","Why changing OCC does not fix CHGC"):
            MSG("处理建议","處理建議","Suggested action"),0);
        const char *advice=chgc?
            MSG("CHGC 检查电池电流相对当前请求的偏差和持续时间。OCC 检查固定限值，二者独立。先停充，再核对电池电流和电芯状态。勿提高保护值。",
                "CHGC 檢查電池電流相對目前請求的偏差和持續時間。OCC 檢查固定限值，兩者獨立。先停充，再核對電池電流和電芯狀態。勿提高保護值。",
                "CHGC checks excess over the live request for a delay. OCC checks a separate fixed limit. Stop charging. Check combined input, temperatures and cells. Keep protection limits."):
            incident_help(s);
        lv_obj_t *body=text_leaf(more,14,44,427,&meter_16,INK,advice,0,false);
        lv_label_set_long_mode(body,LV_LABEL_LONG_WRAP);
    }
    report_text(p,10,278,460,&meter_14,SUB,s->kind==REPORT_SW?
        MSG("标志会保留，不能据此断定本次关断的原因。","旗標會保留，無法據此斷定本次關斷的原因。",
            "Latched flags may predate this shutdown."):
        row==1?MSG("历史记录，当前状态请看保护页。","歷史記錄，目前狀態請看保護頁。",
                   "Saved event. See Protection for live status."):
        MSG("同次读到多个标志时，无法判断触发顺序。","同次讀到多個旗標時，無法判斷觸發順序。",
            "Flags in one response do not reveal the order of events."),1);
}
static void show_evidence(lv_event_t *event){
    (void)event;
    incident *s=&reports.selected;
    // The status word and optional request can arrive one slot apart.
    // Refresh strictly by serial, never by the changing row number.
    for(unsigned i=0;i<INCIDENT_HISTORY;i++){
        incident current;
        if(!incident_get(i,&current))break;
        if(s->serial && current.serial==s->serial){*s=current;break;}
    }
    report_open();
    lv_obj_t *p=reports.sheet;
    solis_back(p,evidence_back,0,0,50,46);
    report_text(p,53,12,207,&meter_16,INK,MSG("现场快照","現場快照","Event snapshot"),0);
    char str[80];
    if(s->flags && (s->kind==REPORT_SAFETY || s->kind==REPORT_PF || s->kind==REPORT_SW)){
        lv_obj_t *codes=report_key(p,299,3,173,40,PANEL,evidence_codes,NULL);
        snprintf(str,sizeof str,"%s  %u",s->kind==REPORT_SW?MSG("历史标志","歷史旗標","Saved flags"):
            MSG("保护码","保護碼","Codes"),(unsigned)__builtin_popcount(s->flags));
        report_text(codes,2,9,142,&meter_16,ACCENT,str,1);
        report_text(codes,141,11,26,&lv_font_montserrat_16,ACCENT,LV_SYMBOL_RIGHT,1);
    }else{
        report_time(str,sizeof str,s->when);
        report_text(p,254,13,201,&meter_14,SUB,str,2);
    }
    for(int i=0;i<3;i++){
        bool valid=(s->sources&(1u<<i))!=0;
        lv_obj_t *o=box(p,8+i*157,49,150,62,11,valid?PANEL:INSET);
        snprintf(str,sizeof str,"C%d%s",i+1,valid?"   IN":"");
        report_text(o,1,6,148,&meter_14,valid?AMBER:SUB,str,1);
        unsigned dw=s->port_dw[i];
        snprintf(str,sizeof str,"%u.%u W",dw/10,dw%10);
        report_text(o,0,27,150,&meter_20,valid?INK:SUB,valid?str:"--",1);
    }
    bool request=s->kind==REPORT_SAFETY && (s->flags&0x02800000u);
    lv_obj_t *g=box(p,8,117,464,66,11,PANEL);
    for(int i=0;i<3;i++){
        const char *caption;
        strcpy(str,"--");
        if(i==0){
            caption=MSG("电池总压","電池總壓","Pack");
            if(s->pack_mv)snprintf(str,sizeof str,"%u.%03u V",s->pack_mv/1000,s->pack_mv%1000);
        }else if(i==1){
            caption=MSG("BQ 电流","BQ 電流","BQ current");
            if(s->has_ma)snprintf(str,sizeof str,"%d mA",s->charging_ma);
        }else if(request){
            caption=MSG("事后请求","事後請求","Later request");
            if(s->has_request){
                if(s->request_ma==UINT16_MAX)strcpy(str,"MAX");
                else snprintf(str,sizeof str,"%u mA",s->request_ma*(s->request_scale?s->request_scale:1u));
            }
        }else{
            caption=MSG("合计输入","合計輸入","Input sum");
            if(s->sources)snprintf(str,sizeof str,"%u.%u W",s->before_dw/10,s->before_dw%10);
        }
        if(i)box(g,155*i,12,1,42,0,LINE);
        report_text(g,155*i+2,6,150,&meter_14,SUB,caption,1);
        report_text(g,155*i+2,31,150,&meter_16,i==2 && request?ACCENT:INK,str,1);
    }
    lv_obj_t *cells=box(p,8,189,464,63,11,PANEL);
    if(s->cell_count){
        for(unsigned i=0;i<s->cell_count;i++){
            int w=464/s->cell_count;
            snprintf(str,sizeof str,meter_style()?"#%u":"C%u",i+1);
            report_text(cells,i*w,6,w,&meter_14,SUB,str,1);
            snprintf(str,sizeof str,"%u.%03u",s->cell_mv[i]/1000,s->cell_mv[i]%1000);
            report_text(cells,i*w,30,w,&meter_16,INK,str,1);
        }
    }else report_text(cells,0,19,464,&meter_16,SUB,
        MSG("未取得同期电芯电压","未取得同期電芯電壓","No nearby cell voltage sample"),1);
    report_text(p,10,260,460,&meter_14,SUB,
        MSG("事件附近采样 · 电芯单位 V · 电流按当时倍率换算","事件附近取樣 · 電芯單位 V · 電流按當時倍率換算",
            "Nearby samples. Cells in V. Currents scaled at capture."),1);
    report_text(p,10,286,460,&meter_14,request?ACCENT:SUB,request?
        MSG("保护后请求值可能改变，不能当作触发阈值。","保護後請求值可能改變，不能當作觸發閾值。",
            "The later request may differ from the trip value."):
        MSG("缺少有效读数的端口显示 --，不代表零功率。","缺少有效讀數的連接埠顯示 --，不代表零功率。",
            "A missing input sample is not a zero."),1);
}
