// In-context explanations are local, including the nine cached requests.
// The overlay has no write/scan actions. Leaving it keeps an edit intact.
static bool profile_field(unsigned field){
    return field==P(REQ_ALL) || field==P(REQ_PRE) || field==P(CHG_VOLT);
}
static const char *profile_reason(void){
    return TR("请返回保护板重新读取，勿用上次的值。","請返回保護板重新讀取，勿用上次的值。",
              "Return to BMS and read again. Old values are hidden.");
}
static void guide_close(lv_event_t *e){
    lv_obj_del(lv_obj_get_parent(lv_event_get_current_target(e)));
}
static lv_obj_t *guide_page(const char *name){
    lv_obj_t *o=box(ui.screen,0,0,480,320,PAPER);
    lv_obj_set_style_radius(o,0,0);
    lv_obj_add_flag(o,LV_OBJ_FLAG_CLICKABLE);
    solis_back(o,guide_close,0,0,53,47);
    label(o,name,language_get()==LANG_EN?16:20,INK,LV_ALIGN_TOP_LEFT,55,10);
    label(o,TR("说明","說明","Guide"),16,ACCENT,LV_ALIGN_TOP_RIGHT,-15,14);
    return o;
}
static void guide_note(lv_obj_t *parent,const char *msg,int role){
    lv_obj_t *l=label(parent,msg,16,role,LV_ALIGN_LEFT_MID,14,0);
    lv_obj_set_width(l,436);
    lv_label_set_long_mode(l,LV_LABEL_LONG_WRAP);
#ifdef SOLIS_SIM
    lv_obj_update_layout(l);
    if(lv_obj_get_height(l)>lv_obj_get_height(parent)-4)abort();
#endif
}
static void profile_page(lv_event_t *e){
    (void)e;
    lv_obj_t *o=guide_page(TR("九档请求电流","九檔請求電流","Nine current requests"));
    int32_t values[9];
    bool valid=available() && power_charge_table(values);
    lv_obj_t *grid=box(o,8,48,464,165,PANEL);
    const char *cols[]={"mA",TR("低档","低檔","Low"),TR("中档","中檔","Med"),TR("高档","高檔","High")};
    const char *rows[]={TR("标准低温区","標準低溫區","Std low"),TR("标准高温区","標準高溫區","Std high"),
        TR("推荐温区","建議溫區","Rec temp")};
    for(int i=0;i<4;i++)label(grid,cols[i],14,SUB,LV_ALIGN_TOP_MID,-168+110*i,10);
    for(int row=0;row<3;row++){
        box(grid,12,36+row*42,440,1,LINE);
        label(grid,rows[row],16,INK,LV_ALIGN_TOP_MID,-168,47+42*row);
        for(int col=0;col<3;col++){
            char v[20]="--";
            if(valid)snprintf(v,sizeof v,"%ld",(long)values[3*row+col]);
            label(grid,v,strlen(v)>6?16:20,ACCENT,LV_ALIGN_TOP_MID,-58+110*col,44+42*row);
        }
    }
    lv_obj_t *note=box(o,8,219,464,93,PANEL);
    guide_note(note,valid?TR("表中是配置值，实际请求随电池状态变化。批量写入会将这九档设为同一个值，预充单独设置。",
          "表中是設定值，實際請求隨電池狀態變化。批次寫入會把這九檔設成同一值，預充單獨設定。",
          "Live demand can differ. A batch write sets these nine entries to one value. Precharge is separate."):profile_reason(),valid?INK:AMBER);
}
static void guide_open(lv_event_t *e){
    (void)e;
    lv_obj_t *o=guide_page(ui.view==EDIT?field_name(ui.p):title(ui.group));
    const char *a,*b,*c;
    if(ui.group==PACK){
        a=TR("换包先核对电芯材料和串数。这里修改保护板，模块的设置在「电池与电源」。",
             "換包先核對電芯種類和串數。這裡修改保護板，模組的設定在「電池與電源」。",
             "Check chemistry and series count after a pack change. This page edits the BMS. Module settings live under Battery & power.");
        b=TR("设计容量用 mAh，设计能量用 cWh。设计电压与放电终止电压都指整包。",
             "設計容量用 mAh，設計能量用 cWh。設計電壓與放電終止電壓都指整包。",
             "Design capacity uses mAh. Energy uses cWh. Design and termination voltages are pack values.");
        c=TR("QMax 会同步改动单体和整包数据。电量不准时，先检查采样和串数。",
             "QMax 會同步改動單體和整包資料。電量不準時，先檢查取樣和串數。",
             "QMax affects cells and pack. For inaccurate charge levels, check sensing and series count first.");
    }else if(ui.group==REQUEST){
        a=TR("九档显示最低正值，点「查看九档」可核对每一档。写入会同时覆盖九档。",
             "九檔顯示最低正值，點「查看九檔」可核對每一檔。寫入會同時覆蓋九檔。",
             "The summary shows the lowest positive setting. Inspect all nine values before a batch write.");
        b=TR("预充只用于低电压阶段。单节满充电压会改动多个温区，按电芯规格核对。",
             "預充只用於低電壓階段。單節滿充電壓會改動多個溫區，按電芯規格核對。",
             "Precharge applies at low cell voltage. Verify the per-cell charge voltage for every affected temperature zone.");
        c=TR("双口停充先查异常记录。CHGC 与当前请求有关，不能靠调高过流保护解决。",
             "雙口停充先查異常記錄。CHGC 與目前請求有關，不能靠調高過流保護解決。",
             "Check incidents after a dual-input stop. CHGC depends on live demand. Raising OCC will not fix it.");
    }else if(ui.group==PROTECTION && ui.tab==CURRENT){
        a=TR("OCC 是整包充电过流，OCD 是放电过流。两路同时充电要看汇合后的电池电流。",
             "OCC 是整包充電過流，OCD 是放電過流。兩路同時充電要看合流後的電池電流。",
             "OCC and OCD are pack charge and discharge overcurrent. For dual input, check total battery current.");
        b=TR("CHGC 看实际电流与当前请求的差。达到差值并持续到延时才触发。PCHGC 对应预充。",
             "CHGC 看實際電流與目前請求的差。達到差值並持續到延時才觸發。PCHGC 對應預充。",
             "CHGC checks excess over the live request for the set delay. PCHGC covers precharge.");
        c=TR("先停充或断开负载，核对异常代码。优先降低端口功率，勿提高保护值来消除报警。",
             "先停充或斷開負載，核對異常代碼。優先降低連接埠功率，勿提高保護值來消除警報。",
             "Stop charging or disconnect the load. Check the code and lower port power. Do not raise protection limits to hide a trip.");
    }else if(ui.group==PROTECTION){
        a=ui.tab==VOLT?TR("COV 看最高单体电压，CUV 看最低单体电压。整包电压正常也可能触发。",
            "COV 看最高單體電壓，CUV 看最低單體電壓。整包電壓正常也可能觸發。",
            "COV looks at the highest cell. CUV looks at the lowest. The total voltage may appear normal."):
          ui.tab==TEMP?TR("分别检查充电、放电和保护管温度。先停用并检查通风与温度探头。",
            "分別檢查充電、放電和保護管溫度。先停用並檢查通風與溫度探頭。",
            "Charge, discharge and FET temperatures use separate limits. Stop and check airflow and sensors."):
          TR("短路项使用采样电压和延时，单位为 mV 和 us。不要填端口电流。",
             "短路項使用取樣電壓和延時，單位為 mV 和 us。不要填連接埠電流。",
             "Short circuit settings use sense voltage (mV) and delay (us). Do not enter a USB current limit.");
        b=TR("触发、延时与恢复各有作用。保护后先停止使用，核对电芯、接线与对应的保护记录。",
             "觸發、延時與恢復各有作用。保護後先停止使用，核對電芯、接線與對應的保護記錄。",
             "Trip, delay and recovery differ. After a trip, stop use and check the cells, wiring and matching incident.");
        c=TR("数值范围只表示允许输入。请按电芯和保护板的规格核对，不要放宽保护。",
             "數值範圍只表示允許輸入。請按電芯和保護板的規格核對，不要放寬保護。",
             "Input ranges describe the editor. Verify against cell and BMS ratings. Keep protective limits in place.");
    }else if(ui.group==BALANCE){
        a=TR("先在电池详情核对每节电压、最高与最低电芯，以及均衡状态。",
             "先在電池詳情核對每節電壓、最高與最低電芯，以及均衡狀態。",
             "Check individual cell voltages, the highest and lowest cells and balancing status in Battery details.");
        b=TR("均衡是否启动还受温度、电量和工作状态影响。压差大时先检查采样线与电芯。",
             "均衡是否啟動還受溫度、電量和工作狀態影響。壓差大時先檢查取樣線與電芯。",
             "Temperature, charge level and state affect balancing. For a large spread check the sensing leads and cells.");
        c=TR("均衡参数需匹配实际电芯与电路。不确定时记录原值，保留原配置。",
             "均衡參數需匹配實際電芯與電路。不確定時記錄原值，保留原設定。",
             "Balance settings must match cells and hardware. Keep the original values when unsure.");
    }else{
        a=TR("校准会改变保护板的测量结果。先确认仪表、单位、接线和电流方向。",
             "校準會改變保護板的測量結果。先確認儀表、單位、接線和電流方向。",
             "Calibration changes reported values. Verify the reference meter, units, wiring and current direction first.");
        b=TR("倍率会同时影响容量与电流。遇到功率异常，先查端口与电池读数来源。",
             "倍率會同時影響容量與電流。遇到功率異常，先查連接埠與電池讀值來源。",
             "Scaling affects capacity and current. Verify which sensor supplied each reading before adjusting it.");
        c=TR("增益、偏移和复位用于维护。复位会断开连接，无法修复接线或电芯故障。",
             "增益、偏移和重設用於維護。重設會斷開連線，無法修復接線或電芯故障。",
             "Gain, offset and reset are for service. A reset disconnects the BMS and cannot repair a cell or wiring fault.");
    }
    const char *lines[]={a,b,c};
    for(unsigned i=0;i<3;i++)guide_note(box(o,8,48+90*i,464,84,PANEL),lines[i],i==2?AMBER:INK);
}
