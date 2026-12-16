#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# bench_betaflight.sh — T-016 (AUDIT-006 A-005): воспроизводимый betaflight bench.
#
# Только Linux x86_64 (MT_FC_BACKEND=betaflight; см. CMakeLists.txt/ADR-025).
# Скрипт выполняет:
#   1) configure/build betaflight-сборки (bf-src + патч-сет + fc_sitl_bf + mt_sim);
#   2) запуск bench-теста test_fc_sitl_bf_bench (строки BENCH ... us/tick);
#   3) 60-секундный прогон mt_sim (hover_bf, 480000 тиков) с замером wall time
#      и последующей проверкой hash-лога по golden (run_determinism.py).
#
# Переменные окружения:
#   MT_BENCH_BUILD_DIR — каталог сборки (по умолчанию build/linux-bf-bench);
#   MT_BENCH_JOBS      — параллельность сборки (по умолчанию 4);
#   MT_BENCH_CC        — C-компилятор (по умолчанию gcc).
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${MT_BENCH_BUILD_DIR:-$ROOT/build/linux-bf-bench}"
JOBS="${MT_BENCH_JOBS:-4}"
CC_BIN="${MT_BENCH_CC:-gcc}"
PYTHON_BIN="${PYTHON:-python3}"

echo "== bench env =="
uname -srm
"$CC_BIN" --version | head -n 1
cmake --version | head -n 1
echo "nproc=$(nproc 2>/dev/null || echo unknown)"
if [ -r /proc/cpuinfo ]; then
    grep -m 1 'model name' /proc/cpuinfo || true
fi

echo "== configure (MT_FC_BACKEND=betaflight) =="
cmake -S "$ROOT" -B "$BUILD_DIR" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_C_COMPILER="$CC_BIN" \
    -DMT_FC_BACKEND=betaflight \
    -DPython3_EXECUTABLE="$(command -v "$PYTHON_BIN")"

echo "== build =="
cmake --build "$BUILD_DIR" -j "$JOBS"

echo "== bench fc_step (test_fc_sitl_bf_bench) =="
"$BUILD_DIR/test_fc_sitl_bf_bench"

echo "== bench mt_sim hover_bf 60 s (wall time) =="
TMP_DIR="$(mktemp -d)"
trap 'rm -rf "$TMP_DIR"' EXIT
START_NS="$(date +%s%N)"
"$BUILD_DIR/mt_sim" --headless \
    --replay "$ROOT/tests/replays/hover_bf.mtreplay" \
    --scenario hover_bf \
    --out "$TMP_DIR/hover_bf.bench.hashes" \
    --platform bench-linux
END_NS="$(date +%s%N)"
awk -v s="$START_NS" -v e="$END_NS" \
    'BEGIN { printf "BENCH mt_sim hover_bf: %.3f s wall (480000 ticks, 4801 hashes)\n", (e - s) / 1e9 }'

echo "== verify hover_bf hash-log against golden =="
"$PYTHON_BIN" "$ROOT/scripts/run_determinism.py" \
    --sim "$BUILD_DIR/mt_sim" \
    --replay "$ROOT/tests/replays/hover_bf.mtreplay" \
    --golden "$ROOT/tests/determinism/golden/hover_bf.hashes" \
    --workdir "$TMP_DIR/det_hover_bf" \
    --scenario hover_bf
