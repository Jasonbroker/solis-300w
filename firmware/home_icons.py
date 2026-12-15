"""Small, theme-tinted LVGL alpha masks. Rasterize once at build time."""
from PIL import Image, ImageDraw


def write_icons(path):
    def mask(name, size, draw):
        # Draw in a 64-unit square, antialias and pack two pixels per byte.
        image = Image.new('L', (64, 64))
        draw(ImageDraw.Draw(image))
        pixels = image.resize((size, size), Image.Resampling.LANCZOS).tobytes()
        data = [(a & 0xf0) | (b >> 4) for a, b in zip(pixels[::2], pixels[1::2])]
        return f"""
static const uint8_t {name}_alpha[] = {{ {','.join(map(str, data))} }};
static const lv_img_dsc_t {name}_icon = {{
 .header = {{.cf=LV_IMG_CF_ALPHA_4BIT, .w={size}, .h={size}}},
 .data_size=sizeof({name}_alpha), .data={name}_alpha
}};
"""

    def fan(d):
        blade = [(26,23),(23,16),(24,10),(28,5),(36,3),(44,5),(48,10),
                 (48,15),(44,19),(36,21),(33,24)]
        for _ in range(4):
            d.polygon(blade, 255)
            blade = [(63-y,x) for x,y in blade]
        d.ellipse((27,27,36,36), 255)

    def heart(d):
        for x in (3, 29):
            d.ellipse((x, 7, x+31, 38), 255)
        d.polygon([(6,32),(32,18),(57,32),(32,58)], 255)

    def clock(d):
        d.ellipse((4,4,59,59), outline=255, width=6)
        d.line([(31,15),(31,33),(44,40)], 255, 6)

    def spread(d):
        for x, y in [(3,31),(15,9),(27,38)]:
            d.rounded_rectangle((x,y,x+7,54), 3, 255)
        d.line([(38,52),(49,21),(61,52),(38,52)], 255, 4, joint='curve')

    path.write_text(mask('fan',20,fan) + mask('heart',16,heart) +
                    mask('clock',16,clock) + mask('spread',18,spread))
