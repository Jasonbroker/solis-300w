"""Replay the ordinary V7 and standalone CH582F images, no USB or board access."""
import hashlib
from pathlib import Path
import sys
import test_bms_link
import test_channel_limits
import test_phone
import test_thermal_delivery

if __name__=='__main__':
    sys.path.insert(0,str(Path('../tools/pd300').resolve()))
    from flash import firmware
    image=Path('build/beta-services-release/publish/APP.BIN')
    firmware(image,hashlib.sha256(image.read_bytes()).hexdigest())
    test_bms_link.check(None)
    test_thermal_delivery.check(None)
    test_channel_limits.check(None)
    test_phone.decode(test_phone.receiver(None,test_phone.board(None)))
