"""Fit Solis design colors to the exact RGB565 grid used by LVGL 8."""
from bisect import bisect_left, bisect_right
from functools import lru_cache
from math import dist
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parent
ROLES = re.search(r'enum \{ (PAPER,.*?), COUNT', (ROOT/'src/solis.h').read_text()).group(1).split(', ')
THEMES = re.findall(r'SOLIS_(\w+),', (ROOT/'src/solis.h').read_text().split('SOLIS_THEMES')[0])


# Approved Daylight / Ivory, in ROLES order. Shared by both build modes.
IVORY = (0xf6d7,0xff5a,0x3144,0x730a,0xe6b8,0x4b25,0xb243,0xff18,0xb245,
         0x81e5,0xffde,0xa9a5,0xff18,0xba43,0xa630,0xfe29,0xfc4d)


def targets():
    source = (ROOT/'palette_design.txt').read_text()
    source = source.split("colors[SOLIS_THEMES][COUNT]=", 1)[1].split("};", 1)[0]
    blocks = re.findall(r'\[SOLIS_(\w+)\]\s*=\s*\{([^{}]+)\}', source)
    result = {}
    for theme, block in blocks:
        colors = re.findall(r'\[(\w+)\]\s*=\s*0x([\da-fA-F]{6})', block)
        row = {role: tuple(bytes.fromhex(rgb)) for role, rgb in colors}
        assert list(row) == ROLES, theme
        result[theme] = row
    assert list(result) == [t for t in THEMES if t != "CLAY"]
    return result


def expand(word):
    # Match lv_color_to32, including its integer approximation at low codes.
    return (((word >> 11)*263+7) >> 5, (((word >> 5) & 63)*259+3) >> 6,
            ((word & 31)*263+7) >> 5)


def truncate(rgb):
    r, g, b = rgb
    return (r >> 3) << 11 | (g >> 2) << 5 | (b >> 3)


def rounded(rgb):
    r, g, b = rgb
    return int(r*31/255+.5) << 11 | int(g*63/255+.5) << 5 | int(b*31/255+.5)


def linear(v):
    s = v/255
    return s/12.92 if s <= .04045 else ((s+.055)/1.055)**2.4


def oklab(rgb):
    # Linear sRGB -> OKLab, https://bottosson.github.io/posts/oklab/
    r, g, b = map(linear, rgb)
    l = (.4122214708*r + .5363325363*g + .0514459929*b)**(1/3)
    m = (.2119034982*r + .6806995451*g + .1073969566*b)**(1/3)
    s = (.0883024619*r + .2817188376*g + .6299787005*b)**(1/3)
    return (.2104542553*l + .793617785*m - .0040720468*s,
            1.9779984951*l - 2.428592205*m + .4505937099*s,
            .0259040371*l + .7827717662*m - .8086757660*s)


@lru_cache(None)
def grid():
    return sorted((oklab(expand(word)), word) for word in range(65536))


@lru_cache(None)
def nearest(rgb):
    lab = oklab(rgb)
    word = rounded(rgb)
    radius = dist(lab, oklab(expand(word)))
    if radius == 0:
        return word
    # Euclidean distance is bounded below by the lightness difference.
    # The L interval therefore contains every possible improvement.
    points = grid()
    lo = bisect_left(points, ((lab[0]-radius,),))
    hi = bisect_right(points, ((lab[0]+radius, float('inf')),))
    return min((dist(lab, points[i][0]), points[i][1]) for i in range(lo, hi))[1]


def adjusted(rgb, blue, green):
    r, g, b = rgb
    return r, g*(256-13*green)/256, b*(256-13*blue)/256


def mix565(fg, bg, amount):
    """OpenPt LVGL's RGB565 blend with LV_COLOR_MIX_ROUND_OFS=0."""
    weight = (amount+4) >> 3
    def lane(word):
        return (word | (word << 16)) & 0x7e0f81f
    result = (lane(bg) + ((lane(fg)-lane(bg))*weight >> 5)) & 0x7e0f81f
    return (result | result >> 16) & 0xffff


def water_states(row, dark, ivory, gray):
    # Red, five intermediate levels, yellow, nine intermediate levels, green, unknown.
    red, gold, green = (row[k] for k in ('RED', 'GOLD', 'WATER'))
    levels = [red] + [mix565(gold, red, n*255//6) for n in range(1,6)] + [gold]
    levels += [mix565(green, gold, n*255//10) for n in range(1,10)] + [green, row['SUB']]
    for water in levels:
        air = mix565(water, row['PANEL'], 66 if dark else 43)
        bottom = mix565(0x1123, water, 31) if ivory else row['PAPER'] if dark else gray
        yield water, air, mix565(water, air, 124), bottom


def generate(path):
    designs = targets()
    def words(row):
        return "{" + ",".join(f"0x{v:04x}" for v in row) + "}"
    # A single ROM row per saved adjustment. No interpolation or RGB888 on the MCU.
    tables = []
    water = []
    offsets = []
    for theme in THEMES:
        offsets.append(f"[SOLIS_{theme}]={len(tables)}")
        ivory = theme == "CLAY"
        for index in range(1 if ivory else 49):
            b, g = divmod(index, 7)
            if ivory:
                row = dict(zip(ROLES, IVORY, strict=True))
            else:
                row = {role: nearest(adjusted(rgb, b, g)) for role, rgb in designs[theme].items()}
            tables.append(words(row.values()))
            dark = THEMES.index(theme) >= THEMES.index('GRAPHITE')
            gray = rounded(adjusted((24,24,24), b, g))
            water.append("{" + ",".join(map(words, water_states(row, dark, ivory, gray))) + "}")
    path.write_text("\n".join([
        "static const uint16_t base565[SOLIS_THEMES]={" + ",".join(offsets) + "};",
        "static const uint16_t palette565[][COUNT]={", ",\n".join(tables), "};",
        "#if !SOLIS_DEV_MODE",
        "static const uint16_t water565[][18][4]={", ",\n".join(water), "};",
        "#endif", ""
    ]))


if __name__ == '__main__':
    generate(Path(sys.argv[1]))
