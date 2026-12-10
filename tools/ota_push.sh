#!/bin/bash
# Push yoRadio-S31-5inch-OTA-firmware.bin to the radio over WiFi, wait for the reboot, check the version.
# usage: tools/ota_push.sh [ip]
IP=${1:-yoradio-s31.local}   # or the radio's IP address
cd "$(dirname "$0")/.." || exit 1
BIN=yoRadio-S31-5inch-OTA-firmware.bin
WANT=$(sed -n 's/.*BUILD_STAMP "\(.*\)".*/\1/p' src/core/buildstamp.h)
OLD=$(curl -s -m 5 "http://$IP/get?health=1" | python3 -c "import json,sys;print(json.load(sys.stdin)['fw'])" 2>/dev/null)
echo "radio: ${OLD:-not answering}  ->  pushing build $WANT ($(stat -c %s $BIN) bytes)"
[ -z "$OLD" ] && exit 2
curl -s -m 180 -F updatetarget=fw -F "update=@$BIN;filename=$BIN" "http://$IP/update" -o "${TMPDIR:-/tmp}/ota_reply.txt" -w "upload: HTTP %{http_code} in %{time_total}s\n"
grep -qi "fail\|error" "${TMPDIR:-/tmp}/ota_reply.txt" && { echo "radio says:"; cat "${TMPDIR:-/tmp}/ota_reply.txt"; exit 3; }
for i in $(seq 1 60); do
  sleep 2
  FW=$(curl -s -m 3 "http://$IP/get?health=1" | python3 -c "import json,sys;print(json.load(sys.stdin)['fw'])" 2>/dev/null)
  if [ -n "$FW" ] && [[ "$FW" == *"$WANT"* ]]; then echo "running $FW after $((i*2)) s"; exit 0; fi
done
echo "new version not seen after 120 s (last answer: ${FW:-none})"; exit 4
