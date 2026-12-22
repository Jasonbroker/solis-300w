// The circle, water renderer and animation share one diameter.
static const home_page classic_home={
    .battery={8,6,194,213,14}, .power={208,6,264,144,14},
    .heat={208,156,208,63,12}, .gear={422,156,50,63,12},
    .gauge={7,4,ORB_SIZE,ORB_SIZE}, .percent={7,30,ORB_SIZE}, .capacity={91,55,100},
    .watts={91,14,100}, .voltage={4,87,88}, .current={97,87,88},
    .draw_charge=water_draw, .wave=true,
    .total={{4,6,124},{136,6,124}}, .total_font=&home_montserrat_36,
    .tag={{12,53},{144,53}}, .tag_radius=4,
    .trace={{14,56},{146,56}}, .trace_height=41,
    .divider={132,12,1,85}, .record={128,90},
    .port={.direction={5,6,41},.protocol={46,6,66},.power_y=29,.electrical_y=63},
};
