"""Build the offline LVGL demo with Zig 0.13.0, using the same SDK as sim.py."""
import concurrent.futures
import os
from pathlib import Path
import subprocess
import sys

here = Path(__file__).resolve().parent
fw = here.parent
os.chdir(fw)
sys.path.insert(0, str(fw))
from home_icons import write_icons
from home_fonts import write_home_fonts

sdk = Path(os.environ.get("SOLIS_SDK", "~/Downloads/LBDZ_300W_APP_OpenPt")).expanduser().resolve() / "LBDZ_APP_300W"
lv = sdk / "LVGL/GUI/lvgl"
fonts = sdk / "LVGL/src/generated/guider_fonts"
out = fw / "build/web"
out.mkdir(parents=True, exist_ok=True)
if not lv.is_dir():
    sys.exit("Set SOLIS_SDK to the OpenPt directory")
os.environ["ZIG_LOCAL_CACHE_DIR"] = str(out / "cache")
write_icons(out / "home_icons.h")
write_home_fonts(sdk, out / 'home_fonts.h')
for script, header in [("theme_font.py", "picker_font.h"), ("fit565.py", "palette565.h")]:
    subprocess.run([sys.executable, script, out / header], check=True)

cc = ["zig", "cc", "-target", "wasm32-wasi", "-Oz", "-DNDEBUG", "-ffunction-sections", "-fdata-sections"]
includes = [lv, lv.parent, lv / "src", sdk / "LVGL/src/custom", sdk / "src"]
base = ["-DSIM", "-DLV_CONF_INCLUDE_SIMPLE", *("-I"+str(p) for p in includes)]
app = ["-DSOLIS_SIM", "-DSOLIS_WEB", "-DSOLIS_DEV_MODE=0", "-Isrc", "-Isim", "-I"+str(out),
       "-include", "sim/common.h", "-include", "input_ctrl.h", "-Wno-implicit-function-declaration",
       "-Wno-int-conversion"]
for name in ["api", "inc", "LVGL/src/generated", "Component/BQ40Z80", "Component/BatterySOC",
             "../middlewares/3rd_party/fatfs/source"]:
    app.append("-I"+str(sdk/name))

core = [p for p in lv.glob("src/**/*.c") if p.name != "lv_fs_fatfs.c"]
core += [*fonts.glob("lv_font_OPPO_*.c"), fonts/"lv_font_CJK_10.c"]
sources = [p for p in Path("src").glob("*.c") if p.name != "main.c"]
sources += [sdk/"src/custom_icons.c", sdk/"src/language.c", sdk/"Component/BQ40Z80/bq_cat_icons.c",
            fonts/"lv_font_SourceHanSerifSC_Regular_20.c", here/"hardware.c", here/"demo.c"]

def compile_one(pair):
    src, flags = pair
    obj = out/(src.name+".o")
    subprocess.run([*cc, *base, *flags, "-w", "-c", src, "-o", obj], check=True)
    return obj

with concurrent.futures.ThreadPoolExecutor(6) as pool:
    objects = list(pool.map(compile_one, [(p, []) for p in sorted(core)] + [(p, app) for p in sorted(sources)]))
subprocess.run([*cc, "-mexec-model=reactor", *objects, "-Wl,--strip-all", "-o", out/"solis.wasm"], check=True)
