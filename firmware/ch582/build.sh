#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
archive=${CH583_EVT:-"$HOME/Downloads/WeActStudio.WCH-BLE-Core-master/SDK/CH583EVT.ZIP"}
prefix=${CROSS_COMPILE:-"$HOME/.platformio/packages/toolchain-riscv32-esp/bin/riscv32-esp-elf-"}
python3 - "$archive" <<'PY'
import hashlib, pathlib, sys, zipfile
path=pathlib.Path(sys.argv[1])
if hashlib.sha256(path.read_bytes()).hexdigest() != '808dee95858e476067beffed269fe3b19b92df70bcdb4291183ff9e3c1c74f4d':
    sys.exit('Expected WeAct CH583EVT SDK with BLE V1.5. Check README.')
with zipfile.ZipFile(path) as sdk:
    for name in sdk.namelist():
        if name.startswith(('EVT/EXAM/BLE/HAL/', 'EVT/EXAM/BLE/LIB/', 'EVT/EXAM/SRC/')):
            sdk.extract(name,'build')
PY
sdk=build/EVT/EXAM
src=$sdk/SRC
ble=$sdk/BLE
flags=(-march=rv32imac_zicsr_zifencei -mabi=ilp32 -Os -ffunction-sections -fdata-sections
       -fno-strict-aliasing -msmall-data-limit=0 -DINT_SOFT -DBLE_SNV=0 -DCLK_OSC32K=0
       -DSEALED_SCALE="${SEALED_SCALE:-0}" -DSEALED_CELLS="${SEALED_CELLS:-0}"
       -DBLE_BUFF_MAX_LEN=104 -DBLE_MEMHEAP_SIZE=10240 -DPERIPHERAL_MAX_CONNECTION=2 -DCENTRAL_MAX_CONNECTION=1
       -I"$src/StdPeriphDriver/inc" -I"$src/RVMSIS" -I"$ble/HAL/include" -I"$ble/LIB")
mkdir -p build/obj
objs=()
for f in "$src"/Startup/startup_CH583.S "$src"/RVMSIS/*.c "$src"/StdPeriphDriver/CH58x_{adc,clk,flash,gpio,i2c,pwr,sys}.c "$ble"/HAL/{MCU,RTC,SLEEP}.c; do
    obj=build/obj/$(basename "$f").o
    "${prefix}gcc" "${flags[@]}" -c "$f" -o "$obj"
    objs+=("$obj")
done
mono=$(python3 ../mono_source.py)
flags+=("-I$mono")
"${prefix}gcc" "${flags[@]}" -c "$mono/monocypher.c" -o build/obj/mono.o
objs+=(build/obj/mono.o)
roles=(battery receiver host host-phone)
case "${1:-}" in
    "") ;;
    phone-bench|dual-bench) roles=("$1") ;;
    *) echo "usage: $0 [phone-bench|dual-bench]" >&2; exit 2 ;;
esac
for role in "${roles[@]}"; do
    out=build/$role
    source=$role.cpp
    cppflags=("${flags[@]}")
    if [[ $role == host-phone || $role == dual-bench ]]; then
        source=host.cpp
        cppflags+=(-DSOLIS_RX_PHONE=1)
    fi
    if [[ $role == dual-bench ]]; then
        [[ ${SOLIS_BENCH_NAME:-} =~ ^LABMS-[A-Z0-9]{6}[0-9]{5}$ ]] || { echo "Set SOLIS_BENCH_NAME to the full test pack name" >&2; exit 2; }
        cppflags+=(-DSOLIS_RX_DUAL_BENCH=1 "-DSOLIS_BENCH_NAME=\"$SOLIS_BENCH_NAME\"")
    fi
    "${prefix}g++" "${cppflags[@]}" -std=c++17 -fno-exceptions -fno-rtti -fno-threadsafe-statics -Wall -Wextra -Werror -c "$source" -o "$out.o"
    "${prefix}gcc" "${flags[@]}" -nostartfiles -T"$src/Ld/Link.ld" -Wl,--gc-sections,-Map="$out.map" \
        "${objs[@]}" "$out.o" -Wl,--start-group "$ble/LIB/LIBCH58xBLE.a" "$src/StdPeriphDriver/libISP583.a" -lc -lgcc -Wl,--end-group -o "$out.elf"
    "${prefix}size" "$out.elf"
    "${prefix}objcopy" -O binary "$out.elf" "$out.bin"
    "${prefix}objcopy" -O ihex "$out.elf" "$out.hex"
done
sums=build/SHA256SUMS
if [[ -n ${1:-} ]]; then sums=build/$1.sha256; fi
for role in "${roles[@]}"; do shasum -a 256 "build/$role.bin"; done > "$sums"
cat "$sums"
