#include "solis.h"
/* BQ40Z80 设置页(screen_BQ40Z80SET)：首页是分类卡片，点卡片进参数子页(名称|-|值|+|写入)
 * 子页返回回首页(解锁会话保持)，首页返回回设置菜单(BQ 重新上锁 + UI 销毁)
 * 进页探测锁定状态，200ms 定时器轮询状态/写结果/语言；+/- 只改缓存值，写入按钮走
 * bq_config(task_i2c_hw2) 异步写+校验。行控件按 slot 复用(BQ_SLOT_MAX)，对象数不随分类涨 */
#include "bq_config_ui.h"
#include "bq_config.h"
#include "lvgl.h"
#include "language.h"
#include "bq40z80.h"
#include "sys_config.h"
#include <stdio.h>
#include <string.h>

LV_FONT_DECLARE(lv_font_SourceHanSerifSC_Regular_20);

/* 分类 id */
#define BQCAT_CAP   0   /* 容量 */
#define BQCAT_OC    1   /* 过流 */
#define BQCAT_OV    2   /* 过/欠压 */
#define BQCAT_OT    3   /* 过温 */
#define BQCAT_MISC  4   /* 其他(缩放系数) */
#define BQCAT_ADV   5   /* 高级(手动增益/偏移) */
#define BQCAT_CAL   6   /* 一次性校准(填实测值->自动增益) */
#define BQCAT_SC    7   /* 短路(SCD/SCC/SC恢复) */
#define BQCAT_BAL   8   /* 均衡配置 */
#define BQCAT_NUM   9
#define BQ_SLOT_MAX 16  /* 单个分类最多行数(OC 有 16 行) */

/* 一行的控件 */
typedef struct {
    lv_obj_t * row;
    lv_obj_t * name;
    lv_obj_t * minus;
    lv_obj_t * val;
    lv_obj_t * plus;
    lv_obj_t * wr;
} bq_row_ui_t;

/* 行定义表: 参数/名称getter/浮点/步进/范围/显示格式 */
typedef struct {
    uint8_t param;
    uint8_t cat;
    const char * (*name_fn)(void);
    uint8_t is_float;
    float step;
    float min;
    float max;
    const char * fmt;
} bq_row_t;

/* 按 param id 用 C99 指定初始化器显式绑定，后面插新枚举也不会错位
 * (旧的按位置排表在插入 9 个单档请求档位后，把 REQ_ALL 的行对到了
 * BQCFG_P_REQ_LOW，UI 读到从未加载的 s_edit_i[REQ_LOW]，显 0 而 DF 里其实有值)
 * param 62/63/64/66..71(单档请求档位)故意不做 UI 行：由 BQCFG_P_REQ_ALL 一起写 */
static const bq_row_t s_rows[BQCFG_P_NUM + 1] = {
    /* 容量 */
    [BQCFG_P_DESIGN_CAP]   = { BQCFG_P_DESIGN_CAP,   BQCAT_CAP,  lang_bq_design_cap,   0, 100.0f,  1000.0f, 3276700.0f, "%d mAh" },
    [BQCFG_P_DESIGN_CWH]   = { BQCFG_P_DESIGN_CWH,   BQCAT_CAP,  lang_bq_design_cwh,   0, 10.0f,    144.0f, 3276700.0f, "%d cWh" },
    [BQCFG_P_DESIGN_VOLT]  = { BQCFG_P_DESIGN_VOLT,  BQCAT_CAP,  lang_bq_design_volt,  0, 100.0f,  3000.0f,  30000.0f, "%d mV"  },
    [BQCFG_P_QMAX]         = { BQCFG_P_QMAX,         BQCAT_CAP,  lang_bq_qmax,         0, 100.0f,  1000.0f, 3276700.0f, "%d mAh" },
    /* 电压保护 */
    [BQCFG_P_COV]          = { BQCFG_P_COV,          BQCAT_OV,   lang_bq_cov,          0, 1.0f,     3500.0f,   4600.0f, "%d mV"  },
    [BQCFG_P_COV_DLY]      = { BQCFG_P_COV_DLY,      BQCAT_OV,   lang_bq_cov_dly,      0, 1.0f,       0.0f,    255.0f, "%d s"   },
    [BQCFG_P_COV_REC]      = { BQCFG_P_COV_REC,      BQCAT_OV,   lang_bq_cov_rec,      0, 1.0f,     3000.0f,   4400.0f, "%d mV"  },
    [BQCFG_P_CUV]          = { BQCFG_P_CUV,          BQCAT_OV,   lang_bq_cuv,          0, 1.0f,     2000.0f,   3200.0f, "%d mV"  },
    [BQCFG_P_CUV_DLY]      = { BQCFG_P_CUV_DLY,      BQCAT_OV,   lang_bq_cuv_dly,      0, 1.0f,       0.0f,    255.0f, "%d s"   },
    [BQCFG_P_CUV_REC]      = { BQCFG_P_CUV_REC,      BQCAT_OV,   lang_bq_cuv_rec,      0, 1.0f,     2000.0f,   3300.0f,  "%d mV"  },
    /* 校准 */
    [BQCFG_P_CC_GAIN]      = { BQCFG_P_CC_GAIN,      BQCAT_ADV,  lang_bq_cc_gain,      1, 0.001f,     0.1f,      4.0f, "%.4f" },
    [BQCFG_P_CAP_GAIN]     = { BQCFG_P_CAP_GAIN,     BQCAT_ADV,  lang_bq_cap_gain,     1, 1000.0f, 29826.2f, 1193046.0f, "%.0f" },
    [BQCFG_P_CC_OFFSET]    = { BQCFG_P_CC_OFFSET,    BQCAT_ADV,  lang_bq_cc_offset,    0, 1.0f,   -1000.0f,   1000.0f, "%d"   },
    [BQCFG_P_BOARD_OFFSET] = { BQCFG_P_BOARD_OFFSET, BQCAT_ADV,  lang_bq_board_offset, 0, 1.0f,   -1000.0f,   1000.0f, "%d"   },
    /* 其他 */
    [BQCFG_P_SCALE]        = { BQCFG_P_SCALE,        BQCAT_MISC, lang_bq_scale,        0, 1.0f,       0.0f,    100.0f, "x%d"  },
    [BQCFG_P_CELL_CNT]     = { BQCFG_P_CELL_CNT,     BQCAT_MISC, lang_bq_cell_cnt,     0, 1.0f,        3.0f,      6.0f, "%d S"  },
    [BQCFG_P_TERM_VOLT]    = { BQCFG_P_TERM_VOLT,    BQCAT_CAP,  lang_bq_term_volt,    0, 100.0f,  9000.0f, 25200.0f, "%d mV" },
    [BQCFG_P_CHG_VOLT]     = { BQCFG_P_CHG_VOLT,     BQCAT_CAP,  lang_bq_chg_volt,     0, 10.0f,    3000.0f,  4500.0f, "%d mV" },
    /* 电流保护 */
    [BQCFG_P_OCC1]         = { BQCFG_P_OCC1,         BQCAT_OC,   lang_bq_occ1,         0, 100.0f,     0.0f, 3276700.0f, "%d mA" },
    [BQCFG_P_OCC1_DLY]     = { BQCFG_P_OCC1_DLY,     BQCAT_OC,   lang_bq_occ1_dly,     0, 1.0f,       0.0f,    255.0f, "%d s"  },
    [BQCFG_P_OCC2]         = { BQCFG_P_OCC2,         BQCAT_OC,   lang_bq_occ2,         0, 100.0f,     0.0f, 3276700.0f, "%d mA" },
    [BQCFG_P_OCC2_DLY]     = { BQCFG_P_OCC2_DLY,     BQCAT_OC,   lang_bq_occ2_dly,     0, 1.0f,       0.0f,    255.0f, "%d s"  },
    [BQCFG_P_OCD1]         = { BQCFG_P_OCD1,         BQCAT_OC,   lang_bq_ocd1,         0, 100.0f, -3276700.0f,     0.0f, "%d mA" },
    [BQCFG_P_OCD1_DLY]     = { BQCFG_P_OCD1_DLY,     BQCAT_OC,   lang_bq_ocd1_dly,     0, 1.0f,       0.0f,    255.0f, "%d s"  },
    [BQCFG_P_OCD2]         = { BQCFG_P_OCD2,         BQCAT_OC,   lang_bq_ocd2,         0, 100.0f, -3276700.0f,     0.0f, "%d mA" },
    [BQCFG_P_OCD2_DLY]     = { BQCFG_P_OCD2_DLY,     BQCAT_OC,   lang_bq_ocd2_dly,     0, 1.0f,       0.0f,    255.0f, "%d s"  },
    /* 过温保护(UI 单位 degC，DF 原始 0.1K) */
    [BQCFG_P_OTC]          = { BQCFG_P_OTC,          BQCAT_OT,   lang_bq_otc,          1, 0.5f,    -40.0f,    120.0f, "%.1f C" },
    [BQCFG_P_OTC_DLY]      = { BQCFG_P_OTC_DLY,      BQCAT_OT,   lang_bq_otc_dly,      0, 1.0f,      0.0f,    255.0f, "%d s"   },
    [BQCFG_P_OTC_REC]      = { BQCFG_P_OTC_REC,      BQCAT_OT,   lang_bq_otc_rec,      1, 0.5f,    -40.0f,    120.0f, "%.1f C" },
    [BQCFG_P_OTD]          = { BQCFG_P_OTD,          BQCAT_OT,   lang_bq_otd,          1, 0.5f,    -40.0f,    120.0f, "%.1f C" },
    [BQCFG_P_OTD_DLY]      = { BQCFG_P_OTD_DLY,      BQCAT_OT,   lang_bq_otd_dly,      0, 1.0f,      0.0f,    255.0f, "%d s"   },
    [BQCFG_P_OTD_REC]      = { BQCFG_P_OTD_REC,      BQCAT_OT,   lang_bq_otd_rec,      1, 0.5f,    -40.0f,    120.0f, "%.1f C" },
    [BQCFG_P_OTF]          = { BQCFG_P_OTF,          BQCAT_OT,   lang_bq_otf,          1, 0.5f,    -40.0f,    120.0f, "%.1f C" },
    [BQCFG_P_OTF_DLY]      = { BQCFG_P_OTF_DLY,      BQCAT_OT,   lang_bq_otf_dly,      0, 1.0f,      0.0f,    255.0f, "%d s"   },
    [BQCFG_P_OTF_REC]      = { BQCFG_P_OTF_REC,      BQCAT_OT,   lang_bq_otf_rec,      1, 0.5f,    -40.0f,    120.0f, "%.1f C" },
    [BQCFG_P_OC_THR]       = { BQCFG_P_OC_THR,       BQCAT_OV,   lang_bq_oc_thr,       0, 100.0f,     0.0f,  65534.0f, "%d mAh" },
    [BQCFG_P_CELL_GAIN]    = { BQCFG_P_CELL_GAIN,    BQCAT_ADV,  lang_bq_cell_gain,    0, 1.0f,       0.0f,  32767.0f, "%d"    },
    [BQCFG_P_PACK_GAIN]    = { BQCFG_P_PACK_GAIN,    BQCAT_ADV,  lang_bq_pack_gain,    0, 1.0f,       0.0f,  65535.0f, "%d"    },
    /* 一次性校准：填实测值，写入时 bq_config 自动算增益 */
    [BQCFG_P_CAL_CURRENT]  = { BQCFG_P_CAL_CURRENT,  BQCAT_CAL,  lang_bq_cal_current,  0, 1.0f, -3276700.0f, 3276700.0f, "%d mA" },
    [BQCFG_P_CAL_CELLV]    = { BQCFG_P_CAL_CELLV,    BQCAT_CAL,  lang_bq_cal_cellv,    0, 1.0f,    1000.0f,   5500.0f,  "%d mV" },
    [BQCFG_P_CAL_PACKV]    = { BQCFG_P_CAL_PACKV,    BQCAT_CAL,  lang_bq_cal_packv,    0, 1.0f,   1000.0f,  30000.0f,  "%d mV" },
    /* 短路：UI 按当前 RSNS/SCDDx2 表换算显示 mV/us */
    [BQCFG_P_SCD1_MV]      = { BQCFG_P_SCD1_MV,      BQCAT_SC,   lang_bq_scd1_mv,      1, 11.1f,     20.0f,    210.0f, "%.1f mV" },
    [BQCFG_P_SCD1_US]      = { BQCFG_P_SCD1_US,      BQCAT_SC,   lang_bq_scd1_dly,     0, 61.0f,      0.0f,   1830.0f, "%d us"  },
    [BQCFG_P_SCD2_MV]      = { BQCFG_P_SCD2_MV,      BQCAT_SC,   lang_bq_scd2_mv,      1, 11.1f,     20.0f,    210.0f, "%.1f mV" },
    [BQCFG_P_SCD2_US]      = { BQCFG_P_SCD2_US,      BQCAT_SC,   lang_bq_scd2_dly,     0, 31.0f,      0.0f,   1830.0f, "%d us"  },
    [BQCFG_P_SCC_MV]       = { BQCFG_P_SCC_MV,       BQCAT_SC,   lang_bq_scc_mv,       1, 11.1f,     20.0f,    210.0f, "%.1f mV" },
    [BQCFG_P_SCC_US]       = { BQCFG_P_SCC_US,       BQCAT_SC,   lang_bq_scc_dly,      0, 61.0f,      0.0f,    915.0f, "%d us"  },
    [BQCFG_P_SCD_REC]      = { BQCFG_P_SCD_REC,      BQCAT_SC,   lang_bq_scd_rec,      0, 1.0f,       0.0f,    255.0f, "%d s"   },
    /* 均衡 */
    [BQCFG_P_BAL_CFG]      = { BQCFG_P_BAL_CFG,      BQCAT_BAL,  lang_bq_bal_cfg,      0, 1.0f,       0.0f,    255.0f, "0x%02X" },
    [BQCFG_P_BAL_DELTA]    = { BQCFG_P_BAL_DELTA,    BQCAT_BAL,  lang_bq_bal_delta,    0, 1.0f,       0.0f,    255.0f, "%d mV"  },
    [BQCFG_P_BAL_INTV]     = { BQCFG_P_BAL_INTV,     BQCAT_BAL,  lang_bq_bal_intv,     0, 60.0f,      0.0f, 1000000.0f, "%d s" },
    [BQCFG_P_BAL_RSOC]     = { BQCFG_P_BAL_RSOC,     BQCAT_BAL,  lang_bq_bal_rsoc,     0, 1.0f,       0.0f,    100.0f, "%d %%"  },
    [BQCFG_P_BAL_T1]       = { BQCFG_P_BAL_T1,       BQCAT_BAL,  lang_bq_bal_t1,       0, 1.0f,       0.0f,  65535.0f, "%d"     },
    [BQCFG_P_BAL_T26]      = { BQCFG_P_BAL_T26,      BQCAT_BAL,  lang_bq_bal_t26,      0, 1.0f,       0.0f,  65535.0f, "%d"     },
    [BQCFG_P_BAL_T7]       = { BQCFG_P_BAL_T7,       BQCAT_BAL,  lang_bq_bal_t7,       0, 1.0f,       0.0f,  65535.0f, "%d"     },
    [BQCFG_P_BAL_SLPT]     = { BQCFG_P_BAL_SLPT,     BQCAT_BAL,  lang_bq_bal_slpt,     0, 1.0f,       0.0f,  65520.0f, "%d h"  },
    /* 高级：充电抑制 T3 阈值 + TS2 传感器来源 */
    [BQCFG_P_T3_TEMP]      = { BQCFG_P_T3_TEMP,      BQCAT_ADV,  lang_bq_t3_temp,      1, 0.5f,    -40.0f,    120.0f, "%.1f C" },
    [BQCFG_P_TS2_MODE]     = { BQCFG_P_TS2_MODE,     BQCAT_ADV,  lang_bq_ts2_mode,     0, 1.0f,       0.0f,      1.0f, "%d"     },
    /* CHGC/PCHGC：充电请求差值过流保护(TRM 19.10.23/24) */
    [BQCFG_P_CHGC_THR]     = { BQCFG_P_CHGC_THR,     BQCAT_OC,   lang_bq_chgc_thr,     0, 100.0f,     0.0f,  65534.0f, "%d mA" },
    [BQCFG_P_CHGC_DLY]     = { BQCFG_P_CHGC_DLY,     BQCAT_OC,   lang_bq_chgc_dly,     0, 1.0f,       0.0f,    255.0f, "%d s"  },
    [BQCFG_P_CHGC_REC]     = { BQCFG_P_CHGC_REC,     BQCAT_OC,   lang_bq_chgc_rec,     0, 100.0f, -65534.0f,  65534.0f, "%d mA" },
    [BQCFG_P_CHGC_RD]      = { BQCFG_P_CHGC_RD,      BQCAT_OC,   lang_bq_chgc_rd,      0, 1.0f,       0.0f,    255.0f, "%d s"  },
    [BQCFG_P_PCHGC_THR]    = { BQCFG_P_PCHGC_THR,    BQCAT_OC,   lang_bq_pchgc_thr,    0, 100.0f,     0.0f,  65534.0f, "%d mA" },
    [BQCFG_P_PCHGC_DLY]    = { BQCFG_P_PCHGC_DLY,    BQCAT_OC,   lang_bq_pchgc_dly,    0, 1.0f,       0.0f,    255.0f, "%d s"  },
    [BQCFG_P_PCHGC_REC]    = { BQCFG_P_PCHGC_REC,    BQCAT_OC,   lang_bq_pchgc_rec,    0, 100.0f, -65534.0f,  65534.0f, "%d mA" },
    [BQCFG_P_PCHGC_RD]     = { BQCFG_P_PCHGC_RD,     BQCAT_OC,   lang_bq_pchgc_rd,     0, 1.0f,       0.0f,    255.0f, "%d s"  },
    /* 充电请求电流：一行写全部 9 个档位地址(3 区 x L/M/H)，读回最小值 */
    [BQCFG_P_REQ_ALL]      = { BQCFG_P_REQ_ALL,      BQCAT_ADV,  lang_bq_req_all,      0, 100.0f,     0.0f,  65534.0f, "%d mA" },
    [BQCFG_P_REQ_PRE]      = { BQCFG_P_REQ_PRE,      BQCAT_ADV,  lang_bq_req_pre,      0, 100.0f,     0.0f,  65534.0f, "%d mA" },
};

/* 分类名 + 图标 */
static const char * (* const s_cat_fn[BQCAT_NUM])(void) = {
    lang_bqcat_cap, lang_bqcat_oc, lang_bqcat_ov,
    lang_bqcat_ot,  lang_bqcat_misc, lang_bqcat_adv, lang_bqcat_cal,
    lang_bqcat_sc, lang_bqcat_bal
};
/* 自定义卡片图标(ALPHA_8位图, recolor到主题色, 见bq_cat_icons.c) */
LV_IMG_DECLARE(bqicon_cap);
LV_IMG_DECLARE(bqicon_oc);
LV_IMG_DECLARE(bqicon_ov);
LV_IMG_DECLARE(bqicon_ot);
LV_IMG_DECLARE(bqicon_misc);
LV_IMG_DECLARE(bqicon_adv);
LV_IMG_DECLARE(bqicon_cal);
LV_IMG_DECLARE(bqicon_sc);
LV_IMG_DECLARE(bqicon_bal);
LV_IMG_DECLARE(bqicon_wiz);
static const lv_img_dsc_t * const s_cat_icons[BQCAT_NUM] = {
    &bqicon_cap, &bqicon_oc, &bqicon_ov,
    &bqicon_ot,  &bqicon_misc, &bqicon_adv, &bqicon_cal,
    &bqicon_sc, &bqicon_bal
};
/* 卡片显示顺序 3x3 按类型分组：
 * 第0行=电压/电流/温度保护，第1行=短路+校准+均衡，第2行=数据参数 */
static const uint8_t s_cat_order[BQCAT_NUM] = {
    BQCAT_OV,  BQCAT_OC,  BQCAT_OT,
    BQCAT_SC,  BQCAT_CAL, BQCAT_BAL,
    BQCAT_CAP, BQCAT_MISC, BQCAT_ADV
};
/* UI 句柄 */
static lv_timer_t * s_timer = NULL;
static lv_obj_t * s_cat_screen = NULL;    /* 分类首页 */
static lv_obj_t * s_list_screen = NULL;   /* 参数子页 */
static lv_obj_t * s_title = NULL;         /* 子页标题 */
static lv_obj_t * s_list = NULL;          /* 行容器 */
static lv_obj_t * s_cat_status = NULL;    /* 状态标签(首页) */
static lv_obj_t * s_list_status = NULL;   /* 状态标签(子页) */
static lv_obj_t * s_bqconn_row = NULL;    /* "BQ连接"开关行(其他设置子页,参数行之后) */
static lv_obj_t * s_bqconn_name = NULL;   /* 行标签 */
static lv_obj_t * s_bqconn_sw = NULL;     /* 开关控件 */
static lv_obj_t * s_cat_lbls[BQCAT_NUM];  /* 卡片文字标签 */
static bq_row_ui_t s_rows_ui[BQ_SLOT_MAX];
static uint8_t s_slot_param[BQ_SLOT_MAX]; /* 可见槽位 -> param id */
static uint8_t s_slot_cnt = 0;
static uint8_t s_active_cat = BQCAT_NUM;  /* 还没选分类 */
static lv_obj_t * s_rst_btn = NULL;    /* BQ复位按钮(首页右上) */
static lv_obj_t * s_rst_lbl = NULL;
static lv_obj_t * s_msgbox = NULL;     /* 复位确认框(lv_msgbox顶层) */
static lv_obj_t * s_bc_panel = NULL;   /* BAL_CFG位编辑面板(跟着所在行走) */
static lv_obj_t * s_bc_btn[8];         /* 位切换按钮,下标=位号 */
static lv_obj_t * s_pw_dlg = NULL;    /* 密码输入对话框 */
static lv_obj_t * s_pw_disp = NULL;   /* 打码显示 */
static char s_pw_buf[9];              /* 输入的数字(屏上打码) */


/* 编辑缓存(按 param id 索引，READY 后有效) */
static int32_t s_edit_i[BQCFG_P_NUM];
static float   s_edit_f[BQCFG_P_NUM];
static uint8_t s_loaded = 0;
static uint8_t s_last_req = 0;            /* 最近写入的槽位(刷新用) */

/* 受 scale 影响的参数动态限幅：寄存器 ±32767 x 当前系数 */
static float row_lim_min(uint8_t p)
{
    int32_t sc = s_edit_i[BQCFG_P_SCALE];
    if(sc < 1) sc = 1;
    if(p == BQCFG_P_OCD1 || p == BQCFG_P_OCD2)
    {
        float v = -32767.0f * (float)sc;
        if(s_rows[p].min < v) return v;
    }
    return s_rows[p].min;
}

static float row_lim_max(uint8_t p)
{
    int32_t sc = s_edit_i[BQCFG_P_SCALE];
    if(sc < 1) sc = 1;
    /* 经 cap_to_reg/oc_thr_to_reg 写入的参数都落在 I2 寄存器(上限32767)存 实际值/scale，
     * UI 输入上限 = 32767 x 系数，手动设的 scale 不会被悄悄覆盖 */
    if(p == BQCFG_P_DESIGN_CAP || p == BQCFG_P_DESIGN_CWH || p == BQCFG_P_QMAX ||
       p == BQCFG_P_OCC1 || p == BQCFG_P_OCC2 ||
       p == BQCFG_P_OC_THR ||
       p == BQCFG_P_CHGC_THR || p == BQCFG_P_CHGC_REC ||
       p == BQCFG_P_PCHGC_THR || p == BQCFG_P_PCHGC_REC ||
       p == BQCFG_P_REQ_ALL || p == BQCFG_P_REQ_LOW ||
       p == BQCFG_P_REQ_MED || p == BQCFG_P_REQ_HIGH || p == BQCFG_P_REQ_PRE)
    {
        float v = 32767.0f * (float)sc;
        if(s_rows[p].max > v) return v;
    }
    return s_rows[p].max;
}

/* 刷一个可见槽位的值 */
static void row_value_refresh(uint8_t slot)
{
    char buf[24];
    uint8_t p;
    if(slot >= s_slot_cnt || s_rows_ui[slot].val == NULL) return;
    p = s_slot_param[slot];
    if(!s_loaded) { lv_label_set_text(s_rows_ui[slot].val, "--"); return; }
    if(s_rows[p].is_float) snprintf(buf, sizeof(buf), s_rows[p].fmt, s_edit_f[p]);
    else                   snprintf(buf, sizeof(buf), s_rows[p].fmt, (int)s_edit_i[p]);
    lv_label_set_text(s_rows_ui[slot].val, buf);
}

/* bq_config 参数全部装进编辑缓存 */
static void load_caches(void)
{
    s_edit_i[BQCFG_P_DESIGN_CAP]   = (int32_t)bq_config_get_design_cap();
    s_edit_i[BQCFG_P_DESIGN_CWH]   = (int32_t)bq_config_get_design_cwh();
    s_edit_i[BQCFG_P_DESIGN_VOLT]  = (int32_t)bq_config_get_design_volt();
    s_edit_i[BQCFG_P_QMAX]         = (int32_t)bq_config_get_qmax();
    s_edit_i[BQCFG_P_COV]          = (int32_t)bq_config_get_cov_mv(0);
    s_edit_i[BQCFG_P_COV_DLY]      = (int32_t)bq_config_get_cov_dly();
    s_edit_i[BQCFG_P_COV_REC]      = (int32_t)bq_config_get_cov_rec();
    s_edit_i[BQCFG_P_CUV]          = (int32_t)bq_config_get_cuv_mv();
    s_edit_i[BQCFG_P_CUV_DLY]      = (int32_t)bq_config_get_cuv_dly();
    s_edit_i[BQCFG_P_CUV_REC]      = (int32_t)bq_config_get_cuv_rec();
    s_edit_i[BQCFG_P_OC_THR]       = bq_config_get_oc_thr();
    s_edit_f[BQCFG_P_CC_GAIN]      = bq_config_get_cc_gain();
    s_edit_f[BQCFG_P_CAP_GAIN]     = bq_config_get_cap_gain();
    s_edit_i[BQCFG_P_CC_OFFSET]    = bq_config_get_cc_offset();
    s_edit_i[BQCFG_P_BOARD_OFFSET] = bq_config_get_board_offset();
    s_edit_i[BQCFG_P_CELL_GAIN]    = bq_config_get_cell_gain();
    s_edit_i[BQCFG_P_PACK_GAIN]    = bq_config_get_pack_gain();
    s_edit_i[BQCFG_P_SCALE]        = (int32_t)bq_config_get_scale();
    s_edit_i[BQCFG_P_OCC1]         = bq_config_get_occ1();
    s_edit_i[BQCFG_P_OCC1_DLY]     = (int32_t)bq_config_get_occ1_dly();
    s_edit_i[BQCFG_P_OCC2]         = bq_config_get_occ2();
    s_edit_i[BQCFG_P_OCC2_DLY]     = (int32_t)bq_config_get_occ2_dly();
    s_edit_i[BQCFG_P_OCD1]         = bq_config_get_ocd1();
    s_edit_i[BQCFG_P_OCD1_DLY]     = (int32_t)bq_config_get_ocd1_dly();
    s_edit_i[BQCFG_P_OCD2]         = bq_config_get_ocd2();
    s_edit_i[BQCFG_P_OCD2_DLY]     = (int32_t)bq_config_get_ocd2_dly();
    s_edit_f[BQCFG_P_OTC]          = bq_config_get_otc();
    s_edit_i[BQCFG_P_OTC_DLY]      = (int32_t)bq_config_get_otc_dly();
    s_edit_f[BQCFG_P_OTC_REC]      = bq_config_get_otc_rec();
    s_edit_f[BQCFG_P_OTD]          = bq_config_get_otd();
    s_edit_i[BQCFG_P_OTD_DLY]      = (int32_t)bq_config_get_otd_dly();
    s_edit_f[BQCFG_P_OTD_REC]      = bq_config_get_otd_rec();
    s_edit_f[BQCFG_P_OTF]          = bq_config_get_otf();
    s_edit_i[BQCFG_P_OTF_DLY]      = (int32_t)bq_config_get_otf_dly();
    s_edit_f[BQCFG_P_OTF_REC]      = bq_config_get_otf_rec();

    s_edit_f[BQCFG_P_SCD1_MV]   = bq_config_get_scd1_mv();
    s_edit_i[BQCFG_P_SCD1_US]   = (int32_t)bq_config_get_scd1_us();
    s_edit_f[BQCFG_P_SCD2_MV]   = bq_config_get_scd2_mv();
    s_edit_i[BQCFG_P_SCD2_US]   = (int32_t)bq_config_get_scd2_us();
    s_edit_f[BQCFG_P_SCC_MV]    = bq_config_get_scc_mv();
    s_edit_i[BQCFG_P_SCC_US]    = (int32_t)bq_config_get_scc_us();
    s_edit_i[BQCFG_P_SCD_REC]   = (int32_t)bq_config_get_scd_rec();
    s_edit_i[BQCFG_P_BAL_CFG]   = (int32_t)bq_config_get_bal_cfg();
    s_edit_i[BQCFG_P_BAL_DELTA] = (int32_t)bq_config_get_bal_delta();
    s_edit_i[BQCFG_P_BAL_INTV]  = (int32_t)bq_config_get_bal_intv();
    s_edit_i[BQCFG_P_BAL_RSOC]  = (int32_t)bq_config_get_bal_rsoc();
    s_edit_i[BQCFG_P_BAL_T1]    = (int32_t)bq_config_get_bal_t1();
    s_edit_i[BQCFG_P_BAL_T26]   = (int32_t)bq_config_get_bal_t26();
    s_edit_i[BQCFG_P_BAL_T7]    = (int32_t)bq_config_get_bal_t7();
    s_edit_i[BQCFG_P_BAL_SLPT]  = (int32_t)bq_config_get_bal_slpt();
    s_edit_f[BQCFG_P_T3_TEMP]   = bq_config_get_t3_temp();
    s_edit_i[BQCFG_P_TS2_MODE]  = (int32_t)bq_config_get_ts2_mode();
    s_edit_i[BQCFG_P_CELL_CNT]  = (int32_t)bq_config_get_cell_cnt();
    s_edit_i[BQCFG_P_TERM_VOLT] = bq_config_get_term_volt();
    s_edit_i[BQCFG_P_CHG_VOLT]  = bq_config_get_chg_volt();
    s_edit_i[BQCFG_P_CHGC_THR]    = bq_config_get_chgc_thr();
    s_edit_i[BQCFG_P_CHGC_DLY]    = (int32_t)bq_config_get_chgc_dly();
    s_edit_i[BQCFG_P_CHGC_REC]    = bq_config_get_chgc_rec();
    s_edit_i[BQCFG_P_CHGC_RD]     = (int32_t)bq_config_get_chgc_rd();
    s_edit_i[BQCFG_P_PCHGC_THR]   = bq_config_get_pchgc_thr();
    s_edit_i[BQCFG_P_PCHGC_DLY]   = (int32_t)bq_config_get_pchgc_dly();
    s_edit_i[BQCFG_P_PCHGC_REC]   = bq_config_get_pchgc_rec();
    s_edit_i[BQCFG_P_PCHGC_RD]    = (int32_t)bq_config_get_pchgc_rd();
    s_edit_i[BQCFG_P_REQ_ALL]     = bq_config_get_req_all();
    s_edit_i[BQCFG_P_REQ_PRE]     = bq_config_get_req_pre();
    s_loaded = 1;
    for(uint8_t k = 0; k < s_slot_cnt; k++) row_value_refresh(k);
}

/* 作废缓存：下次真 READY 重新加载前行全部显 -- */
static void caches_invalidate(void)
{
    s_loaded = 0;
    for(uint8_t k = 0; k < s_slot_cnt; k++) row_value_refresh(k);
}

/* 行按钮使能开关 */
static void set_ui_enable(uint8_t en)
{
    for(uint8_t k = 0; k < BQ_SLOT_MAX; k++)
    {
        lv_obj_t * objs[3];
        objs[0] = s_rows_ui[k].minus;
        objs[1] = s_rows_ui[k].plus;
        objs[2] = s_rows_ui[k].wr;
        for(uint8_t j = 0; j < 3; j++)
        {
            if(objs[j] == NULL) continue;
            if(en) lv_obj_clear_state(objs[j], LV_STATE_DISABLED);
            else   lv_obj_add_state(objs[j], LV_STATE_DISABLED);
        }
    }
}

/* 刷两个屏的状态标签 */
static void status_refresh(void)
{
    const char * txt;
    uint32_t color;
    switch(bq_config_get_status())
    {
    case BQCFG_ST_READY:       txt = lang_bq_unlocked();    color = GREEN; break;
    case BQCFG_ST_WR_OK:       txt = lang_bq_wr_ok();       color = GREEN; break;
    case BQCFG_ST_WRITING:     txt = lang_bq_writing();     color = AMBER; break;
    case BQCFG_ST_WR_FAIL:     txt = lang_bq_wr_fail();     color = DANGER; break;
    case BQCFG_ST_UNLOCK_FAIL: txt = lang_bq_unlock_fail(); color = DANGER; break;
    case BQCFG_ST_OFFLINE:     txt = lang_bq_offline();     color = DANGER; break;
    case BQCFG_ST_UNLOCKING:   txt = lang_bq_unlocking();   color = SUB; break;
    default:                   txt = lang_bq_locked();      color = SUB; break; /* IDLE:已上锁 */
    }
    if(s_cat_status != NULL)
    {
        lv_label_set_text(s_cat_status, txt);
        lv_obj_set_style_text_color(s_cat_status, sol(color), 0);
    }
    if(s_list_status != NULL)
    {
        lv_label_set_text(s_list_status, txt);
        lv_obj_set_style_text_color(s_list_status, sol(color), 0);
    }
    /* 动作按钮：锁定显解锁(绿)，解锁显复位(红)，忙时禁用；BAL_CFG 位钮只在未上锁时可用 */
    {
        bqcfg_status_t st = bq_config_get_status();
        uint8_t en = (st == BQCFG_ST_READY || st == BQCFG_ST_WR_OK || st == BQCFG_ST_WR_FAIL);
        if(s_rst_btn != NULL)
        {
            lv_obj_set_style_bg_color(s_rst_btn, sol(en?WARN:ACTION), 0);
            if(st == BQCFG_ST_UNLOCKING || st == BQCFG_ST_WRITING)
                lv_obj_add_state(s_rst_btn, LV_STATE_DISABLED);
            else
                lv_obj_clear_state(s_rst_btn, LV_STATE_DISABLED);
        }
        if(s_rst_lbl != NULL) lv_label_set_text(s_rst_lbl, en ? lang_bq_reset() : lang_bq_unlock());
        for(uint8_t b = 0; b < 6; b++)
        {
            if(s_bc_btn[b] == NULL) continue;
            if(en) lv_obj_clear_state(s_bc_btn[b], LV_STATE_DISABLED);
            else   lv_obj_add_state(s_bc_btn[b], LV_STATE_DISABLED);
        }
    }
}

/* 切语言后刷所有文字 */
static void texts_refresh(void)
{
    if(s_title != NULL)
        lv_label_set_text(s_title, (s_active_cat < BQCAT_NUM) ? s_cat_fn[s_active_cat]() : lang_bq_setting());
    for(uint8_t i = 0; i < BQCAT_NUM; i++)
    {
        if(s_cat_lbls[i] != NULL) lv_label_set_text(s_cat_lbls[i], s_cat_fn[i]());
    }
    for(uint8_t k = 0; k < s_slot_cnt; k++)
    {
        uint8_t p = s_slot_param[k];
        if(s_rows_ui[k].name != NULL) lv_label_set_text(s_rows_ui[k].name, s_rows[p].name_fn());
        if(s_rows_ui[k].wr != NULL)
        {
            lv_obj_t * lbl = lv_obj_get_child(s_rows_ui[k].wr, 0);
            if(lbl != NULL) lv_label_set_text(lbl, lang_bq_write());
        }
    }
    if(s_bqconn_name != NULL) lv_label_set_text(s_bqconn_name, lang_bq_connect());
    if(s_msgbox != NULL) { lv_msgbox_close(s_msgbox); s_msgbox = NULL; }
    status_refresh();
}

/* +/- 处理：单击 1 步；长按先 x10 再 x50（默认 100ms 重复间隔：约 1.4s 细调阶段后每步 0.5 单位，
 * 1.6V 满程约 4s 走完，替代旧版 x1000 一路飞掉） */
static void row_step(int8_t dir, uint8_t slot, lv_event_code_t code)
{
    static uint32_t last_rep = 0;
    static uint8_t  rep_cnt = 0;
    float mult;
    if(code == LV_EVENT_LONG_PRESSED_REPEAT)
    {
        uint32_t now = lv_tick_get();
        if((now - last_rep) > 500U) rep_cnt = 0;   /* 新一轮按压 */
        last_rep = now;
        rep_cnt++;
        mult = (rep_cnt < 10) ? 10.0f : 50.0f;
    }
    else
    {
        rep_cnt = 0;
        mult = 1.0f;
    }
    if(slot >= s_slot_cnt) return;
    uint8_t p = s_slot_param[slot];
    if(!s_loaded) return;
    if(s_rows[p].is_float)
    {
        s_edit_f[p] += dir * s_rows[p].step * mult;
        if(s_edit_f[p] < row_lim_min(p)) s_edit_f[p] = row_lim_min(p);
        if(s_edit_f[p] > row_lim_max(p)) s_edit_f[p] = row_lim_max(p);
    }
    else
    {
        s_edit_i[p] += (int32_t)((float)dir * s_rows[p].step * mult);
        if(s_edit_i[p] < (int32_t)row_lim_min(p)) s_edit_i[p] = (int32_t)row_lim_min(p);
        if(s_edit_i[p] > (int32_t)row_lim_max(p)) s_edit_i[p] = (int32_t)row_lim_max(p);
    }
    row_value_refresh(slot);
}

static void minus_cb(lv_event_t * e)
{
    row_step(-1, (uint8_t)(intptr_t)lv_event_get_user_data(e), lv_event_get_code(e));
}

static void plus_cb(lv_event_t * e)
{
    row_step(+1, (uint8_t)(intptr_t)lv_event_get_user_data(e), lv_event_get_code(e));
}

/* 写入按钮：请求异步写+校验 */
/* "BQ连接"开关回调：存进 sys_config 并请求 task_i2c_hw2 立即执行
 * ON  -> g_bq_detect_req=1：马上跑 bq40z80_detect()（探测上线）
 * OFF -> g_bq_detect_req=2：强制离线，I2C2 上完全不碰 BQ（总线全给 SW6306） */
static void bqconn_sw_cb(lv_event_t * e)
{
    lv_obj_t * sw = lv_event_get_target(e);
    uint8_t on = (lv_obj_has_state(sw, LV_STATE_CHECKED)) ? 1U : 0U;
    if(g_sys_config.bq_connected == on) return;
    g_sys_config.bq_connected = on;
    sys_config_save();                       /* flash 异步写(system_aux 处理) */
    g_bq_detect_req = on ? 1U : 2U;
}

static void wr_btn_cb(lv_event_t * e)
{
    uint8_t slot = (uint8_t)(intptr_t)lv_event_get_user_data(e);
    if(slot >= s_slot_cnt) return;
    uint8_t p = s_slot_param[slot];
    if(!s_loaded) return;
    float v = s_rows[p].is_float ? s_edit_f[p] : (float)s_edit_i[p];
    if(bq_config_request_write(p, v) == 0) s_last_req = slot;
}

/* 子页返回 -> 分类首页（会话保持） */
static void list_back_cb(lv_event_t * e)
{
    (void)e;
    if(s_cat_screen != NULL) lv_scr_load_anim(s_cat_screen, LV_SCR_LOAD_ANIM_NONE, 0, 0, false);
}

/* 首页返回 -> BQ 重新上锁 + 销毁 UI + 回设置菜单 */
static void cat_back_cb(lv_event_t * e)
{
    (void)e;
    bq_config_request_close();
    bq_config_ui_close();
}

/* BAL_CFG 位编辑（仿 BQ 工具，一位一个钮） */
/* bit0 CB | bit1 CBM | bit2 CBR | bit3 CEW | bit4 REW | bit5 CBS | bit6/7 保留 */
static void bc_bits_refresh(void)
{
    uint32_t v = ((uint32_t)s_edit_i[BQCFG_P_BAL_CFG]) & 0xFFU;
    for(uint8_t b = 0; b < 6; b++)
    {
        if(s_bc_btn[b] == NULL) continue;
        lv_obj_set_style_bg_color(s_bc_btn[b], sol(((v >> b)&1U)?WARN:ACTION), 0);
    }
}

static void bc_bit_cb(lv_event_t * e)
{
    uint8_t b = (uint8_t)(intptr_t)lv_event_get_user_data(e);
    uint8_t st = bq_config_get_status();
    if(b >= 6 || !s_loaded) return;
    if(st != BQCFG_ST_READY && st != BQCFG_ST_WR_OK && st != BQCFG_ST_WR_FAIL) return;
    s_edit_i[BQCFG_P_BAL_CFG] ^= (int32_t)(1U << b);
    bc_bits_refresh();
}

/* 把位编辑面板搬进 BAL_CFG 行(或藏掉)，行控件跟着调整 */
static void bc_panel_place(uint8_t slot_cnt)
{
    uint8_t found = 0xFF;
    for(uint8_t k = 0; k < slot_cnt; k++)
        if(s_slot_param[k] == BQCFG_P_BAL_CFG) { found = k; break; }
    for(uint8_t k = 0; k < BQ_SLOT_MAX; k++)
    {
        if(s_rows_ui[k].row == NULL) continue;
        uint8_t is_bc = (k == found);
        lv_obj_t * nm = s_rows_ui[k].name;
        if(nm != NULL) { if(is_bc) lv_obj_align(nm, LV_ALIGN_TOP_LEFT, 8, 4); else lv_obj_align(nm, LV_ALIGN_LEFT_MID, 8, 0); }
        lv_obj_t * m = s_rows_ui[k].minus;
        lv_obj_t * v = s_rows_ui[k].val;
        lv_obj_t * p = s_rows_ui[k].plus;
        lv_obj_t * w = s_rows_ui[k].wr;
        if(m != NULL) { if(is_bc) lv_obj_add_flag(m, LV_OBJ_FLAG_HIDDEN); else lv_obj_clear_flag(m, LV_OBJ_FLAG_HIDDEN); }
        if(v != NULL) { if(is_bc) lv_obj_add_flag(v, LV_OBJ_FLAG_HIDDEN); else lv_obj_clear_flag(v, LV_OBJ_FLAG_HIDDEN); }
        if(p != NULL) { if(is_bc) lv_obj_add_flag(p, LV_OBJ_FLAG_HIDDEN); else lv_obj_clear_flag(p, LV_OBJ_FLAG_HIDDEN); }
        if(w != NULL)
        {
            if(is_bc) { lv_obj_set_size(w, 66, 32); lv_obj_align(w, LV_ALIGN_TOP_RIGHT, -4, 4); }
            else      { lv_obj_set_size(w, 90, 32); lv_obj_align(w, LV_ALIGN_LEFT_MID, 370, 0); }
        }
    }
    if(s_bc_panel != NULL)
    {
        if(found != 0xFF && s_rows_ui[found].row != NULL)
        {
            lv_obj_set_parent(s_bc_panel, s_rows_ui[found].row);
            lv_obj_clear_flag(s_bc_panel, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_pos(s_bc_panel, 8, 32);   /* 80px BAL_CFG 卡的第二行 */
            bc_bits_refresh();
        }
        else
        {
            lv_obj_add_flag(s_bc_panel, LV_OBJ_FLAG_HIDDEN);
            if(s_list_screen != NULL) lv_obj_set_parent(s_bc_panel, s_list_screen);
        }
    }
}

/* 进分类：该分类的行填进槽位，切到子页 */
static void enter_category(uint8_t cat)
{
    uint8_t p, k;
    if(s_list_screen == NULL) return;
    s_active_cat = cat;
    s_slot_cnt = 0;
    for(p = 0; p < BQCFG_P_NUM && s_slot_cnt < BQ_SLOT_MAX; p++)
    {
        if(s_rows[p].cat != cat) continue;
        if(s_rows[p].name_fn == NULL) continue;   /* 无 UI 行的参数 */
        s_slot_param[s_slot_cnt++] = p;
    }
    uint16_t yextra = 0;
    for(k = 0; k < BQ_SLOT_MAX; k++)
    {
        if(s_rows_ui[k].row == NULL) continue;
        if(k < s_slot_cnt)
        {
            uint8_t tall = (s_slot_param[k] == BQCFG_P_BAL_CFG);
            lv_obj_clear_flag(s_rows_ui[k].row, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_size(s_rows_ui[k].row, 468, (lv_coord_t)(tall ? 80 : 40));
            lv_obj_set_pos(s_rows_ui[k].row, 6, (lv_coord_t)(k * 41 + yextra));
            lv_label_set_text(s_rows_ui[k].name, s_rows[s_slot_param[k]].name_fn());
            row_value_refresh(k);
            if(tall) yextra += 41;   /* BAL_CFG 卡占两行行距 */
        }
        else
        {
            lv_obj_add_flag(s_rows_ui[k].row, LV_OBJ_FLAG_HIDDEN);
        }
    }
    bc_panel_place(s_slot_cnt);
    /* "BQ连接"开关行：只在其他设置(BQCAT_MISC)子页显示，排在参数行后 */
    if(s_bqconn_row != NULL)
    {
        if(cat == BQCAT_MISC)
        {
            uint8_t kpos = (s_slot_cnt < BQ_SLOT_MAX) ? s_slot_cnt : (uint8_t)(BQ_SLOT_MAX - 1);
            lv_obj_clear_flag(s_bqconn_row, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_pos(s_bqconn_row, 6, (lv_coord_t)(kpos * 41 + yextra));
            if(g_sys_config.bq_connected) lv_obj_add_state(s_bqconn_sw, LV_STATE_CHECKED);
            else                          lv_obj_clear_state(s_bqconn_sw, LV_STATE_CHECKED);
        }
        else
        {
            lv_obj_add_flag(s_bqconn_row, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if(s_title != NULL) lv_label_set_text(s_title, s_cat_fn[cat]());
    lv_obj_scroll_to_y(s_list, 0, LV_ANIM_OFF);
    lv_scr_load_anim(s_list_screen, LV_SCR_LOAD_ANIM_NONE, 0, 0, false);
    if(cat == BQCAT_CAL) bq_config_request_live_read(); /* 预读 BQ 实测值 */
}

/* 点卡片进分类 */
static void cat_card_cb(lv_event_t * e)
{
    enter_category((uint8_t)(intptr_t)lv_event_get_user_data(e));
}

/* 向导退出: 重新载入设置主页(会话保持) */
void bq_config_ui_cat_reload(void)
{
    if(s_cat_screen != NULL)
    {
        texts_refresh();
        lv_scr_load_anim(s_cat_screen, LV_SCR_LOAD_ANIM_NONE, 0, 0, false);
    }
    else
    {
        bq_config_ui_open();
    }
}

/* 200ms 定时：语言切换/状态变化/写结果/自动重试 */
static void ui_timer_cb(lv_timer_t * t)
{
    (void)t;
    static bqcfg_status_t last_st = BQCFG_ST_IDLE;
    static uint8_t last_open_seq = 0U;
    static uint8_t last_seq = 0;
    static language_t last_lang = LANG_ZH;

    language_t lg = language_get();
    if(lg != last_lang) { last_lang = lg; texts_refresh(); }

    bqcfg_status_t st = bq_config_get_status();
    if(st != last_st)
    {
        last_st = st;
        status_refresh();
        if(st == BQCFG_ST_READY) load_caches();
        else if(st != BQCFG_ST_WRITING && st != BQCFG_ST_UNLOCKING) caches_invalidate();   /* 含复位后的 IDLE */
        set_ui_enable(st == BQCFG_ST_READY || st == BQCFG_ST_WR_OK || st == BQCFG_ST_WR_FAIL);
    }
    if(bq_config_get_open_seq() != last_open_seq)
    {
        last_open_seq = bq_config_get_open_seq();
        load_caches();   /* 进页探测重读了参数：刷行 */
    }
    if(bq_config_get_wr_seq() != last_seq)
    {
        last_seq = bq_config_get_wr_seq();
        row_value_refresh(s_last_req);   /* 写完成：刷该行 */
    }
    /* 校准页：BQ 实测值预装进编辑缓存 */
    {
        static uint8_t last_live = 0;
        if(bq_config_get_live_seq() != last_live)
        {
            last_live = bq_config_get_live_seq();
            if(s_active_cat == BQCAT_CAL)
            {
                s_edit_i[BQCFG_P_CAL_CURRENT] = bq_config_get_live_cur();
                s_edit_i[BQCFG_P_CAL_CELLV]   = bq_config_get_live_cell1();
                s_edit_i[BQCFG_P_CAL_PACKV]   = bq_config_get_live_pack();
                for(uint8_t k = 0; k < s_slot_cnt; k++) row_value_refresh(k);
            }
        }
    }
}

/* BQ 复位按钮（走 bq_config 状态机的 Device Reset） */
static void rst_execute(void)
{
    bq_config_request_reset();   /* Device Reset 后重新上锁，I2C 任务里跑 */
    bq_config_ui_close();   /* 立刻离开 BQ 页：免得掉电时残留对话框 */
}

static void rst_mbox_cb(lv_event_t * e)
{
    lv_obj_t * mb = lv_event_get_current_target(e);
    const char * txt = lv_msgbox_get_active_btn_text(mb);
    lv_msgbox_close_async(mb);
    s_msgbox = NULL;
    if(txt != NULL && strcmp(txt, lang_confirm()) == 0) rst_execute();
}

/* 前置声明：解锁按钮打开下面这个密码框 */
static void pw_btn_cb(lv_event_t * e);

static void rst_btn_cb(lv_event_t * e)
{
    (void)e;
    bqcfg_status_t st = bq_config_get_status();
    if(st == BQCFG_ST_READY || st == BQCFG_ST_WR_OK || st == BQCFG_ST_WR_FAIL)
    {
        /* 已解锁：Device Reset（开 FET -> 板电可能掉） */
        if(s_msgbox != NULL) return;
        if(bq40z80_charger_present())
        {
            rst_execute();   /* 充电器供电：直接复位 */
        }
        else
        {
            /* 电池供电：先确认（复位开 FET 会断板电） */
            static const char * btns[3];
            btns[0] = lang_confirm(); btns[1] = lang_cancel(); btns[2] = "";
            s_msgbox = lv_msgbox_create(NULL, lang_bq_reset_title(), lang_bq_reset_msg(), btns, false);
            lv_obj_set_style_text_font(s_msgbox, &lv_font_SourceHanSerifSC_Regular_20, 0);
            lv_obj_set_style_bg_color(s_msgbox, sol(PANEL), 0);
            lv_obj_set_style_text_color(s_msgbox,sol(INK),0);
            lv_obj_center(s_msgbox);
            lv_obj_add_event_cb(s_msgbox, rst_mbox_cb, LV_EVENT_VALUE_CHANGED, NULL);
        }
        return;
    }
    /* 锁定/离线/上次解锁失败：按钮打开密码框，不输数字直接确认就用存的密码解锁
     * (没存过则用出厂预置的那个) */
    if(st == BQCFG_ST_IDLE || st == BQCFG_ST_UNLOCK_FAIL || st == BQCFG_ST_OFFLINE)
    {
        pw_btn_cb(NULL);
    }
}

/* 解锁密码框（打码输入，不出现明文） */

static void pw_disp_refresh(void)
{
    if(s_pw_disp == NULL) return;
    if(s_pw_buf[0] == 0)
    {
        lv_label_set_text(s_pw_disp, "********");   /* 存的密码，打码显示 */
        lv_obj_set_style_text_color(s_pw_disp, sol(INK), 0);
    }
    else
    {
        char dots[9];
        uint8_t n = 0;
        while(s_pw_buf[n] != 0 && n < 8) { dots[n] = '*'; n++; }
        dots[n] = 0;
        lv_label_set_text(s_pw_disp, dots);
        lv_obj_set_style_text_color(s_pw_disp, sol(INK), 0);
    }
}

static void pw_dlg_close(void)
{
    if(s_pw_dlg != NULL) { lv_scr_load(s_cat_screen); lv_obj_del(s_pw_dlg); s_pw_dlg = NULL; }
    s_pw_disp = NULL;
    s_pw_buf[0] = 0;
}

static void pw_close_cb(lv_event_t * e)
{
    (void)e;
    pw_dlg_close();
}

static void pw_ok(void)
{
    if(s_pw_buf[0] != 0)
    {
        bq_config_set_password(s_pw_buf, (uint8_t)strlen(s_pw_buf));
    }
    pw_dlg_close();
    /* 用存下的密码马上试解锁 */
    bqcfg_status_t st = bq_config_get_status();
    if(st == BQCFG_ST_IDLE || st == BQCFG_ST_UNLOCK_FAIL || st == BQCFG_ST_OFFLINE)
    {
        bq_config_request_open();
    }
}

static void pw_kb_cb(lv_event_t * e)
{
    lv_obj_t * km = lv_event_get_current_target(e);
    const char * txt;
    uint8_t n = (uint8_t)strlen(s_pw_buf);
    txt = lv_btnmatrix_get_btn_text(km, lv_btnmatrix_get_selected_btn(km));
    if(txt == NULL) return;
    if(strcmp(txt, "OK") == 0)       { pw_ok(); }   /* 不输 = 用存的密码 */
    else if(strcmp(txt, "DEL") == 0) { if(n > 0) { s_pw_buf[n - 1] = 0; pw_disp_refresh(); } }
    else if(n < 8)                   { s_pw_buf[n] = txt[0]; s_pw_buf[n + 1] = 0; pw_disp_refresh(); }
}

static void pw_btn_cb(lv_event_t * e)
{
    lv_obj_t * panel, * title, * disp, * x, * xl, * km;
    static const char * kb_map[] = { "1", "2", "3", "\n", "4", "5", "6", "\n",
                                     "7", "8", "9", "\n", "DEL", "0", "OK", "" };
    (void)e;
    if(s_pw_dlg != NULL || s_cat_screen == NULL) return;
    s_pw_buf[0] = 0;

    panel = lv_obj_create(NULL);
    lv_obj_set_size(panel, 480, 320);
    lv_scr_load(panel);
    lv_obj_set_style_bg_color(panel, sol(PANEL), 0);
    lv_obj_set_style_bg_opa(panel, 255, 0);
    lv_obj_set_style_radius(panel, 12, 0);
    lv_obj_set_style_border_width(panel, 1, 0);
    lv_obj_set_style_border_color(panel, sol(LINE), 0);
    lv_obj_clear_flag(panel, LV_OBJ_FLAG_SCROLLABLE);
    s_pw_dlg = panel;

    title = lv_label_create(panel);
    lv_label_set_text(title, lang_bq_pw_input());
    lv_obj_set_style_text_font(title, &lv_font_SourceHanSerifSC_Regular_20, 0);
    lv_obj_set_style_text_color(title, sol(INK), 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 8);

    disp = lv_label_create(panel);
    s_pw_disp = disp;
    lv_obj_set_width(disp, 220);
    lv_obj_set_style_text_font(disp, &lv_font_SourceHanSerifSC_Regular_20, 0);
    lv_obj_set_style_text_align(disp, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(disp, LV_ALIGN_TOP_MID, 0, 40);
    pw_disp_refresh();

    x = lv_btn_create(panel);
    lv_obj_set_style_bg_color(x,sol(ACTION),0); lv_obj_set_style_shadow_width(x,0,0); lv_obj_set_style_pad_all(x,0,0);
    lv_obj_set_size(x, 34, 26);
    lv_obj_align(x, LV_ALIGN_TOP_RIGHT, -6, 4);
    lv_obj_set_style_bg_color(x, sol(WARN), 0);
    lv_obj_set_style_shadow_width(x, 0, 0);
    xl = lv_label_create(x);
    lv_label_set_text(xl, LV_SYMBOL_CLOSE);
    lv_obj_center(xl);
    lv_obj_add_event_cb(x, pw_close_cb, LV_EVENT_CLICKED, NULL);

    km = lv_btnmatrix_create(panel);
    lv_btnmatrix_set_map(km, kb_map);
    lv_obj_set_size(km, 340, 206);
    lv_obj_set_style_bg_color(km,sol(SOFT),LV_PART_ITEMS);
    lv_obj_set_style_text_color(km,sol(ACCENT),LV_PART_ITEMS);
    lv_obj_set_style_bg_color(km,sol(LINE),LV_PART_ITEMS|LV_STATE_PRESSED);
    lv_obj_set_style_shadow_width(km,0,LV_PART_ITEMS);
    lv_obj_align(km, LV_ALIGN_BOTTOM_MID, 0, -8);
    lv_obj_set_style_bg_opa(km, 0, 0);
    lv_obj_set_style_border_width(km, 0, 0);
    lv_obj_add_event_cb(km, pw_kb_cb, LV_EVENT_VALUE_CHANGED, NULL);
}

/* ================= 界面搭建 ================= */

/* 分类首页：标题 + 返回 + 9 张卡片 + 状态标签 */
static void build_cat_screen(void)
{
    lv_obj_t * scr = lv_obj_create(NULL);
    lv_obj_set_size(scr, 480, 320);
    lv_obj_set_scrollbar_mode(scr, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_bg_opa(scr, 255, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_bg_color(scr, sol(PAPER), LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    s_cat_screen = scr;

    /* 返回按钮(离开 BQ 页) */
    solis_back(scr,cat_back_cb,0,0,58,38);

    /* BQ 复位按钮(右上)：走 bq_config 状态机的 Device Reset */
    s_rst_btn = lv_btn_create(scr);
    lv_obj_set_style_bg_color(s_rst_btn,sol(ACTION),0); lv_obj_set_style_shadow_width(s_rst_btn,0,0); lv_obj_set_style_pad_all(s_rst_btn,0,0);
    lv_obj_set_size(s_rst_btn, 70, 30);
    lv_obj_align(s_rst_btn, LV_ALIGN_TOP_RIGHT, -5, 4);
    lv_obj_set_style_bg_color(s_rst_btn, sol(WARN), 0);
    lv_obj_set_style_bg_color(s_rst_btn, sol(LINE), LV_STATE_DISABLED);
    lv_obj_set_style_radius(s_rst_btn, 8, 0);
    lv_obj_set_style_shadow_width(s_rst_btn, 0, 0);
    lv_obj_add_event_cb(s_rst_btn, rst_btn_cb, LV_EVENT_CLICKED, NULL);
    s_rst_lbl = lv_label_create(s_rst_btn);
    lv_label_set_text(s_rst_lbl, lang_bq_reset());
    lv_obj_set_style_text_font(s_rst_lbl, &lv_font_SourceHanSerifSC_Regular_20, 0);
    lv_obj_set_style_text_color(s_rst_lbl, sol(WHITE), 0);
    lv_obj_center(s_rst_lbl);


    lv_obj_t * title = lv_label_create(scr);
    lv_label_set_text(title, lang_bq_setting());
    lv_obj_set_style_text_font(title, &lv_font_SourceHanSerifSC_Regular_20, 0);
    lv_obj_set_style_text_color(title, sol(INK), 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 8);

    /* 9宫格(经典对称布局): 图标/名称位置由卡片高度-图标尺寸-字库行高计算得出, 禁止手动像素偏移 */
    const lv_font_t * nmf = &lv_font_SourceHanSerifSC_Regular_20;
    lv_coord_t ih = 40;                                /* 图标位图尺寸 */
    lv_coord_t lh = nmf->line_height;                  /* 名称行高(字库定义=20) */
    lv_coord_t chh = 80;                               /* 卡片高 */
    lv_coord_t mg = (chh - ih - lh) / 3;               /* 上/下边距 = (80-40-20)/3 = 6 */
    lv_coord_t gp = (chh - ih - lh) - mg * 2;          /* 图标-文字间距 = 8 */
    for(uint8_t i = 0; i < BQCAT_NUM; i++)
    {
        uint8_t cid = s_cat_order[i];                    /* 这个槽位的分类 id */
        uint8_t col = i % 3;
        uint8_t row = i / 3;
        lv_obj_t * card = lv_btn_create(scr);
        lv_obj_set_style_bg_color(card,sol(ACTION),0); lv_obj_set_style_shadow_width(card,0,0); lv_obj_set_style_pad_all(card,0,0);
        lv_obj_set_size(card, 152, 80);
        lv_obj_set_pos(card, 6 + col * 158, 38 + row * 86);
        lv_obj_set_style_radius(card, 10, 0);
        lv_obj_set_style_bg_color(card, sol(PANEL), 0);
        lv_obj_set_style_bg_opa(card, 255, 0);
        lv_obj_set_style_border_width(card, 1, 0);
        lv_obj_set_style_border_color(card, sol(LINE), 0);
        lv_obj_set_style_shadow_width(card, 0, 0);
        /* 清零默认主题内边距: 保证子对象对齐基准=卡片边框(否则主题padding把内容顶下去) */
        lv_obj_set_style_pad_top(card, 0, 0);
        lv_obj_set_style_pad_bottom(card, 0, 0);
        lv_obj_set_style_pad_left(card, 0, 0);
        lv_obj_set_style_pad_right(card, 0, 0);
        /* pressed: 亮底 + 分类色边框 */
        lv_obj_set_style_bg_color(card, sol(SOFT), LV_STATE_PRESSED);
        lv_obj_set_style_border_color(card, sol(LINE), LV_STATE_PRESSED);

        /* 图标: 40px水平居中在上(上边距=计算值) */
        lv_obj_t * icon = lv_img_create(card);
        lv_img_set_src(icon, s_cat_icons[cid]);
        lv_obj_set_style_img_recolor(icon,sol(cid==BQCAT_CAL||cid==BQCAT_ADV?AMBER:ACCENT),0);
        lv_obj_set_style_img_recolor_opa(icon,LV_OPA_COVER,0);
        lv_obj_align(icon, LV_ALIGN_TOP_MID, 0, mg);

        /* 名称: 水平居中在下(上边距+图标+间距, 行高由字库保证) */
        lv_obj_t * lbl = lv_label_create(card);
        lv_label_set_text(lbl, s_cat_fn[cid]());
        lv_obj_set_style_text_font(lbl, nmf, 0);
        lv_obj_set_style_text_color(lbl, sol(INK), 0);
        lv_label_set_long_mode(lbl, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(lbl, 144);
        lv_obj_set_style_text_align(lbl, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(lbl, LV_ALIGN_TOP_MID, 0, mg + ih + gp);
        s_cat_lbls[cid] = lbl;   /* 按分类 id 存，texts_refresh 靠它对上 */

        lv_obj_add_event_cb(card, cat_card_cb, LV_EVENT_CLICKED, (void *)(intptr_t)cid);
    }

    /* 状态标签 */
    s_cat_status = lv_label_create(scr);
    lv_obj_set_style_text_font(s_cat_status, &lv_font_SourceHanSerifSC_Regular_20, 0);
    lv_obj_align(s_cat_status, LV_ALIGN_BOTTOM_MID, 0, -4);
}

/* 参数子页：标题 + 返回(回分类) + 行槽位 + 状态标签 */
/* Avoid allocating a transition per button when 16 rows lock together. */
static lv_obj_t *row_button(lv_obj_t *parent){
    lv_obj_t *o = lv_btn_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(o, sol(WHITE), 0);
    lv_obj_set_style_text_color(o, sol(SUB), LV_STATE_DISABLED);
    lv_obj_set_style_bg_opa(o, LV_OPA_70, LV_STATE_PRESSED);
    return o;
}

static void build_list_screen(void)
{
    lv_obj_t * scr = lv_obj_create(NULL);
    lv_obj_set_size(scr, 480, 320);
    lv_obj_set_scrollbar_mode(scr, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_bg_opa(scr, 255, LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_set_style_bg_color(scr, sol(PAPER), LV_PART_MAIN|LV_STATE_DEFAULT);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    s_list_screen = scr;

    /* 返回按钮(回分类首页) */
    solis_back(scr,list_back_cb,0,0,58,38);

    /* 标题(进分类时设置) */
    s_title = lv_label_create(scr);
    lv_label_set_text(s_title, lang_bq_setting());
    lv_obj_set_style_text_font(s_title, &lv_font_SourceHanSerifSC_Regular_20, 0);
    lv_obj_set_style_text_color(s_title, sol(INK), 0);
    lv_obj_align(s_title, LV_ALIGN_TOP_MID, 0, 8);

    lv_obj_t * list = lv_obj_create(scr);
    lv_obj_set_size(list, 480, 246);
    lv_obj_align(list, LV_ALIGN_TOP_MID, 0, 38);
    lv_obj_set_style_bg_opa(list, 0, 0);
    lv_obj_set_style_border_width(list, 0, 0);
    lv_obj_set_style_pad_all(list, 0, 0);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    s_list = list;

    /* BQ_SLOT_MAX 套行控件(各分类复用) */
    for(uint8_t k = 0; k < BQ_SLOT_MAX; k++)
    {
        lv_obj_t * row = lv_obj_create(list);
        lv_obj_set_size(row, 468, 40);
        lv_obj_set_pos(row, 6, (lv_coord_t)(k * 41));
        lv_obj_set_style_bg_color(row, sol(SOFT), 0);
        lv_obj_set_style_bg_opa(row, 255, 0);
        lv_obj_set_style_radius(row, 6, 0);
        lv_obj_set_style_border_width(row, 1, 0);
        lv_obj_set_style_border_color(row, sol(LINE), 0);
        lv_obj_set_style_pad_all(row, 0, 0);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        s_rows_ui[k].row = row;

        /* 参数名 */
        lv_obj_t * name = lv_label_create(row);
        lv_label_set_text(name, "--");
        lv_obj_set_style_text_font(name, &lv_font_SourceHanSerifSC_Regular_20, 0);
        lv_obj_set_style_text_color(name, sol(INK), 0);
        lv_obj_align(name, LV_ALIGN_LEFT_MID, 8, 0);
        s_rows_ui[k].name = name;

        /* 减号钮 44x32 */
        lv_obj_t * bm = row_button(row);
        lv_obj_set_style_bg_color(bm,sol(ACTION),0); lv_obj_set_style_shadow_width(bm,0,0); lv_obj_set_style_pad_all(bm,0,0);
        lv_obj_set_size(bm, 44, 32);
        lv_obj_align(bm, LV_ALIGN_LEFT_MID, 152, 0);
        lv_obj_set_style_bg_color(bm, sol(ACTION), 0);
        lv_obj_set_style_bg_color(bm, sol(LINE), LV_STATE_DISABLED);
        lv_obj_set_style_radius(bm, 4, 0);
        lv_obj_set_style_shadow_width(bm, 0, 0);
        lv_obj_t * lm = lv_label_create(bm);
        lv_label_set_text(lm, LV_SYMBOL_MINUS);
        lv_obj_center(lm);
        lv_obj_add_event_cb(bm, minus_cb, LV_EVENT_CLICKED, (void *)(intptr_t)k);
        lv_obj_add_event_cb(bm, minus_cb, LV_EVENT_LONG_PRESSED_REPEAT, (void *)(intptr_t)k);
        s_rows_ui[k].minus = bm;

        /* 值 118 宽居中 */
        lv_obj_t * val = lv_label_create(row);
        lv_obj_set_width(val, 118);
        lv_label_set_text(val, "--");
        lv_obj_set_style_text_font(val, &lv_font_SourceHanSerifSC_Regular_20, 0);
        lv_obj_set_style_text_color(val, sol(INK), 0);
        lv_obj_set_style_text_align(val, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(val, LV_ALIGN_LEFT_MID, 200, 0);
        s_rows_ui[k].val = val;

        /* 加号钮 44x32 */
        lv_obj_t * bp = row_button(row);
        lv_obj_set_style_bg_color(bp,sol(ACTION),0); lv_obj_set_style_shadow_width(bp,0,0); lv_obj_set_style_pad_all(bp,0,0);
        lv_obj_set_size(bp, 44, 32);
        lv_obj_align(bp, LV_ALIGN_LEFT_MID, 322, 0);
        lv_obj_set_style_bg_color(bp, sol(ACTION), 0);
        lv_obj_set_style_bg_color(bp, sol(LINE), LV_STATE_DISABLED);
        lv_obj_set_style_radius(bp, 4, 0);
        lv_obj_set_style_shadow_width(bp, 0, 0);
        lv_obj_t * lp = lv_label_create(bp);
        lv_label_set_text(lp, LV_SYMBOL_PLUS);
        lv_obj_center(lp);
        lv_obj_add_event_cb(bp, plus_cb, LV_EVENT_CLICKED, (void *)(intptr_t)k);
        lv_obj_add_event_cb(bp, plus_cb, LV_EVENT_LONG_PRESSED_REPEAT, (void *)(intptr_t)k);
        s_rows_ui[k].plus = bp;

        /* 写入钮 90x32 */
        lv_obj_t * bw = row_button(row);
        lv_obj_set_style_bg_color(bw,sol(ACTION),0); lv_obj_set_style_shadow_width(bw,0,0); lv_obj_set_style_pad_all(bw,0,0);
        lv_obj_set_size(bw, 90, 32);
        lv_obj_align(bw, LV_ALIGN_LEFT_MID, 370, 0);
        lv_obj_set_style_bg_color(bw, sol(ACTION), 0);
        lv_obj_set_style_bg_color(bw, sol(LINE), LV_STATE_DISABLED);
        lv_obj_set_style_radius(bw, 4, 0);
        lv_obj_set_style_shadow_width(bw, 0, 0);
        lv_obj_t * lw = lv_label_create(bw);
        lv_label_set_text(lw, lang_bq_write());
        lv_obj_set_style_text_font(lw, &lv_font_SourceHanSerifSC_Regular_20, 0);
        lv_obj_center(lw);
        lv_obj_add_event_cb(bw, wr_btn_cb, LV_EVENT_CLICKED, (void *)(intptr_t)k);
        s_rows_ui[k].wr = bw;
    }

    /* BAL_CFG 位编辑面板：8 个钮 bit7..bit0(绿=0，棕红=1，保留位灰) */
    s_bc_panel = lv_obj_create(scr);
    lv_obj_set_size(s_bc_panel, 446, 44);
    lv_obj_set_style_bg_opa(s_bc_panel, 0, 0);
    lv_obj_set_style_border_width(s_bc_panel, 0, 0);
    lv_obj_set_style_pad_all(s_bc_panel, 0, 0);
    lv_obj_clear_flag(s_bc_panel, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_bc_panel, LV_OBJ_FLAG_HIDDEN);
    static const char * bc_lbl[8] = {"CB", "CBM", "CBR", "CEW", "REW", "CBS", "R", "R"};
    for(uint8_t d = 0; d < 8; d++)
    {
        uint8_t b = (uint8_t)(7 - d);
        lv_obj_t * bb = row_button(s_bc_panel);
        lv_obj_set_style_bg_color(bb,sol(ACTION),0); lv_obj_set_style_shadow_width(bb,0,0); lv_obj_set_style_pad_all(bb,0,0);
        lv_obj_set_size(bb, 54, 26);
        lv_obj_set_pos(bb, (lv_coord_t)(d * 56), 16);
        lv_obj_t * bh = lv_label_create(s_bc_panel);   /* 位号头 7..0 */
        lv_label_set_text_fmt(bh, "%u", (unsigned)b);
        lv_obj_set_width(bh, 54);
        lv_obj_set_style_text_font(bh, &lv_font_montserrat_12, 0);
        lv_obj_set_style_text_align(bh, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_color(bh, sol(INK), 0);
        lv_obj_set_pos(bh, (lv_coord_t)(d * 56), 0);
        lv_obj_set_style_radius(bb, 4, 0);
        lv_obj_set_style_shadow_width(bb, 0, 0);
        lv_obj_set_style_pad_all(bb, 0, 0);
        lv_obj_set_style_bg_color(bb, sol(LINE), LV_STATE_DISABLED);
        if(b >= 6)
        {
            lv_obj_add_state(bb, LV_STATE_DISABLED);   /* 保留位固定灰 */
            lv_obj_set_style_bg_color(bb, sol(PANEL), 0);
        }
        lv_obj_t * lb = lv_label_create(bb);
        lv_label_set_text(lb, bc_lbl[b]);
        lv_obj_set_style_text_font(lb, &lv_font_montserrat_16, 0);   /* 16px 字才塞得进 54px 钮 */
        
        lv_obj_center(lb);
        lv_obj_add_event_cb(bb, bc_bit_cb, LV_EVENT_CLICKED, (void *)(intptr_t)b);
        s_bc_btn[b] = bb;
    }

    /* "BQ连接"开关行(只在其他设置子页显示，排参数行后)：
     * 左标签右开关，状态存 sys_config.bq_connected */
    s_bqconn_row = lv_obj_create(list);
    lv_obj_set_size(s_bqconn_row, 468, 40);
    lv_obj_set_pos(s_bqconn_row, 6, 0);
    lv_obj_set_style_bg_color(s_bqconn_row, sol(PANEL), 0);
    lv_obj_set_style_bg_opa(s_bqconn_row, 255, 0);
    lv_obj_set_style_radius(s_bqconn_row, 6, 0);
    lv_obj_set_style_border_width(s_bqconn_row, 1, 0);
    lv_obj_set_style_border_color(s_bqconn_row, sol(LINE), 0);
    lv_obj_set_style_pad_all(s_bqconn_row, 0, 0);
    lv_obj_clear_flag(s_bqconn_row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_bqconn_row, LV_OBJ_FLAG_HIDDEN);
    s_bqconn_name = lv_label_create(s_bqconn_row);
    lv_label_set_text(s_bqconn_name, lang_bq_connect());
    lv_obj_set_style_text_font(s_bqconn_name, &lv_font_SourceHanSerifSC_Regular_20, 0);
    lv_obj_set_style_text_color(s_bqconn_name, sol(INK), 0);
    lv_obj_align(s_bqconn_name, LV_ALIGN_LEFT_MID, 8, 0);
    s_bqconn_sw = lv_switch_create(s_bqconn_row);
    lv_obj_set_style_bg_color(s_bqconn_sw, sol(ACTION), LV_PART_INDICATOR|LV_STATE_CHECKED);
    lv_obj_set_size(s_bqconn_sw, 60, 30);
    lv_obj_align(s_bqconn_sw, LV_ALIGN_RIGHT_MID, -10, 0);
    if(g_sys_config.bq_connected) lv_obj_add_state(s_bqconn_sw, LV_STATE_CHECKED);
    lv_obj_add_event_cb(s_bqconn_sw, bqconn_sw_cb, LV_EVENT_VALUE_CHANGED, NULL);

    /* 状态标签 */
    s_list_status = lv_label_create(scr);
    lv_obj_set_style_text_font(s_list_status, &lv_font_SourceHanSerifSC_Regular_20, 0);
    lv_obj_align(s_list_status, LV_ALIGN_BOTTOM_MID, 0, -4);

    set_ui_enable(0);
}

static void bq_config_ui_build(void)
{
    build_cat_screen();
    build_list_screen();
    s_timer = lv_timer_create(ui_timer_cb, 200, NULL);
}

/* ================= 打开/关闭 ================= */

void bq_config_ui_open(void)
{
    bqcfg_status_t st;
    if(s_cat_screen == NULL || s_list_screen == NULL)
    {
        bq_config_ui_build();
    }
    texts_refresh();
    lv_scr_load_anim(s_cat_screen, LV_SCR_LOAD_ANIM_NONE, 0, 0, false);
    /* 进页先探测 SEC：已开的芯片重跑参数读取链(完成后刷显示)；上锁的芯片显
     * "locked"，等手动解锁按钮+密码框，不自动给钥匙 */
    st = bq_config_get_status();
    if((st == BQCFG_ST_READY || st == BQCFG_ST_WR_OK || st == BQCFG_ST_WR_FAIL) &&
       !s_loaded)
    {
        load_caches();   /* 重进：控件销毁过，重填缓存 */
    }
    bq_config_preflight();   /* 镜像=已解锁 -> 预置 READY，首帧就显解锁 */
    st = bq_config_get_status();   /* 重读：preflight 可能把 IDLE 翻成 READY */
    status_refresh();   /* 定时器边沿可能漏掉(static last_st 还留着) */
    set_ui_enable(st == BQCFG_ST_READY || st == BQCFG_ST_WR_OK || st == BQCFG_ST_WR_FAIL);
    bq_config_request_probe();   /* 上锁 -> 显 locked；已开 -> 重读参数 */
}

void bq_config_ui_close(void)
{
    /* 先切回设置菜单，再销毁 */
    extern void bg_selector_back_to_settings(void);
    bg_selector_back_to_settings();

    if(s_pw_dlg)lv_obj_del(s_pw_dlg);
    if(s_timer != NULL) { lv_timer_del(s_timer); s_timer = NULL; }
    if(s_cat_screen != NULL)
    {
        lv_obj_del(s_cat_screen);
        s_cat_screen = NULL;
    }
    if(s_list_screen != NULL)
    {
        lv_obj_del(s_list_screen);
        s_list_screen = NULL;
    }
    s_bqconn_name = s_bqconn_row = s_bqconn_sw = NULL;
    s_title = NULL;
    s_list = NULL;
    s_cat_status = NULL;
    s_list_status = NULL;
    for(uint8_t i = 0; i < BQCAT_NUM; i++) s_cat_lbls[i] = NULL;
    memset(s_rows_ui, 0, sizeof(s_rows_ui));
    s_rst_btn = NULL;
    s_rst_lbl = NULL;
    s_msgbox = NULL;
    s_pw_dlg = NULL;
    s_pw_disp = NULL;
    s_pw_buf[0] = 0;
    s_bc_panel = NULL;
    for(uint8_t b = 0; b < 8; b++) s_bc_btn[b] = NULL;
    s_slot_cnt = 0;
    s_active_cat = BQCAT_NUM;
    /* 会话还活着就保留缓存：重进零总线流量直接显示；会话结束(复位/离线/解锁失败)
     * 才清掉，行显 --（不装假数据） */
    {
        bqcfg_status_t cst = bq_config_get_status();
        if(cst != BQCFG_ST_READY && cst != BQCFG_ST_WR_OK && cst != BQCFG_ST_WR_FAIL)
        {
            s_loaded = 0;
        }
    }
}
#ifdef SOLIS_SIM
void check_bq(void){
 if(lv_scr_act()!=s_cat_screen)abort();
 snap("bq");rst_btn_cb(NULL);snap("unlock");pw_close_cb(NULL);
 for(int i=0;i<9;i++){enter_category(i);char n[24];sprintf(n,"bq%d",i);snap(n);list_back_cb(NULL);}
 cat_back_cb(NULL);bg_selector_close_menu();
}
#endif
