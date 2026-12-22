// Classic dashboard. The water level and animation use the existing 82 px mask.
static const home_page classic_home={
    .battery={8,6,194,213,14}, .power={208,6,264,144,14},
    .heat={208,156,208,63,12}, .gear={422,156,50,63,12},
    .gauge={10,9,82,82}, .percent={10,26,82}, .capacity={6,55,90},
    .watts={96,10,90}, .voltage={96,45,90}, .current={96,71,90},
    .draw_charge=water_draw, .wave=true,
    .total={{4,6,124},{136,6,124}}, .total_font=&home_montserrat_36,
    .tag={{12,53},{144,53}}, .tag_radius=4,
    .trace={{14,56},{146,56}}, .trace_height=41,
    .divider={132,12,1,85}, .record={128,90},
    .port={.direction={5,6,41},.protocol={46,6,66},.power_y=29,.electrical_y=63},
};
