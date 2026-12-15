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


def targets():
    source = (ROOT/'src/screen_C_ui.c').read_text()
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


def generate(path):
    rows = {}
    designs = targets()
    for theme, colors in designs.items():
        for role, rgb in colors.items():
            values = [adjusted(rgb, b, g) for b in range(7) for g in range(7)]
            rows[theme, role] = [nearest(v)-rounded(v) for v in values]
    offsets = sorted({x for row in rows.values() for x in row})
    # Store two corrections per byte. Keep the full reference in host tests only.
    if len(offsets) > 16 or any(abs(x) > 32767 for x in offsets):
        raise ValueError("Palette exceeds the 4-bit correction table")
    lines = ["static const int16_t offsets565[]={" + ",".join(map(str, offsets)) + "};",
             "static const uint8_t fixes565[SOLIS_THEMES][COUNT][25]={"]
    reference = ["#ifdef SOLIS_SIM", "static const uint16_t expected565[SOLIS_THEMES][COUNT][49]={"]
    for (theme, role), row in rows.items():
        indices = [offsets.index(d) for d in row] + [0]
        packed = [lo | hi << 4 for lo, hi in zip(indices[::2], indices[1::2])]
        prefix = f" [SOLIS_{theme}][{role}]="
        lines.append(prefix + "{" + ",".join(map(str, packed)) + "},")
        rgb = designs[theme][role]
        words = [nearest(adjusted(rgb, b, g)) for b in range(7) for g in range(7)]
        reference.append(prefix + "{" + ",".join(map(str, words)) + "},")
    path.write_text("\n".join(lines + ["};"] + reference + ["};", "#endif", ""]))


if __name__ == '__main__':
    generate(Path(sys.argv[1]))
