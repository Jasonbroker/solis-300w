// Quantized once at compile time. Saturated colors carry meaning, not decoration.
#define M_RGB(c) ((((c)>>8)&0xf800)|(((c)>>5)&0x07e0)|(((c)>>3)&0x001f))
static inline lv_color_t meter_color(bool dark,int role){
    static const uint16_t palette[][COUNT]={
        {
         [PAPER]=M_RGB(0xe6ebef),[PANEL]=M_RGB(0xfffefa),[INK]=M_RGB(0x11263a),[SUB]=M_RGB(0x485c70),
         [LINE]=M_RGB(0xcdd9dd),[GREEN]=M_RGB(0x00775d),[AMBER]=M_RGB(0xad4709),[SOFT]=M_RGB(0xd2efe9),
         [ACTION]=M_RGB(0x00695b),[WARN]=M_RGB(0xab2e30),[WHITE]=M_RGB(0xffffff),[DANGER]=M_RGB(0xb7233b),
         [INSET]=M_RGB(0xedf3f4),[ACCENT]=M_RGB(0x006557),[WATER]=M_RGB(0x00ab80),[GOLD]=M_RGB(0xf3b53d),[RED]=M_RGB(0xd23248)
        },{
         [PAPER]=M_RGB(0x080e17),[PANEL]=M_RGB(0x172333),[INK]=M_RGB(0xf6fafc),[SUB]=M_RGB(0xabbdd1),
         [LINE]=M_RGB(0x354558),[GREEN]=M_RGB(0x48e1b3),[AMBER]=M_RGB(0xffb364),[SOFT]=M_RGB(0x163e42),
         [ACTION]=M_RGB(0x006f61),[WARN]=M_RGB(0xa52e38),[WHITE]=M_RGB(0xffffff),[DANGER]=M_RGB(0xff8585),
         [INSET]=M_RGB(0x101b29),[ACCENT]=M_RGB(0x58e6be),[WATER]=M_RGB(0x42e1ac),[GOLD]=M_RGB(0xffc658),[RED]=M_RGB(0xff787a)
        }
    };
    return (lv_color_t){.full=palette[dark][role]};
}
#undef M_RGB
