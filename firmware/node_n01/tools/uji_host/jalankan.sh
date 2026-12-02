#!/bin/bash
# Uji logika v1.0.5 di host (Linux/WSL, gcc). Pemakaian:
#   tools/uji_host/jalankan.sh <folder cJSON (berisi cJSON.c)> <folder IRCMD kartu> [firmware v1.0.4 untuk pembanding]
# Contoh: tools/uji_host/jalankan.sh managed_components/espressif__cjson/cJSON ../KARTU_SD/NODE_A_N01/IRCMD
# Stub di host TIDAK membuktikan perilaku FreeRTOS, esp-mqtt, RMT, FatFs, atau NVS sebenarnya.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
FW=$(cd "$HERE/../.." && pwd)              # akar a03fw_X
J=$(cd "$1" && pwd); KD=$(cd "$2" && pwd); OLD=${3:-}
OUT=$(mktemp -d)
C=$FW/main
F="-std=gnu11 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -I $HERE/stub -I $C/core -I $C/board -I $J"
cd "$HERE"
gcc $F -Dfile_exists=util_file_exists -c $C/core/util.c -o $OUT/util_fe.o
echo "#### R0 + R1 (actuate.c)"
gcc $F -o $OUT/uji_actuate uji_actuate.c $OUT/util_fe.o stub/stub_rtos.c $J/cJSON.c -lm
$OUT/uji_actuate
echo; echo "#### R2 (secret.c)"
gcc $F -include stub/secret_redirect.h -c $C/core/secret.c -o $OUT/secret.o
gcc $F -o $OUT/uji_secret uji_secret.c $OUT/secret.o $OUT/util_fe.o stub/stub_rtos.c
mkdir -p $OUT/sd
TEMPL=$(ls $KD/../SECRET.TXT 2>/dev/null || true)
$OUT/uji_secret $OUT/sd $TEMPL
echo; echo "#### F7 (board_adapter_present A dan B)"
if [ -d "$FW/../a03fw_A" ] && [ -d "$FW/../a03fw_B" ]; then ROOT2=$(mktemp -d); ln -s "$(cd $FW/../a03fw_A && pwd)" $ROOT2/A; ln -s "$(cd $FW/../a03fw_B && pwd)" $ROOT2/B; ln -s "$HERE" $ROOT2/uji_host; bash uji_adapter.sh $ROOT2 $OUT
else echo "(lewati: butuh folder a03fw_A dan a03fw_B berdampingan)"; fi
echo; echo "#### CONFIG.TXT kartu dibaca config.c varian ini (cfg harus sama dengan v1.0.4)"
NODEDIR=$(cd "$KD/.." && pwd)
gcc -std=gnu11 -w -I $HERE/stub -I $C/core -I $C/board -include stub/secret_redirect.h -o $OUT/uji_cfg uji_config.c $C/core/config.c $C/core/util.c stub/stub_rtos.c
$OUT/uji_cfg $NODEDIR || echo "(CONFIG kartu ini mungkin untuk varian lain)"
echo; echo "#### F1 (simulasi tangkapan IR terhadap file di kartu)"
SIMF="-DSTUB_CUSTOM_RECEIVE -DSTUB_CUSTOM_WAITING -DSTUB_CUSTOM_DELAY -Wno-unused-variable -Wno-unused-function"
gcc $F $SIMF -DIRRAW_SRC="\"$C/core/irraw.c\"" -o $OUT/uji_irsim uji_irsim.c $OUT/util_fe.o stub/stub_rtos.c -lm
$OUT/uji_irsim $KD
if [ -n "$OLD" ]; then
  echo; echo "#### F1 pembanding: irraw.c v1.0.4"
  gcc $F $SIMF -I $OLD/main/core -DIRRAW_SRC="\"$OLD/main/core/irraw.c\"" -o $OUT/uji_irsim_old uji_irsim.c $OUT/util_fe.o stub/stub_rtos.c -lm
  $OUT/uji_irsim_old $KD
fi
rm -rf $OUT
