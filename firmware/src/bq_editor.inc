/* Included by bq_config_ui.c. No I2C operations or writes while typing. */
enum { DECIMAL=10, CLEAR, ERASE, SIGN, DOWN, UP, REVERT, DOUBLE_ZERO };
static float choices[16];
static int choice_count;
static bool ambiguous;

static void submit(lv_event_t *e);
static void review_cb(lv_event_t *e);
static void password_ok(lv_event_t *e);

static bool same(float a,float b){
    return isfinite(a) && isfinite(b) && fabsf(a-b)<0.00001f;
}
static bool member(const float *set,int n,float v){
    for(int i=0;i<n;i++)if(same(set[i],v))return true;
    return false;
}
// V7 exposes converted thresholds and times but not the AFE flags. Use
// all sibling readings. If they don't discriminate, offer only common values.
static void short_options(int p){
    static const float mv[2][8]={{22.2f,33.3f,44.4f,55.5f,66.65f,77.75f,88.85f,100},
                                 {44.4f,66.6f,88.8f,111.1f,133.3f,155.5f,177.7f,200}};
    static const float d2[]={0,31,61,92,122,153,183,214,244,275,305,335,366,396,427,458};
    bool voltage=p==P(SCD1_MV)||p==P(SCD2_MV)||p==P(SCC_MV);
    bool fits[2]={false,false};
    float delays[2][16];
    for(int m=0;m<2;m++){
        int k=m+1;
        for(int i=0;i<16;i++)delays[m][i]=(p==P(SCD2_US)?d2[i]:61*i)*k;
        if(voltage){
            fits[m]=member(mv[m],8,cached(P(SCD1_MV))) && member(mv[m],8,cached(P(SCD2_MV))) &&
                    member(mv[m],8,cached(P(SCC_MV)));
        }else if(p==P(SCC_US))fits[m]=!m;
        else{
            int d1=bq_config_get_scd1_us();
            fits[m]=d1<=915*k && !(d1%(61*k)) && member(d2,16,cached(P(SCD2_US))/k);
        }
    }
    ambiguous=fits[0]==fits[1];
    if(!fits[0]&&!fits[1])return;
    const float *set=voltage?mv[!fits[0]]:delays[!fits[0]];
    int count=voltage?8:16;
    for(int i=0;i<count;i++){
        if(ambiguous&&!member(voltage?mv[1]:delays[1],count,set[i]))continue;
        choices[choice_count++]=set[i];
    }
}
static bool short_field(int p){return p>=P(SCD1_MV) && p<=P(SCC_US);}
static bool picker(int p){
    return p==P(CELL_CNT)||p==P(TS2_MODE)||p==P(BAL_CFG)||short_field(p);
}
static void make_choices(int p){
    choice_count=0;ambiguous=false;
    if(p==P(CELL_CNT))for(int i=3;i<=6;i++)choices[choice_count++]=i;
    else if(p==P(TS2_MODE)){choices[0]=0;choices[1]=1;choice_count=2;}
    else if(short_field(p))short_options(p);
}
static void limits(int p,float *lo,float *hi){
    const field_t *f=&fields[p];
    *lo=f->min;
    *hi=f->max;
    if(f->scaled){
        float bound=32767.0f*ui.scale;
        if(*lo < -bound)*lo=-bound;
        if(*hi > bound)*hi=bound;
    }
}
// Only characters inserted by the keypad can appear here. Keep partially
// entered signs and decimal points distinct from a numeric zero.
static bool parse_number(float *out){
    const char *s=ui.text;
    bool neg=*s=='-';
    if(neg)s++;
    if(!*s)return false;
    unsigned v=0,div=1;
    bool dot=false;
    for(;*s;s++){
        if(*s=='.' && !dot){dot=true;if(!s[1])return false;continue;}
        if(*s<'0'||*s>'9'||v>9999999u)return false;
        v=v*10+(*s-'0');
        if(dot)div*=10;
    }
    *out=(neg?-(float)v:(float)v)/div;
    return true;
}
static const char *invalid(float v){
    float lo,hi;
    limits(ui.p,&lo,&hi);
    if(!isfinite(v)||v<lo||v>hi)return TR("超出范围","超出範圍","Out of range");
    // Both V7 libraries reject zero for these IDs, despite the header.
    if(ui.p>=P(CAL_CURRENT) && v==0)return TR("此项不支持零","此項不支援零","Zero unsupported");
    if(fields[ui.p].scaled && (int)v%ui.scale)return TR("需为倍率的整数倍","須為倍率的整數倍","Check scale step");
    if(picker(ui.p) && ui.p!=P(BAL_CFG) && !member(choices,choice_count,v))
        return TR("档位不可用","檔位不可用","Unavailable");
    if(ui.p==P(BAL_CFG) && (((unsigned)v^(unsigned)ui.before)&0xc0))
        return TR("保留位","保留位","Reserved");
    // SLPT is clamped to zero in the current V7 range table. Never submit
    // a different value from the one that was confirmed.
    if(ui.p==P(BAL_SLPT))return TR("当前库只支持读取","目前僅可讀取","Read only");
    return NULL;
}
static bool modified(void){
    if(!isfinite(ui.target)||invalid(ui.target))return false;
    if(picker(ui.p))return !same(ui.target,ui.before);
    char lhs[24],rhs[24];
    number_text(lhs,sizeof lhs,ui.p,ui.before);
    number_text(rhs,sizeof rhs,ui.p,ui.target);
    return strcmp(lhs,rhs)!=0;
}
static void paint_number(void){
    const field_t *f=&fields[ui.p];
    float lo,hi;
    limits(ui.p,&lo,&hi);
    if(!parse_number(&ui.target))ui.target=NAN;
    const char *why=isfinite(ui.target)?invalid(ui.target):NULL;
    char hint[76];
    if(isfinite(ui.target) && ui.target>hi)snprintf(hint,sizeof hint,"%s %.7g",TR("上限","上限","Max"),(double)hi);
    else if(isfinite(ui.target) && ui.target<lo)snprintf(hint,sizeof hint,"%s %.7g",TR("下限","下限","Min"),(double)lo);
    else if(why)snprintf(hint,sizeof hint,"%s",why);
    else if(f->scaled && ui.scale>1)snprintf(hint,sizeof hint,"%.0f ~ %.0f  (x%u)",lo,hi,ui.scale);
    else if(ui.p==P(CC_GAIN))snprintf(hint,sizeof hint,"0.1 ~ 4.0000");
    else snprintf(hint,sizeof hint,"%s %.0f ~ %.0f",TR("范围","範圍","Range"),lo,hi);
    lv_label_set_text(ui.hint,hint);
    lv_obj_set_style_text_color(ui.hint,sol(why?DANGER:SUB),0);
    int w=174-lv_txt_get_width(f->unit,strlen(f->unit),font(14),0,LV_TEXT_FLAG_NONE);
    int size=36;
    if(lv_txt_get_width(ui.text,strlen(ui.text),font(size),0,LV_TEXT_FLAG_NONE)>w)size=24;
    if(lv_txt_get_width(ui.text,strlen(ui.text),font(size),0,LV_TEXT_FLAG_NONE)>w)size=20;
    lv_obj_set_style_text_font(ui.number,font(size),0);
    lv_obj_set_style_bg_opa(ui.number,ui.replace?LV_OPA_COVER:LV_OPA_TRANSP,0);
    lv_label_set_text(ui.number,*ui.text?ui.text:" ");
    enable(ui.next,available() && modified());
}
static void number_cb(lv_event_t *e){
    int k=arg(e);
    char *s=ui.text;
    size_t n=strlen(s);
    const field_t *f=&fields[ui.p];
    if(k==ERASE){if(n)s[n-1]=0;}
    else if(k==CLEAR)s[0]=0;
    else if(k==REVERT)number_text(s,sizeof ui.text,ui.p,ui.before);
    else if(k==SIGN){
        if(f->min>=0 || f->max<=0)return;
        if(ui.replace)strcpy(s,"-");
        else if(s[0]=='-')memmove(s,s+1,n);
        else if(n+1<sizeof ui.text){memmove(s+1,s,n+1);s[0]='-';}
    }else if(k==UP||k==DOWN){
        float v,lo,hi;
        if(!parse_number(&v))v=ui.before;
        limits(ui.p,&lo,&hi);
        int step=(int)f->step;
        if(f->scaled && step%ui.scale)step=ui.scale;
        v+=(k==UP?step:-step);
        if(v<lo||v>hi)return;
        number_text(s,sizeof ui.text,ui.p,v);
    }else{
        if(ui.replace)s[0]=0;
        if(f->max==0 && !*s)strcpy(s,"-");
        char *mag=s+(*s=='-');
        char *dot=strchr(mag,'.');
        if(k==DECIMAL){
            if(!f->decimals||dot)return;
            if(!*mag)strcpy(mag,"0");
            strcat(mag,".");
        }else{
            int count=k==DOUBLE_ZERO?2:1;
            if(strlen(mag)+count>7 || (dot&&strlen(dot+1)+count>f->decimals))return;
            if(!strcmp(mag,"0"))mag[0]=0;
            if(count==2 && !*mag)count=1;
            n=strlen(s);
            while(count--)s[n++]=(char)('0'+(k==DOUBLE_ZERO?0:k));
            s[n]=0;
        }
    }
    ui.replace=k==REVERT;
    paint_number();
}

static void keypad(lv_event_cb_t cb,int extra){
    for(int i=0;i<12;i++){
        int id=i<9?i+1:i==9?extra:i==10?0:ERASE;
        char digit[2]={(char)('0'+id),0};
        const char *s=id==CLEAR?TR("清空","清空","Clear"):id==DECIMAL?".":id==ERASE?LV_SYMBOL_BACKSPACE:
                      id==DOUBLE_ZERO?"00":digit;
        key(ui.screen,221+(i%3)*85,50+(i/3)*66,79,60,s,id==CLEAR?16:24,
            id==ERASE||id==CLEAR?SOFT:PANEL,id==ERASE||id==CLEAR?ACCENT:INK,cb,id);
    }
}
static void number_editor(void){
    const field_t *f=&fields[ui.p];
    bool both=f->min<0 && f->max>0;
    lv_obj_t *o=box(ui.screen,10,50,201,144,PANEL);
    const char *caption=calibration(ui.p)?TR("读数","讀值","Read"):
        ui.p==P(REQ_ALL)?TR("最低值","最低值","Min"):TR("当前值","目前值","Now");
    label(o,caption,14,SUB,LV_ALIGN_TOP_LEFT,11,12);
    char buf[32];
    value_text(buf,sizeof buf,ui.p,ui.before);
    label(o,buf,14,INK,LV_ALIGN_TOP_RIGHT,-11,12);
    box(o,11,41,179,1,LINE);
    ui.number=label(o,"",36,INK,LV_ALIGN_LEFT_MID,11,0);
    lv_obj_set_style_bg_color(ui.number,sol(SOFT),0);
    lv_obj_set_style_radius(ui.number,4,0);
    label(o,f->unit,14,SUB,LV_ALIGN_RIGHT_MID,-11,9);
    box(o,11,101,179,2,ACCENT);
    ui.hint=label(o,"",14,SUB,LV_ALIGN_BOTTOM_LEFT,11,-11);
    if(both||f->decimals){
        key(ui.screen,10,202,98,46,both?"+/-":TR("还原","還原","Restore"),16,SOFT,ACCENT,number_cb,both?SIGN:REVERT);
        key(ui.screen,114,202,97,46,TR("清空","清空","Clear"),16,SOFT,ACCENT,number_cb,CLEAR);
    }else{
        int step=(int)f->step;
        if(f->scaled && step%ui.scale)step=ui.scale;
        for(int i=0;i<2;i++){
            snprintf(buf,sizeof buf,"%c%d",i?'+':'-',step);
            key(ui.screen,10+104*i,202,97,46,buf,20,SOFT,ACCENT,number_cb,i?UP:DOWN);
        }
    }
    ui.next=key(ui.screen,10,256,201,54,TR("核对修改  ","核對修改  ","Review  "),20,ACTION,WHITE,review_cb,0);
    label(ui.next,LV_SYMBOL_RIGHT,16,WHITE,LV_ALIGN_RIGHT_MID,-21,0);
    keypad(number_cb,f->decimals?DECIMAL:both?DOUBLE_ZERO:CLEAR);
    paint_number();
}
static void pick_cb(lv_event_t *e){
    int i=arg(e);
    if(ui.p==P(BAL_CFG)){
        if(i>=6)return;
        ui.target=(unsigned)ui.target^(1u<<i);
    }else if(i<choice_count)ui.target=choices[i];
    render(EDIT);
}
static void choice_editor(void){
    bool bits=ui.p==P(BAL_CFG);
    int count=bits?8:choice_count;
    int cols=count<=4?2:4;
    int rows=LV_MAX(1,(count+cols-1)/cols);
    char buf[64],val[26];
    value_text(val,sizeof val,ui.p,ui.before);
    snprintf(buf,sizeof buf,"%s   %s",TR("当前值","目前值","Current"),val);
    label(ui.screen,buf,16,SUB,LV_ALIGN_TOP_LEFT,13,54);
    if(bits){
        snprintf(buf,sizeof buf,"%s   0x%02X",TR("新值","新值","New"),(unsigned)ui.target);
        label(ui.screen,buf,16,ACCENT,LV_ALIGN_TOP_RIGHT,-14,54);
    }else if(ambiguous){
        label(ui.screen,TR("仅显示共用档位","僅顯示共用檔位","Common levels only"),14,SUB,LV_ALIGN_TOP_RIGHT,-14,54);
    }
    int w=464/cols,h=172/rows;
    for(int i=0;i<count;i++){
        bool active;
        if(bits){
            const char *flags[]={"CB","CBM","CBR","CEW","REW","CBS"};
            active=i<6 && (((unsigned)ui.target>>i)&1);
            if(i>=6)strcpy(buf,TR("保留","保留","Reserved"));
            else snprintf(buf,sizeof buf,"%s %s",flags[i],active?"ON":"OFF");
        }else{
            value_text(buf,sizeof buf,ui.p,choices[i]);
            active=same(ui.target,choices[i]);
        }
        lv_obj_t *o=key(ui.screen,10+(i%cols)*w,81+(i/cols)*h,w-4,h-4,buf,16,
                        active?ACTION:PANEL,active?WHITE:INK,pick_cb,i);
        if((bits&&i>=6)||(!bits && choices[i]==0)){
            lv_obj_add_state(o,LV_STATE_DISABLED);
            lv_obj_set_style_text_color(lv_obj_get_child(o,0),sol(SUB),0);
        }
    }
    key(ui.screen,10,256,200,54,TR("取消","取消","Cancel"),20,PANEL,INK,back,0);
    ui.next=key(ui.screen,217,256,253,54,TR("核对修改","核對修改","Review"),20,ACTION,WHITE,review_cb,0);
    enable(ui.next,modified()&&available());
}
static void editor(void){
    header(field_name(ui.p),true);
    if(picker(ui.p))choice_editor();
    else number_editor();
}
static const char *scope(void){
    if(ui.p==P(QMAX))return TR("同步更新各电芯与整包容量","同步更新各電芯與整包容量","Updates cell and pack QMax");
    if(ui.p==P(REQ_ALL))return TR("同步写入 9 档，原值为最低值","同步寫入 9 檔，原值為最低值","All 9 levels. Old value is the minimum.");
    if(ui.p==P(COV)||ui.p==P(COV_REC))return TR("同步写入 5 个温区","同步寫入 5 個溫區","Applies to all 5 zones");
    if(ui.p==P(CHG_VOLT))return TR("同步写入多个充电区间","同步寫入多個充電區間","Applies to multiple charge zones");
    if(ui.p==P(SCALE))return TR("倍率会影响容量和电流读数","倍率會影響容量和電流讀值","Changes capacity and current scaling");
    if(calibration(ui.p))return TR("根据实测值校准增益","依實測值校準增益","Adjust gain using the measured value");
    return TR("仅写入这一项，写入后回读核对","僅寫入這一項，寫入後讀回核對","Write this setting and check readback");
}
static void render_review(void){
    header(TR("核对修改","核對修改","Review"),true);
    lv_obj_t *o=box(ui.screen,10,50,460,198,PANEL);
    label(o,field_name(ui.p),20,INK,LV_ALIGN_TOP_LEFT,15,13);
    label(o,"BQ",16,SUB,LV_ALIGN_TOP_RIGHT,-15,16);
    box(o,15,49,430,1,LINE);
    for(int i=0;i<2;i++){
        lv_obj_t *side=box(o,6+i*238,53,210,101,PANEL);
        const char *name=i?TR("新值","新值","New"):TR("当前值","目前值","Current");
        if(calibration(ui.p))name=i?TR("实测值","實測值","Measured"):TR("读数","讀值","Read");
        label(side,name,16,i?ACCENT:SUB,LV_ALIGN_CENTER,0,-20);
        show_value(side,ui.p,i?ui.target:ui.before,210,14,true,i?ACCENT:INK);
    }
    label(o,LV_SYMBOL_RIGHT,20,ACCENT,LV_ALIGN_CENTER,0,5);
    label(o,scope(),16,SUB,LV_ALIGN_BOTTOM_MID,0,-14);
    key(ui.screen,10,256,200,54,TR("返回编辑","返回編輯","Edit"),20,PANEL,INK,back,0);
    key(ui.screen,217,256,253,54,calibration(ui.p)?TR("确认校准","確認校準","Calibrate"):
        TR("确认写入","確認寫入","Write"),20,ACTION,WHITE,submit,0);
}
