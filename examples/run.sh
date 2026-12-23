#!/usr/bin/env bash
# 启动 Halcyon（PolyStrata serve + 我们的引擎）。先按 HALCYON.md 编好 engine/build/strata-poly。
# 用法:
#   CONFIG=/path/to/strata_turbo.json TOKENIZER=/path/to/tokenizer ./examples/run.sh
# 或先把 examples/strata_turbo.example.json 复制一份改成你的路径/密钥，然后:
#   cp examples/strata_turbo.example.json /path/to/strata_turbo.json
set -euo pipefail

HERE="$(cd "$(dirname "$0")/.." && pwd)"
CONFIG="${CONFIG:-$HERE/examples/strata_turbo.example.json}"
TOKENIZER="${TOKENIZER:-/path/to/tokenizer}"
PORT="${PORT:-8081}"
HOST="${HOST:-127.0.0.1}"

cd "$HERE/terminal"
exec python3 -u -m serve.server --engine strata --config "$CONFIG" \
  --host "$HOST" --port "$PORT" --tokenizer "$TOKENIZER"
