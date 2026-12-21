"""Compare linked LVGL paths, not host time. No device access."""
from collections import Counter
import argparse
import struct

from unicorn import UC_HOOK_BLOCK, UC_HOOK_CODE
from unicorn.arm_const import (UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0,
                               UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_SP)
from test_arm_start import trace, out
from test_panel import put, word, EXIT


def check(slot, cells):
    u, app = trace(slot, out)
    print('Pack',cells,'S. Dynamic Thumb block bytes: flash, SRAM, total (not cycles)')
    u.reg_write(UC_ARM_REG_SP, 0x2005fff8)
    u.mem_map(0xe0001000,4096)
    put(u,app['uxCriticalNesting'],0)
    u.mem_write(app['g_sys_config']+50,b'\1')
    u.mem_write(app['g_sys_config']+6,bytes([cells]))
    # Replace only panel I/O and the reading of pack state.
    def stub(cpu,pc,size,value):
        cpu.reg_write(UC_ARM_REG_R0,value)
        cpu.reg_write(UC_ARM_REG_PC,cpu.reg_read(UC_ARM_REG_LR))
    for name,value in [('__wrap_LCD_Init',0),('bq40z80_is_online',1),('sync_cells',0)]:
        pc=app[name]&~1
        u.hook_add(UC_HOOK_CODE,stub,value,begin=pc,end=pc)
    u.mem_write(app['cell_snapshot'],struct.pack('<6h',*[3912+i if i<cells else -1 for i in range(6)]))
    blocks=Counter()
    def visit(cpu,pc,size,data):
        blocks[pc,size]+=1
    u.hook_add(UC_HOOK_BLOCK,visit)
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
        # 48 pointers, two byte enums and padding precede bv.count.
        assert u.mem_read(app['bv']+192,1)[0]==page
        assert word(u,app['bv']+196)==cells
        call('lv_obj_update_layout',root,label=label+'.layout')
    call('close_bq',label='close')
    assert call('lv_disp_get_scr_act',0)==home and not word(u,app['bv'])


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--slot',choices=['A','B'])
    parser.add_argument('--cells',type=int,choices=[3,6])
    args=parser.parse_args()
    for letter in args.slot or 'AB':
        for n in [args.cells] if args.cells else [3,6]:
            check('AB'.index(letter),n)
