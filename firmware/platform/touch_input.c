/* Beta LVGL adapter. Keep the V7 FT6236 API, polling rate and bus sequence. */
#include "lv_port_indev_template.h"
#include "ft6236.h"

lv_indev_t *indev_touchpad;
static enum { IDLE, CANDIDATE, PRESSED, BLOCKED } phase;
static lv_point_t point;
static bool missed;

/* An I2C failure is not a finger lift. A wake touch must end with a
 * successful zero-count sample before the UI can accept another press. */
void lv_indev_touch_swallow_arm(void)
{
    if(phase == PRESSED) lv_indev_wait_release(indev_touchpad);
    phase = BLOCKED;
}

static void touchpad_read(lv_indev_drv_t *drv, lv_indev_data_t *data)
{
    (void)drv;
    uint8_t status = FT6236_Get_Touch_Data();
    touch_int_flag = 0;
    const FT6236_Info *p = &FT6236_Instance;

    if(!status && p->Touch_Count == 0) {
        phase = IDLE;
    } else if(phase != BLOCKED) {
        /* Count can be nonzero even when the coordinate read failed.
         * Only press-down (0) and contact (2) carry an active point. */
        if(status || p->Touch_Count > 2 || (p->Touch_Event != 0 && p->Touch_Event != 2)) {
            if(phase == PRESSED) {
                /* Bridge one bad sample. Cancel longer failures without a CLICKED event. */
                if(missed) lv_indev_touch_swallow_arm();
                missed = true;
            } else {
                phase = IDLE;
            }
        } else {
            int dx = p->X_Pos - point.x, dy = p->Y_Pos - point.y;
            /* Confirm only the start of a gesture. Once pressed, follow every move. */
            if(phase == CANDIDATE && dx >= -32 && dx <= 32 && dy >= -32 && dy <= 32)
                phase = PRESSED;
            else if(phase != PRESSED)
                phase = CANDIDATE;
            point.x = p->X_Pos;
            point.y = p->Y_Pos;
            missed = false;
        }
    }
    data->state = phase == PRESSED ? LV_INDEV_STATE_PR : LV_INDEV_STATE_REL;
    data->point = point;
}

void lv_port_indev_init(void)
{
    static lv_indev_drv_t drv;
    FT6236_Init();
    lv_indev_drv_init(&drv);
    drv.type = LV_INDEV_TYPE_POINTER;
    drv.read_cb = touchpad_read;
    indev_touchpad = lv_indev_drv_register(&drv);
}
