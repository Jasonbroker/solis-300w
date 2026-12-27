#pragma once
#include "lvgl.h"

// LVGL retains the caller's point array. A fixed-size sparkline can redraw
// only the changed strokes, as long as its fill is anchored to the baseline.
// Keep one bounding box to avoid overflowing LVGL's invalidation queue.
enum { TRACE_SAMPLES=60 };
typedef struct {
    int first,last,top,bottom;
} trace_change;

static inline void trace_point(trace_change *c,lv_point_t *points,int j,int x,int y){
    lv_point_t *p=&points[j];
    if(p->x==x && p->y==y)return;
    if(c->first==TRACE_SAMPLES){
        c->first=j;
        c->top=c->bottom=y;
    }
    c->last=j;
    c->top=LV_MIN(c->top,LV_MIN(p->y,y));
    c->bottom=LV_MAX(c->bottom,LV_MAX(p->y,y));
    *p=(lv_point_t){x,y};
}
static inline void trace_commit(lv_obj_t *o,const lv_point_t *points,unsigned count,
                                const trace_change *c,bool fixed){
    const lv_line_t *l=(const lv_line_t *)o;
    unsigned n=count>1?count:0;
    const lv_point_t *head=n?points+TRACE_SAMPLES-n:points;
    if(l->point_num!=n || (n && l->point_array!=head)){
        lv_line_set_points(o,head,n);
        return;
    }
    if(!n || c->first==TRACE_SAMPLES)return;
    if(!fixed){
        lv_line_set_points(o,head,n);
        return;
    }
    // Include both neighbours (a changed point affects two segments),
    // the end marker, line caps and the antialiased one-pixel fringe.
    int left=LV_MAX(c->first-1,TRACE_SAMPLES-(int)n);
    int right=LV_MIN(c->last+1,TRACE_SAMPLES-1);
    int high=LV_MIN(c->top,LV_MIN(points[left].y,points[right].y));
    int low=LV_MAX(c->bottom,LV_MAX(points[left].y,points[right].y));
    lv_area_t a;
    lv_obj_get_coords(o,&a);
    lv_area_t dirty={a.x1+points[left].x-3,a.y1+high-3,
                     a.x1+points[right].x+3,a.y1+low+3};
    lv_obj_invalidate_area(o,&dirty);
}
