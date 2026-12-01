#!/bin/bash
# frank-xcom — flash the board with nobody at it: ./flash.sh [BENCH_BOARD] [image.uf2]
#   BENCH_BOARD: the name in ~/.config/frank/bench.yaml (default PGA, an M2 board)
# The console is on the debug probe's UART: "~BOOT~" there reboots into BOOTSEL,
# which comes up on the native USB port (cabled to this machine); then
# picotool load -v -x by the board's serial. If the UART never answers,
# frank flash (its CDC console, then the boot ROM's reboot over SWD; writes nothing).
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
cd "$(dirname "$0")"
BOARD=$(echo "${1:-PGA}" | tr a-z A-Z)
IMG=${2:-$(ls -t build-m2/*.uf2 2>/dev/null | head -1)}
[ -f "$IMG" ] || { echo "no image: ./build.sh M2" >&2; exit 1; }
SDK=${FRANK_SDK:-frank-sdk}
PY="$SDK/mcp/.venv/bin/python"
SER=$("$PY" -c "from frank_mcp.bench import board_cfg; print(board_cfg('$BOARD')['serial'])")

in_bootsel() { picotool info --ser "$SER" >/dev/null 2>&1; }

if ! in_bootsel; then
    "$PY" - "$BOARD" <<'EOF'
import sys, time, serial
from frank_mcp.bench import board_cfg, uart_port
port = uart_port(board_cfg(sys.argv[1]))
if not port:
    sys.exit("no probe UART")
# again and again for 40 s: a firmware that is booting (or boot-looping)
# reads its console only part of the time
with serial.Serial(port, 115200, timeout=0.05, write_timeout=2) as s:
    end, seen = time.time() + 40, b""
    while time.time() < end and b"BOOTSEL" not in seen:
        s.write(b"~BOOT~")
        seen = (seen + s.read(4096))[-4096:]
        time.sleep(0.2)
print(f"~BOOT~ on {port}: " + ("answered" if b"BOOTSEL" in seen else "no answer"))
EOF
    for _ in $(seq 1 15); do in_bootsel && break; sleep 2; done
fi
if in_bootsel; then
    picotool load -v -x "$IMG" --ser "$SER" 2>&1 | tr '\r' '\n' | grep -v "^Loading\|^Verifying\|^$" | tail -2
else
    echo "the UART did not answer: frank flash"
    exec "$SDK/mcp/.venv/bin/frank" flash "$BOARD" "$IMG"
fi
