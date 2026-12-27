/* Only the simulator links both the compact and full OpenPt fonts. */
LV_FONT_DECLARE(lv_font_SourceHanSerifSC_Regular_20);

static void check_subset(const lv_font_t *font, const lv_font_t *original, const char *text){
    assert(font->line_height==original->line_height && font->base_line==original->base_line);
    uint32_t i=0;
    while(text[i]){
        uint32_t cp=_lv_txt_encoded_next(text,&i);
        lv_font_glyph_dsc_t a,b;
        assert(font->get_glyph_dsc(font,&a,cp,0));
        assert(original->get_glyph_dsc(original,&b,cp,0));
        assert(a.adv_w==b.adv_w && a.box_w==b.box_w && a.box_h==b.box_h);
        assert(a.ofs_x==b.ofs_x && a.ofs_y==b.ofs_y && a.bpp==4 && b.bpp==4);
        size_t n=(a.box_w*a.box_h+1)/2;
        if(n)assert(!memcmp(font->get_glyph_bitmap(font,cp),original->get_glyph_bitmap(original,cp),n));
        uint32_t j=0;
        while(text[j]){
            uint32_t next=_lv_txt_encoded_next(text,&j);
            assert(lv_font_get_glyph_width(font,cp,next)==lv_font_get_glyph_width(original,cp,next));
        }
    }
}

static void check_compact_fonts(void){
    check_subset(&solis_number_36,&lv_font_montserrat_36," 0123456789.-+W");
    for(unsigned sec=3;sec>0;--sec){
        char text[32];
        int n=snprintf(text,sizeof text,SOLIS_COUNTDOWN_FORMAT,sec);
        assert(n>0 && (size_t)n<sizeof text);
        check_subset(&solis_countdown_20,&lv_font_SourceHanSerifSC_Regular_20,text);
        lv_point_t size;
        lv_txt_get_size(&size,text,&solis_countdown_20,0,0,480,LV_TEXT_FLAG_NONE);
        assert(size.y==solis_countdown_20.line_height && size.x<=480);
    }
    puts("Compact fonts: power, BQ numbers, countdown 3/2/1 match SDK bitmaps and spacing");
}
