#include "input.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t t;
static inputs s;
static enum task step(bool down,int contact,int x,int y){
    t+=12;
    return input_step(&s,t,down,contact,x,y);
}
static void idle(unsigned count){
    for(unsigned i=0;i<count;i++)assert(step(false,TOUCH_UP,0,0)==IDLE);
}
static enum task press(unsigned ticks){
    idle(6);
    for(unsigned i=0;i<ticks;i++)assert(step(true,TOUCH_UP,0,0)==IDLE);
    idle(3);
    return step(false,TOUCH_UP,0,0);
}
static enum task tap(int x,int y){
    idle(5);
    for(int i=0;i<3;i++)assert(step(false,1,x,y)==IDLE);
    idle(1);
    return step(false,TOUCH_UP,0,0);
}
static void run(uint32_t start){
    t=start;
    input_init(&s,t,true,EARLY_HOLD);
    for(int i=0;i<10000;i++)assert(step(true,1,112,230)==IDLE);
    for(int i=0;i<30;i++)assert(step(false,1,112,230)==IDLE);
    idle(8);
    assert(!s.taps && !s.holds && s.view==V_HOME && s.key.selected==DISK);
    t+=24*60*60*1000u;
    idle(20);
    assert(s.view==V_HOME);
    assert(press(2)==IDLE && !s.shorts);
    assert(press(84)==CHANGE_USB && s.view==V_DISK);
    assert(press(6)==CHANGE_USB && s.view==V_HOME && s.key.selected==DISK);
    assert(press(83)==DRAW && s.key.selected==DIRECT);
    assert(press(84)==DRAW && s.view==V_LINK);
    assert(press(120)==DRAW && s.view==V_HOME);
    assert(press(8)==DRAW && s.key.selected==LEAVE);
    assert(press(84)==TRY_BOOT && s.view==V_VERIFY);
    input_init(&s,t,false,SPLASH_HOLD);
    assert(tap(16,62)==CHANGE_USB && s.view==V_DISK);
    assert(tap(220,205)==IDLE && s.view==V_DISK);
    assert(tap(463,310)==CHANGE_USB && s.view==V_HOME);
    assert(tap(30,140)==DRAW && s.view==V_LINK);
    assert(tap(200,295)==DRAW && s.view==V_HOME);
    for(int i=0;i<10;i++)assert(tap(40,220)==DRAW && s.view==V_HOME && s.key.selected==LEAVE);
    assert(tap(15,200)==IDLE && tap(464,70)==IDLE && tap(460,264)==IDLE);
    assert(tap(90,128)==IDLE && tap(90,196)==IDLE);
    uint32_t before=s.taps;
    for(int i=0;i<6;i++){
        idle(4);
        assert(step(false,1,50,90)==IDLE);
        assert(step(false,1,51,91)==IDLE);
        if(i==0)assert(step(false,2,50,90)==IDLE);
        if(i==1)assert(step(false,TOUCH_INVALID,0,0)==IDLE);
        if(i==2)assert(step(false,1,100,90)==IDLE);
        if(i==3)assert(step(false,1,50,148)==IDLE);
        if(i==4)assert(step(true,1,50,90)==IDLE);
        if(i==5)assert(step(false,1,15,90)==IDLE);
        idle(6);
        assert(s.taps==before && s.view==V_HOME);
    }
    read_pb2(&s,false);read_pb2(&s,true);read_pb2(&s,true);read_pb2(&s,false);
    assert(s.pb2_edges==2 && s.key.selected==LEAVE);
    assert(press(5)==DRAW && s.key.selected==DISK);
    /* Every possible screen coordinate as a fresh touch, no key press. */
    for(int y=0;y<320;y++)for(int x=0;x<480;x++){
        input_init(&s,t,false,SPLASH_HOLD);
        idle(8);
        enum task action=tap(x,y);
        int row=-1;
        if(x>=16 && x<464){
            for(int j=0;j<3;j++)if(y>=62+70*j && y<124+70*j)row=j;
        }
        assert(action==(row<0?IDLE:row?DRAW:CHANGE_USB));
        assert(s.view==(row==0?V_DISK:row==1?V_LINK:V_HOME));
    }
}
int main(void){
    run(0);run(UINT32_MAX-3000u);
    puts("KEY0 / touch, 24h idle, rollover, chatter, held entry, 307200 touch positions passed");
    return 0;
}
