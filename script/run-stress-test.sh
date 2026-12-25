#!/usr/bin/env bash
# System-level stress test for hkrime-ibus:
#   Stage 1: Build & run ibus_hkrime_stress (10k+ keystrokes, 48-key bursts, focus storms, 4-thread concurrency)
#   Stage 2: Live D-Bus stress against running ibus-engine-hkrime (PID survival + RSS + latency gate)
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BUILD_DIR="${ROOT}/build"

echo "=== [Stage 1] Building & running ibus_hkrime_stress ==="
cmake --build "${BUILD_DIR}" --target ibus_hkrime_stress -j
"${BUILD_DIR}/ibus_hkrime_stress" "${HOME}/.config/ibus/hkrime"

echo "=== [Stage 2] Live D-Bus stress against running ibus-engine-hkrime ==="
PID_BEFORE="$(pgrep -f '/ibus-engine-hkrime' | head -n 1 || true)"
if [[ -z "${PID_BEFORE}" ]]; then
  echo "SKIP: ibus-engine-hkrime is not running in current session"
  exit 0
fi
RSS_BEFORE="$(awk '/VmRSS:/{print $2}' "/proc/${PID_BEFORE}/status" 2>/dev/null || echo 0)"
FD_BEFORE="$(ls -1 "/proc/${PID_BEFORE}/fd" 2>/dev/null | wc -l || echo 0)"
echo "Live ibus-engine-hkrime PID=${PID_BEFORE} RSS=${RSS_BEFORE}KB FDs=${FD_BEFORE}"

/usr/bin/python3 - << 'PYEOF'
import os, subprocess, time, concurrent.futures

addr = os.environ.get("IBUS_ADDRESS") or subprocess.check_output(["ibus", "address"], text=True).strip()
import gi
gi.require_version("Gio", "2.0")
from gi.repository import Gio, GLib

def worker(wid):
    bus = Gio.DBusConnection.new_for_address_sync(
        addr,
        Gio.DBusConnectionFlags.AUTHENTICATION_CLIENT | Gio.DBusConnectionFlags.MESSAGE_BUS_CONNECTION,
        None, None)
    lat = []
    try:
        for i in range(40):
            t0 = time.perf_counter()
            res = bus.call_sync(
                "im.hkrime.Hkrime", "/im/hkrime/Hkrime/Schemas", "im.hkrime.Hkrime.Schemas",
                "Current", None, GLib.VariantType.new("(sbb)"),
                Gio.DBusCallFlags.NO_AUTO_START, 3000, None)
            _ = res.unpack()
            lat.append((time.perf_counter() - t0) * 1000.0)
            if i % 10 == 0:
                # Adversarial invalid schema select: must NOT crash engine
                try:
                    bus.call_sync(
                        "im.hkrime.Hkrime", "/im/hkrime/Hkrime/Schemas", "im.hkrime.Hkrime.Schemas",
                        "Select", GLib.Variant("(s)", ("__nonexistent_schema_fuzz__",)),
                        GLib.VariantType.new("(sbb)"),
                        Gio.DBusCallFlags.NO_AUTO_START, 3000, None)
                except Exception:
                    pass
    finally:
        bus.close_sync(None)
    return lat

all_lat = []
with concurrent.futures.ThreadPoolExecutor(max_workers=4) as ex:
    for res in ex.map(worker, range(4)):
        all_lat.extend(res)
all_lat.sort()
p50 = all_lat[int(0.50 * (len(all_lat) - 1))]
p99 = all_lat[int(0.99 * (len(all_lat) - 1))]
print(f"[ibus-dbus-stress] calls={len(all_lat)} P50={p50:.2f}ms P99={p99:.2f}ms Max={all_lat[-1]:.2f}ms")
assert p99 < 50.0, f"D-Bus P99 too high: {p99:.2f}ms"
PYEOF

PID_AFTER="$(pgrep -f '/ibus-engine-hkrime' | head -n 1 || true)"
if [[ "${PID_BEFORE}" != "${PID_AFTER}" ]]; then
  echo "FAIL: ibus-engine-hkrime crashed/respawned! before=${PID_BEFORE} after=${PID_AFTER}"
  exit 1
fi
RSS_AFTER="$(awk '/VmRSS:/{print $2}' "/proc/${PID_AFTER}/status" 2>/dev/null || echo 0)"
FD_AFTER="$(ls -1 "/proc/${PID_AFTER}/fd" 2>/dev/null | wc -l || echo 0)"
echo "Live ibus-engine-hkrime SURVIVED PID=${PID_AFTER} RSS=${RSS_BEFORE}->${RSS_AFTER}KB FDs=${FD_BEFORE}->${FD_AFTER}"
echo "=== ALL IBUS STRESS TESTS PASSED ==="
