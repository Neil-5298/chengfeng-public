#!/usr/bin/env bash
# 一键构建三模块, 用于重构基线验证. 任一失败即非零退出.
# 注: pipefail 必需 —— 否则 `cmake --build | tail` 的退出码取自 tail(恒 0),
#     会把编译失败误报为 [OK]。
set -uo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
QT="${QT_DIR:-/opt/Qt/6.8.3/gcc_64}"
export PATH="$QT/bin:$PATH"
JOBS="${JOBS:-4}"
rc=0
for m in server client backtest; do
  echo "========== BUILD $m =========="
  if [ ! -f "$ROOT/$m/build/CMakeCache.txt" ]; then
    cmake -S "$ROOT/$m" -B "$ROOT/$m/build" -DCMAKE_PREFIX_PATH="$QT" -DCMAKE_BUILD_TYPE=Release >/dev/null 2>&1 || { echo "[$m] configure FAILED"; rc=1; continue; }
  fi
  if cmake --build "$ROOT/$m/build" -j"$JOBS" 2>&1 | tail -3; then
    echo "[$m] OK"
  else
    echo "[$m] BUILD FAILED"; rc=1
  fi
done
exit $rc
