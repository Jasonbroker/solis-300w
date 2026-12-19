#!/bin/sh
set -eu
cd "$(dirname "$0")"
mkdir -p build
usb=/opt/homebrew/opt/libusb
/usr/bin/clang -Wall -O2 ../../firmware/usb_iap.c -I"$usb/include/libusb-1.0" \
  "$usb/lib/libusb-1.0.a" -framework IOKit -framework CoreFoundation -framework Security \
  -o build/usb_iap
