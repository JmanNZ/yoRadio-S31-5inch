#!/bin/bash
# Save what the radio's display shows now as PNG. usage: tools/screenshot.sh out.png [ip]
OUT=${1:-screen.png}; IP=${2:-yoradio-s31.local}
curl -s -m 30 "http://$IP:8081/" -o "$OUT.bmp" && python3 -I "$(dirname "$0")/bmp565_to_png.py" "$OUT.bmp" "$OUT" && rm -f "$OUT.bmp" && echo "$OUT"
