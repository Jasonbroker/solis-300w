#pragma once
#include "lvgl.h"
#include <string.h>

// One 480x320 display, single LVGL owner. Keep coordinates only: the page
// and objects may have been deleted before the next slice is rendered.
// Each transfer fits the two 4096-pixel conversion buffers, so the display
// ISR never has to convert a third chunk while another bus is active.
enum { SLICE_PIXELS = 480 * 16, SLICE_AREAS = 6 };
typedef struct {
    lv_area_t areas[LV_INV_BUF_SIZE];
    unsigned next, count;
} paint_queue;
static paint_queue painting;

static void refresh_slice(lv_timer_t *timer)
{
    lv_disp_t *d = timer->user_data;
#ifdef SOLIS_SERVICES
    uint32_t start=gui_clock();
#endif
    lv_obj_update_layout(d->act_scr);
    if(d->prev_scr) lv_obj_update_layout(d->prev_scr);
    lv_obj_update_layout(d->top_layer);
    lv_obj_update_layout(d->sys_layer);
#ifdef SOLIS_SERVICES
    gui_cost(GUI_LAYOUT,start);
    if(!gui_slice_due())return;
    start=gui_clock();
#endif

    // Finish each batch even when more invalidations arrive, so the
    // bottom rows cannot starve. Always repaint from the current screen.
    bool full = false;
    for(unsigned i=0; i<d->inv_p; ++i)
        if(lv_area_get_size(&d->inv_areas[i]) == 480u*320u) full = true;
    if(painting.next == painting.count) {
        painting.next = 0;
        painting.count = full ? 1 : d->inv_p;
        if(full) painting.areas[0] = (lv_area_t){0,0,479,319};
        else memcpy(painting.areas,d->inv_areas,d->inv_p*sizeof(lv_area_t));
        d->inv_p = 0;
    }

    lv_area_t incoming[LV_INV_BUF_SIZE];
    unsigned waiting = d->inv_p;
    memcpy(incoming,d->inv_areas,waiting*sizeof(lv_area_t));
    d->inv_p = 0;
    unsigned left = SLICE_PIXELS;
    while(painting.next < painting.count && d->inv_p < SLICE_AREAS) {
        lv_area_t *a = &painting.areas[painting.next];
        unsigned width = lv_area_get_width(a);
        unsigned rows = left / width;
        if(!rows) break;
        lv_area_t *part = &d->inv_areas[d->inv_p++];
        *part = *a;
        if(rows < (unsigned)lv_area_get_height(a)) {
            a->y1 += rows;
            part->y2 = a->y1 - 1;
            break;
        }
        left -= lv_area_get_size(a);
        painting.next++;
    }
    _lv_disp_refr_timer(timer);
    for(unsigned i=0; i<waiting; ++i) _lv_inv_area(d,&incoming[i]);
    if(painting.next < painting.count) lv_timer_resume(timer);
#ifdef SOLIS_SERVICES
    gui_cost(GUI_PAINT,start);
#endif
}
