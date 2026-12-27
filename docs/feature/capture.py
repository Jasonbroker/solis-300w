"""Export only the original, 480x320 LVGL frames used by the offline guide."""
from pathlib import Path
from subprocess import check_output, run
from tempfile import TemporaryDirectory
import sys

from PIL import Image

here = Path(__file__).resolve().parent
binary = here.parents[1] / 'firmware/build/host/next-B/sim-release'
catalog = (here / 'index.html').read_text().split('<script>', 1)[1].split('const $=', 1)[0]
ids = check_output(['node', '-'], input=catalog + '\nconsole.log([...pages.keys()].join(" "))',
                   text=True).split()
assert len(ids) == len(set(ids)) and all(i.replace('-', '').isalnum() for i in ids)
with TemporaryDirectory() as work:
    preview = Path(work) / 'preview'
    preview.mkdir()
    run([binary, '--meter'], cwd=work, check=True, stdout=sys.stderr)
    for key in ids:
        dest = here / 'frames' / (key + '.png')
        with Image.open(preview / ('day-' + key + '.ppm')) as raw:
            assert raw.size == (480, 320) and raw.mode == 'RGB'
            if '--update' in sys.argv:
                dest.parent.mkdir(exist_ok=True)
                raw.save(dest)
            with Image.open(dest) as saved:
                assert saved.size == raw.size and raw.tobytes() == saved.tobytes(), key
print(len(ids), 'LVGL frames match every pixel, and all route targets are present')
