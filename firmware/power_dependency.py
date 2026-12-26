"""Use one V7 SDK interface for both libraries. No fallback between backends."""
import hashlib
import json
from pathlib import Path
import re
import subprocess


def tokens(path):
    code = path.read_text(encoding='utf-8-sig')
    code = re.sub(r'/\*.*?\*/|//[^\n]*', ' ', code, flags=re.S)
    return re.findall(r'\w+|[^\s\w]', code)


def api_digest(folder):
    # The public package carries a digest of declarations, not the SDK headers.
    declarations = {p.name: tokens(p) for p in sorted(folder.glob('*.h'))}
    if len(declarations) != 19:
        raise ValueError('Expected all 19 OpenPt V7 headers')
    return hashlib.sha256(json.dumps(declarations, sort_keys=True).encode()).hexdigest()


def beta_library(package, api, prefix, scheduled=False, bq_profile=False, bq_paced=False, services=False):
    manifest = json.loads((package/'manifest.json').read_text())
    if manifest['abi'] != 3 or manifest['target'] != 'AT32F435ZMT7-m4f-hard-short-enums':
        raise ValueError('Incompatible Power Core package, expected V7 ABI 3')
    lib = package/'libsolis_power.a'
    headers = sorted((package/'include').glob('*.h'))
    expected = api_digest(package/'include') if headers else manifest['api_sha256']
    if api_digest(api) != expected:
        raise ValueError('OpenPt and Power Core declarations differ')
    files = [lib, *headers]
    hashes = {str(p.relative_to(package)):hashlib.sha256(p.read_bytes()).hexdigest() for p in files}
    if hashes != manifest['files']:
        raise ValueError('Modified Power Core dependency')
    if subprocess.check_output([prefix+'ar','t',lib], text=True).splitlines() != ['spc.o']:
        raise ValueError('Unexpected Power Core archive')
    exported = subprocess.check_output([prefix+'nm','-g','--defined-only',lib], text=True)
    entries = re.findall(r'^[0-9a-f]+ ([A-Z]) (.+)$', exported, re.M)
    if bq_paced and not bq_profile:
        raise ValueError('Paced BQ requires the diagnostic interface')
    if bq_profile and not scheduled:
        raise ValueError('BQ profiling requires scheduled sampling')
    if scheduled:
        extensions = ['solis_sw6306_sample:1']
        if bq_profile:
            extensions.append('solis_bq_trace:1')
        imports = subprocess.check_output([prefix+'nm','-u',lib], text=True).split()
        if bq_paced:
            extensions.append('solis_bq_paced:1')
        if services:
            extensions.extend(['power_acquisition:2','port_limits:1','port_policy:2','charge_table:1','i2c4_cycle_delay:1'])
            header=Path(__file__).parent/'service/power_api.h'
            if not bq_paced or manifest.get('contract_sha256')!=hashlib.sha256(header.read_bytes()).hexdigest():
                raise ValueError('Acquisition API mismatch')
            for name in ('power_read','power_execute','power_strategy','power_detail_read','power_config_write','power_limits','power_policy','power_profiles','power_registers','power_charge_table'):
                entries.remove(('T',name))
        if any((name in imports) != bq_paced for name in ('solis_bq_operation','solis_bq_detail_open')):
            raise ValueError('Mismatched BQ sampling callbacks')
        if ('solis_bq_trace' in imports) != bq_profile:
            raise ValueError('Mismatched BQ trace callback')
        if (manifest.get('extensions')!=extensions or
                ('T','solis_sw6306_sample') not in entries):
            raise ValueError('Scheduled sampling requires grouped ADC v1')
        entries.remove(('T','solis_sw6306_sample'))
    # Pin the complete V7 name set, including entries this application never calls.
    inventory = ''.join(n+'\n' for n in sorted(name for _,name in entries))
    if (hashlib.sha256(inventory.encode()).hexdigest() !=
            '4001cfb18e0a6f5799e7d1e46db49760970e208c1eb354e1a8cc740d756e75a4' or
            sum(kind=='T' for kind,_ in entries)!=360 or
            not {'g_soc','g_battery','app_uid_verify_check','sw6306_read_adc'} <= {n for _,n in entries}):
        raise ValueError('Incomplete V7 interface')
    names = subprocess.check_output([prefix+'nm','--defined-only',lib], text=True)
    if any(not re.fullmatch('pc_[0-9a-f]+', n) for n in re.findall(r'^[0-9a-f]+ [a-z] (.+)$', names, re.M)):
        raise ValueError('Unmasked local symbol')
    print('Beta dependency', hashes[lib.name], flush=True)
    return lib
