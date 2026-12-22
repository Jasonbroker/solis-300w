// Classic dashboard. The water level and animation use the existing 82 px mask.
static const home_page classic_home={
    .battery={8,6,194,201,14}, .power={208,6,264,139,14},
    .heat={208,151,208,56,12}, .gear={422,151,50,56,12},
    .gauge={10,9,82,82}, .percent={10,26,82}, .capacity={6,55,90},
    .watts={96,9,90}, .voltage={96,43,90}, .current={96,68,90},
    .draw_charge=water_draw, .wave=true,
    .total={{4,5,124},{136,5,124}}, .total_font=&home_montserrat_36,
    .tag={{12,51},{144,51}}, .tag_radius=4,
    .trace={{14,54},{146,54}}, .trace_height=41,
    .divider={132,12,1,82}, .record={128,87},
    .port={.direction={5,9,41},.protocol={46,9,66},.power_y=33,.electrical_y=74},
};
