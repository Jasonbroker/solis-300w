// Native RGB565 panel colors. Classic's display presets remain untouched.
lv_color_t solis_apple_color(bool dark,int role){
    static const uint32_t colors[2][COUNT]={
        {
          [PAPER]=0xeff0f5,[PANEL]=0xffffff,[INK]=0x17181c,[SUB]=0x565862,
          [LINE]=0xd9dbe2,[GREEN]=0x097e48,[AMBER]=0xba5500,[SOFT]=0xe2efff,
          [ACTION]=0x0066d6,[WARN]=0xc32c28,[WHITE]=0xffffff,[DANGER]=0xce3431,
          [INSET]=0xf4f5f9,[ACCENT]=0x0066d6,[WATER]=0x42d579,[GOLD]=0xffc344,[RED]=0xff6559
        },{
          [PAPER]=0x000000,[PANEL]=0x1c1c1f,[INK]=0xffffff,[SUB]=0xb6b7c0,
          [LINE]=0x404046,[GREEN]=0x45de85,[AMBER]=0xffaa44,[SOFT]=0x243b54,
          [ACTION]=0x0664cc,[WARN]=0xc33735,[WHITE]=0xffffff,[DANGER]=0xff736c,
          [INSET]=0x2b2b2f,[ACCENT]=0x58aaff,[WATER]=0x269954,[GOLD]=0xb4821d,[RED]=0xbe473e
        }
    };
    return lv_color_hex(colors[dark][role]);
}
