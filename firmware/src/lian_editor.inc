// Never save a PIN in sys_config. The review always binds the exact device,
// original raw value and proposed raw value to one command.
static void la_edit(lv_event_t *e){
    int k=arg(e);
    const la_field *f=la_fields+k;
    laui.field=k;laui.view=LA_EDIT;laui.entry[0]=0;laui.digits=0;
    laui.old=la_width(f->page,f->offset)==2?la_u32(f->page,f->offset):la_u16(f->page,f->offset);
    la_draw();
}
static bool la_parse(const la_field *f){
    const char *p=laui.entry;
    bool negative=*p=='-';
    if(negative && f->format!=L_SIGNED)return false;
    p+=negative;
    if(!*p || *p=='.')return false;
    unsigned n=0,scale=1;
    bool dot=false;
    while(*p){
        if(*p=='.'&&!dot){dot=true;p++;if(!*p)return false;continue;}
        if(*p<'0'||*p>'9'||n>1000000u)return false;
        n=10*n+(*p++-'0');
        if(dot)scale*=10;
    }
    if(f->format==L_SHUNT || f->format==L_XBB){
        if(scale>(f->format==L_XBB?100u:1000u))return false;
        float value=(float)n/scale;memcpy(&n,&value,4);
    }else if(f->format==L_TENTH || f->format==L_CAP){
        unsigned mult=f->format==L_CAP?1000:10;
        if(scale>10 || n>10000)return false;
        n*=mult/scale;
    }else{
        if(dot || n>65535 || (f->format==L_SIGNED && n>100))return false;
        if(negative)n=(uint16_t)(-(int)n);
    }
    if(f->page==LA_SYSTEM && f->offset==0 && n!=g_sys_config.cell_count)return false;
    laui.draft=n;
    return n!=laui.old && la_allowed(f->page,f->offset,laui.data[f->page],n);
}
static void la_input(lv_event_t *e){
    int k=arg(e);
    const la_field *f=la_fields+laui.field;
    if(laui.view==LA_EDIT && f->format==L_CHEM){
        if(k<0 || k>1 || (unsigned)k==laui.old)return;
        laui.draft=k;laui.view=LA_REVIEW;
    }else if(laui.view==LA_REVIEW){
        bool saved=bt_la_saved(&laui.id);
        if(k==13){
            bt_la_clear();
            memset(laui.pin,0,4);laui.digits=0;
        }else if(k==12){
            if(!saved && laui.digits!=4)return;
            uint8_t result=bt_la_submit(&laui.id,f->page,f->offset,laui.old,laui.draft,saved?NULL:laui.pin);
            memset(laui.pin,0,4);laui.digits=0;
            if(result==LA_PENDING){laui.waiting=f->page+1;laui.view=LA_SEND;}
            else laui.error=result;
        }else if(k==11 && laui.digits)laui.pin[--laui.digits]=0;
        else if(k>=0&&k<=9&&laui.digits<4)laui.pin[laui.digits++]=k;
    }else if(laui.view==LA_EDIT){
        unsigned n=strlen(laui.entry);
        if(k==12){if(la_parse(f))laui.view=LA_REVIEW;}
        else if(k==11){if(n)laui.entry[n-1]=0;}
        else if(k==10 && f->format==L_SIGNED){
            if(*laui.entry=='-')memmove(laui.entry,laui.entry+1,n);
            else if(n<sizeof laui.entry-1){memmove(laui.entry+1,laui.entry,n+1);laui.entry[0]='-';}
        }else if(n<8 && (k<10 || (k==10 && n && !strchr(laui.entry,'.')))){
            laui.entry[n]=k==10?'.':'0'+k;laui.entry[n+1]=0;
        }
    }
    la_draw();
}
static void la_editor(void){
    const la_field *f=la_fields+laui.field;
    la_header(TR(f->zh,f->tw,f->en));
    if(laui.view==LA_SEND || laui.view==LA_DONE){
        bool ok=laui.outcome==LA_OK;
        const char *msg=laui.view==LA_SEND?TR("写入并核对","寫入並核對","Writing and checking"):
            ok?TR("已保存并核实","已儲存並核實","Saved and verified"):
            laui.outcome==LA_BAD_PIN?TR("保护板密码不匹配","保護板密碼不符","Incorrect BMS PIN"):
            laui.outcome==LA_WAIT?TR("请等待十秒后再试","請等待十秒後再試","Wait 10 seconds"):
            laui.outcome==LA_UNSUPPORTED?TR("设备不支持此项","裝置不支援此項","Unsupported setting"):
            laui.outcome==LA_UNCERTAIN?TR("保护板回读值不一致","保護板讀回值不一致","BMS readback differs"):
            laui.outcome==LA_LOCKED?TR("请更新蓝牙模块","請更新藍牙模組","Update receiver"):
            laui.outcome==LA_CHANGED?TR("原值已改变","原值已改變","Value changed"):
            la_error_text(laui.outcome);
        label(ui.screen,msg,20,laui.view==LA_SEND?ACCENT:ok?GREEN:DANGER,LV_ALIGN_CENTER,0,-18);
        if(laui.view==LA_DONE && laui.outcome==LA_BAD_PIN)
            label(ui.screen,TR("下次确认时请重新输入","下次確認時請重新輸入","Enter PIN on next review"),16,SUB,LV_ALIGN_CENTER,0,22);
        if(laui.view==LA_DONE && (laui.outcome==LA_NO_REPLY || laui.outcome==LA_BUS ||
            laui.outcome==LA_LINK_LOST || laui.outcome==LA_FAILED))
            label(ui.screen,TR("结果未知，请先重新读取","結果未知，請先重新讀取","Result unknown. Read again first"),16,SUB,LV_ALIGN_CENTER,0,22);
        if(ok){
            char text[40];la_format(text,sizeof text,laui.field);
            label(ui.screen,text,20,INK,LV_ALIGN_CENTER,0,20);
        }
        return;
    }
    bool pin=laui.view==LA_REVIEW;
    char old[40],text[64];la_format(old,sizeof old,laui.field);
    if(!pin && f->format==L_CHEM){
        static const uint8_t order[]={0,3,1,2};
        unsigned profile=g_sys_config.batt_type_idx;
        label(ui.screen,TR("仅可匹配主板电池类型","僅可匹配主板電池類型","Match PD300 battery profile"),
              16,SUB,LV_ALIGN_TOP_MID,0,66);
        for(int i=0;i<4;i++){
            unsigned v=order[i];
            bool current=v==laui.old;
            bool match=v==1?profile==0:v==0&&(profile==5||profile==6);
            lv_obj_t *o=key(ui.screen,12+i%2*232,105+i/2*76,224,68,la_chem(v),20,
                current?ACCENT:PANEL,current?WHITE:INK,la_input,v);
            if(current)lv_obj_remove_event_cb(o,la_input);
            else enable(o,match && laui.old<=3);
        }
        label(ui.screen,TR("更改类型可能重置保护参数","更改類型可能重設保護參數","May reset protection limits"),
              16,DANGER,LV_ALIGN_TOP_MID,0,273);
        return;
    }
    if(pin && bt_la_saved(&laui.id)){
        lv_obj_t *summary=box(ui.screen,12,57,456,115,PANEL);
        label(summary,TR("原值","原值","Current"),16,SUB,LV_ALIGN_TOP_MID,-113,16);
        label(summary,TR("新值","新值","New"),16,SUB,LV_ALIGN_TOP_MID,113,16);
        label(summary,old,20,INK,LV_ALIGN_CENTER,-113,16);
        snprintf(text,sizeof text,"%s %s",laui.entry,f->unit);
        label(summary,f->format==L_CHEM?la_chem(laui.draft):text,20,ACCENT,LV_ALIGN_CENTER,113,16);
        label(summary,LV_SYMBOL_RIGHT,16,SUB,LV_ALIGN_CENTER,0,16);
        label(ui.screen,TR("使用本板绑定密码","使用本板綁定密碼","Using saved BMS PIN"),16,SUB,LV_ALIGN_TOP_LEFT,25,201);
        key(ui.screen,304,187,164,48,TR("忘记密码","忘記密碼","Forget PIN"),16,SOFT,ACCENT,la_input,13);
        key(ui.screen,12,254,164,54,TR("返回修改","返回修改","Edit"),16,SOFT,INK,la_back,0);
        key(ui.screen,187,254,281,54,TR("确认写入","確認寫入","Write"),16,DANGER,WHITE,la_input,12);
        return;
    }
    lv_obj_t *card=box(ui.screen,12,52,207,198,PANEL);
    label(card,TR("原值","原值","Current"),14,SUB,LV_ALIGN_TOP_LEFT,12,12);
    label(card,old,16,INK,LV_ALIGN_TOP_RIGHT,-12,11);
    snprintf(text,sizeof text,"%s %s",*laui.entry?laui.entry:"--",f->unit);
    label(card,f->format==L_CHEM?la_chem(laui.draft):text,20,ACCENT,LV_ALIGN_TOP_MID,0,57);
    bool ready=pin?laui.digits==4:la_parse(f);
    if(pin){
        label(card,TR("保护板密码","保護板密碼","BMS PIN"),16,SUB,LV_ALIGN_TOP_MID,0,91);
        snprintf(text,sizeof text,"%c   %c   %c   %c",laui.digits?'*':'_',laui.digits>1?'*':'_',
             laui.digits>2?'*':'_',laui.digits>3?'*':'_');
        label(card,text,20,INK,LV_ALIGN_TOP_MID,0,120);
        label(card,TR("核实后记住本板密码","核實後記住本板密碼","Save PIN after check"),14,SUB,LV_ALIGN_TOP_MID,0,162);
    }else{
        label(card,ready?TR("请核对单位","請核對單位","Check units"):
              !*laui.entry?TR("输入新值","輸入新值","Enter a value"):
              TR("未更改或超出范围","未更改或超出範圍","Same or out of range"),
              14,ready?GREEN:SUB,LV_ALIGN_TOP_MID,0,112);
        label(card,TR("请核对保护板编号","請核對保護板編號","Check BMS number"),14,SUB,LV_ALIGN_TOP_MID,0,151);
    }
    lv_obj_t *go=key(ui.screen,12,258,207,52,pin?TR("确认写入","確認寫入","Write"):
        TR("下一步","下一步","Review"),16,pin?DANGER:ACTION,WHITE,la_input,12);
    enable(go,ready);
    for(int i=0;i<12;i++){
        int k=i<9?i+1:i==9?10:i==10?0:11;
        if(k==10&&(pin||f->format==L_INT))continue;
        char digit[2]={(char)('0'+k),0};
        const char *s=k==10?(f->format==L_SIGNED?"+/-":"."):k==11?LV_SYMBOL_BACKSPACE:digit;
        key(ui.screen,229+81*(i%3),52+66*(i/3),76,60,s,20,k>9?SOFT:PANEL,INK,la_input,k);
    }
}
