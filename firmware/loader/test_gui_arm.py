"""Compare linked LVGL paths, not host time. No device access."""
from collections import Counter
import argparse
import struct

from unicorn import UC_HOOK_BLOCK, UC_HOOK_CODE
from unicorn.arm_const import (UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0,
                               UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_SP)
from test_arm_start import trace, out
from test_panel import put, word, EXIT

# V7 bv in bq_details.inc. The static track has no stored pointer.
# Root, labels, bars, progress, segment, dot, timer; two byte-sized enums.
BV_PAGE = (1 + 36 + 6 + 3 + 1) * 4
BV_COUNT = (BV_PAGE + 2 + 3) & ~3
BV_VALID = BV_COUNT + 4


def delivery(u, app, call):
    """Measure LVGL tick delay after publication. No display DMA or wire timing."""
    put(u,app['task_i2c_hw2_handle'],2)
    call('bus_switch',2)
    priority=3
    result=0
    jobs=[]
    safety=0

    def service(cpu,pc,size,name):
        nonlocal priority
        if name=='_lv_disp_refr_timer':
            pass  # UI consumption only, no LCD transfers
        elif name=='uxTaskPriorityGet':
            cpu.reg_write(UC_ARM_REG_R0,priority)
        elif name=='vTaskPrioritySet':
            priority=cpu.reg_read(UC_ARM_REG_R1)
        else:
            f=cpu.reg_read(UC_ARM_REG_R0)
            assert priority==4 and 1<=f<=14
            jobs.append(f)
            data=bytearray(32)
            if f==1:struct.pack_into('<I',data,0,safety)
            if f==10:data[0]=32  # lifetime enabled
            if f==8:struct.pack_into('<H',data,0,10000)
            cpu.mem_write(cpu.reg_read(UC_ARM_REG_R1),bytes(data))
            cpu.reg_write(UC_ARM_REG_R0,result & 0xffffffff)
        cpu.reg_write(UC_ARM_REG_PC,cpu.reg_read(UC_ARM_REG_LR))

    for name in ('_lv_disp_refr_timer','power_detail_read','uxTaskPriorityGet','vTaskPrioritySet'):
        pc=app[name]&~1
        u.hook_add(UC_HOOK_CODE,service,name,begin=pc,end=pc)
    u.ctl_flush_tb()
    if 'bq_watch_sample' in app:
        call('bq_view_select',0)
        def sample(now,ma,op=0,free=True,mask=1<<15):
            put(u,app['xTickCount'],now)
            call('bq_watch_sample',mask,ma,op,now)
            call('bq_view_poll',1,int(free))
        def history():
            call('bq_view_copy',0x2005b000)
            return word(u,0x2005b000+116)  # last_safety, V7 bq_view_data
        sample(0,7947)
        sample(100,0,mask=0)
        assert not jobs and not history()
        sample(200,0,free=False)
        assert not jobs
        sample(250,0)
        sample(400,0)
        assert jobs==[1] and not history()
        sample(450,0)
        sample(600,0)
        assert jobs==[1,1] and not history()  # unplugging is not a trip
        sample(800,7947)
        safety=4
        sample(1000,0)
        assert jobs==[1,1,1] and history()==4
        result=1
        safety=8
        sample(1100,0,1<<11,mask=1)
        assert history()==4
        result=0
        sample(1350,0,1<<11,mask=1)
        assert history()==8 and len(jobs)==5
        sample(1600,0,1<<11,mask=1)
        assert len(jobs)==5
        call('bq_view_poll',0,0)
        assert not history()
        safety=0
        jobs.clear()
        print('Safety monitor: unplug, config ownership, OCC1, failed read, OCC2 and disconnect OK')
    for page,fields in [(1,[1,2,3,4,5,6]),(3,[1,2,3,4,8,9,10,12]),
                        (2,[1,2,4,7,10,11,12]),(4,[1,2,4,5,6,10,13,14])]:
        call('acquisition_invalidate',3,0xffffffff)
        call('bq_render',page)
        call('acquisition_dispatch')
        call('lv_tick_inc',300)
        call('lv_timer_handler')
        jobs.clear()
        call('bq_view_poll',1,0)  # configuration owns bus
        assert not jobs
        waiting={}
        delays=[]
        for tick in range(10,1001,10):
            call('lv_tick_inc',10)
            if tick%100==10 and len(jobs)<len(fields):
                before=len(jobs)
                call('bq_view_poll',1,1)
                assert priority==3 and len(jobs)==before+1 and jobs==fields[:len(jobs)],jobs
                waiting[jobs[-1]]=tick
            call('acquisition_dispatch')
            if 'bq_view_dispatch' in app:
                call('bq_view_dispatch')
            call('lv_timer_handler')
            valid=word(u,app['bv']+BV_VALID)
            for f,posted in list(waiting.items()):
                if valid & (1<<f):
                    delays.append(tick-posted)
                    del waiting[f]
        assert jobs==fields and not waiting and len(delays)==len(fields),(jobs,waiting)
        print('BQ page',page,'publication to GUI ticks',delays)
        if 'bq_view_dispatch' in app:
            assert max(delays)==0, 'new samples must be consumed by this handler'
            # No publications during a long configuration session. The periodic
            # timer must still hide expired safety fields (3.5 s validity).
            put(u,app['xTickCount'],(word(u,app['xTickCount'])+4000)&0xffffffff)
            call('lv_tick_inc',300)
            call('lv_timer_handler')
            assert not word(u,app['bv']+BV_VALID)&2

    if 'bq_view_dispatch' in app:
        # Deferred -> success -> error -> retry. No stale protection flag,
        # no immediate retry on error, and a late callback may see no timer.
        for offset,result,valid in [(0,-1,False),(50,0,True),(1050,1,False),(2050,0,True)]:
            put(u,app['xTickCount'],20000+offset)
            call('bq_view_poll',1,1)
            assert jobs[-1]==1 and priority==3
            call('acquisition_dispatch')
            call('bq_view_dispatch')
            call('lv_timer_handler')
            assert bool(word(u,app['bv']+BV_VALID)&2)==valid
        call('bq_view_poll',1,1)
        call('acquisition_dispatch')
        call('bq_view_dispatch')


def check(slot, cells, replay=False):
    u, app = trace(slot, out)
    print('Pack',cells,'S. Dynamic Thumb block bytes: flash, SRAM, total (not cycles)')
    u.reg_write(UC_ARM_REG_SP, 0x2005fff8)
    u.mem_map(0xe0001000,4096)
    put(u,app['uxCriticalNesting'],0)
    u.mem_write(app['g_sys_config']+50,b'\1')
    u.mem_write(app['g_sys_config']+6,bytes([cells]))
    # Home also checks retained clock state on returning from a detail page.
    def stub(cpu,pc,size,value):
        cpu.reg_write(UC_ARM_REG_R0,value)
        cpu.reg_write(UC_ARM_REG_PC,cpu.reg_read(UC_ARM_REG_LR))
    for name,value in [('__wrap_LCD_Init',0),('bq40z80_is_online',1),('sync_cells',0),
                       ('ertc_bpr_data_read',0)]:
        pc=app[name]&~1
        u.hook_add(UC_HOOK_CODE,stub,value,begin=pc,end=pc)
    u.mem_write(app['cell_snapshot'],struct.pack('<6h',*[3912+i if i<cells else -1 for i in range(6)]))
    blocks=Counter()
    def visit(cpu,pc,size,data):
        blocks[pc,size]+=1
    counter=u.hook_add(UC_HOOK_BLOCK,visit)
    def call(name,*args,label=None):
        for reg,arg in zip((UC_ARM_REG_R0,UC_ARM_REG_R1,UC_ARM_REG_R2,UC_ARM_REG_R3),args):
            u.reg_write(reg,arg)
        u.reg_write(UC_ARM_REG_LR,EXIT|1)
        blocks.clear()
        try:
            u.emu_start(app[name]|1,EXIT,timeout=20000000,count=25000000)
            assert u.reg_read(UC_ARM_REG_PC)==EXIT
        except Exception:
            print(name,hex(u.reg_read(UC_ARM_REG_PC)),hex(u.reg_read(UC_ARM_REG_LR)))
            raise
        if label:
            flash=sum(size*n for (pc,size),n in blocks.items() if pc<0x20000000)
            ram=sum(size*n for (pc,size),n in blocks.items() if pc>=0x20000000)
            print(label,flash,ram,flash+ram)
        return u.reg_read(UC_ARM_REG_R0)
    call('acquisition_init',0)
    call('lv_init')
    call('lv_port_disp_init')
    home=call('lv_disp_get_scr_act',0)
    assert home
    # V7 lv_ui.screen_C, bq_connected and cell_count are SDK ABI offsets.
    put(u,app['guider_ui']+0x354,home)
    call('screen_C_ui_build',app['guider_ui'],label='home')
    assert word(u,app['home'])==home
    call('lv_obj_update_layout',home,label='home.layout')
    call('open_bq',0,label='details')
    root=call('lv_disp_get_scr_act',0)
    assert root and root!=home and root==word(u,app['bv'])
    call('lv_obj_update_layout',root,label='details.layout')
    for page,label in ((3,'archive'),(4,'protection'),(2,'cells'),(1,'back')):
        call('bq_render',page,label=label)
        assert u.mem_read(app['bv']+BV_PAGE,1)[0]==page
        assert word(u,app['bv']+BV_COUNT)==cells
        call('lv_obj_update_layout',root,label=label+'.layout')
    if replay:
        u.hook_del(counter)
        delivery(u,app,call)
    call('close_bq',label=None if replay else 'close')
    assert call('lv_disp_get_scr_act',0)==home and not word(u,app['bv'])
    if replay and 'bq_view_dispatch' in app:
        call('bq_view_dispatch')  # must not ready a deleted timer
        call('lv_tick_inc',300)
        call('lv_timer_handler')
        assert call('lv_disp_get_scr_act',0)==home


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--slot',choices=['A','B'])
    parser.add_argument('--cells',type=int,choices=[3,6])
    parser.add_argument('--replay',action='store_true')
    args=parser.parse_args()
    for letter in args.slot or 'AB':
        for n in [args.cells] if args.cells else [3,6]:
            check('AB'.index(letter),n,args.replay)
