// Quantized once at compile time. Saturated colors carry meaning, not decoration.
#define M_RGB(c) ((((c)>>8)&0xf800)|(((c)>>5)&0x07e0)|(((c)>>3)&0x001f))
static inline lv_color_t meter_color(bool dark,int role){
    static const uint16_t palette[][COUNT]={
        {
         [PAPER]=M_RGB(0xedeeeb),[PANEL]=M_RGB(0xfffffb),[INK]=M_RGB(0x152428),[SUB]=M_RGB(0x4b595f),
         [LINE]=M_RGB(0xd2d9d7),[GREEN]=M_RGB(0x00775d),[AMBER]=M_RGB(0xad4709),[SOFT]=M_RGB(0xd8efea),
         [ACTION]=M_RGB(0x00695b),[WARN]=M_RGB(0xab2e30),[WHITE]=M_RGB(0xffffff),[DANGER]=M_RGB(0xb7233b),
         [INSET]=M_RGB(0xf2f4f0),[ACCENT]=M_RGB(0x006557),[WATER]=M_RGB(0x00ab80),[GOLD]=M_RGB(0xf3b53d),[RED]=M_RGB(0xd23248)
        },{
         [PAPER]=M_RGB(0x090d10),[PANEL]=M_RGB(0x1a2229),[INK]=M_RGB(0xf8fafc),[SUB]=M_RGB(0xafbfc9),
         [LINE]=M_RGB(0x394750),[GREEN]=M_RGB(0x56e5b8),[AMBER]=M_RGB(0xffb570),[SOFT]=M_RGB(0x163c3a),
         [ACTION]=M_RGB(0x006f61),[WARN]=M_RGB(0xa52e38),[WHITE]=M_RGB(0xffffff),[DANGER]=M_RGB(0xff8585),
         [INSET]=M_RGB(0x12191f),[ACCENT]=M_RGB(0x58e5bc),[WATER]=M_RGB(0x42e1ac),[GOLD]=M_RGB(0xffc658),[RED]=M_RGB(0xff787a)
        }
    };
    return (lv_color_t){.full=palette[dark][role]};
}
#undef M_RGB
