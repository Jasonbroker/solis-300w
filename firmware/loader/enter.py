"""Enter Next BL over USB without sending an image or accessing a disk."""
import argparse
import re
import send


def enter(serial, check):
    send.require(re.fullmatch('[0-9A-F]{12}', serial), 'Expected device serial')
    app = send.find(serial, send.APP)
    send.require(app is not None and send.find(serial, send.BOOT) is None,
                 'Expected a running Next BL app with USB debugging enabled')
    slot, token = send.app_state(app)
    send.require(token, 'Busy: boot not confirmed, transfer active or older firmware interlock')
    if check:
        print('Ready', serial, 'active', 'AB'[slot], 'target', 'AB'[slot ^ 1])
        return
    boot = send.request_loader(serial, app, token)
    send.require(send.boot_state(boot, slot ^ 1) == (0, 0, 0), 'Not waiting at frame zero')
    print('Next BL', serial, 'target', 'AB'[slot ^ 1], 'waiting, no firmware sent')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--serial', required=True)
    action = parser.add_mutually_exclusive_group(required=True)
    action.add_argument('--check', action='store_true', help='Check only, no reboot')
    action.add_argument('--enter', action='store_true', help='Reboot once into Next BL')
    args = parser.parse_args()
    try:
        enter(args.serial, args.check)
    except (ValueError, TimeoutError, OSError) as exc:
        parser.exit(1, f'Next BL: {exc}\n')
