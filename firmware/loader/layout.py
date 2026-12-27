"""Read the slot ABI from the MCU header for both linking and signing."""
from pathlib import Path
import re

def constant(name):
    source=Path(__file__).with_name('loader.h').read_text()
    value,=re.findall(r'^#define[ \t]+'+name+r'[ \t]+(0x[0-9a-fA-F]+|[0-9]+)u$',source,re.M)
    return int(value,0)

BASES=(constant('SLOT_A'),constant('SLOT_B'))
HEADER=constant('HEADER')
SLOT_LEN=constant('SLOT_LEN')
DEFAULT_SLOT='B'
if (BASES, HEADER, SLOT_LEN)!=((0x08040000,0x08200000),1024,0x19c000):
    raise ValueError('Unsupported PD300 boot ABI')

def vector(slot):
    if slot not in ('A','B'):
        raise ValueError('Unknown slot')
    return BASES['AB'.index(slot)]+HEADER
