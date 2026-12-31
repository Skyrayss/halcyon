#!/usr/bin/env bash
# Start Halcyon (PolyStrata serve + our engine) from the repository root.
#
#   ./start-halcyon.sh                              # GSQ profile, port 8081
#   HALCYON_CFG=config/strata-ud-q2_k_xl.json ./start-halcyon.sh   # UD profile
#   HALCYON_MODELS=/models ./start-halcyon.sh
#   HALCYON_PORT=8080 TOKENIZER=/path/to/tokenizer ./start-halcyon.sh
#
# The engine directory is movable: everything is resolved from this script's
# own location; the only external input is the model directory (one line in
# config/models_dir.txt).
set -u
H="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
P="${HALCYON_PORT:-8081}"
CFG="${HALCYON_CFG:-config/strata-halcyon.json}"
case "$CFG" in /*) ;; *) CFG="$H/$CFG" ;; esac

# already running?
if curl -s --noproxy '*' -m 2 "http://127.0.0.1:${P}/health" 2>/dev/null | grep -q '"loaded": *true'; then
  echo "halcyon already running on ${P}"
  exit 0
fi
if ss -ltn 2>/dev/null | grep -q ":${P} "; then
  echo "port ${P} is already in use:"; ss -ltnp 2>/dev/null | grep ":${P} " | head -2; exit 1
fi

# context tier (512K=524288 / 256K=262144 / 128K=131072)
CTXFILE="$H/config/context.txt"
[ -f "$CTXFILE" ] || echo 524288 > "$CTXFILE"
CTX=$(tr -d ' \n' < "$CTXFILE")
[ -z "$CTX" ] && CTX=524288

# render the run config from its template (@HOME@ -> $H, @MODELS@ -> models_dir.txt)
python3 "$H/render-config.py" --cfg "$CFG" ${HALCYON_MODELS:+"$HALCYON_MODELS"} >/dev/null || exit 1
CTX="$CTX" CFG="$CFG" python3 - <<'PY'
import json, os
p = os.environ["CFG"]
d = json.load(open(p))
ctx = int(os.environ["CTX"])
d["context"] = ctx
a = d["args"]
if "--max-context" in a:
    a[a.index("--max-context") + 1] = str(ctx)
else:
    a += ["--max-context", str(ctx)]
json.dump(d, open(p, "w"), ensure_ascii=False, indent=2)
PY

if [ ! -x "$H/terminal/engine-poly/strata-poly" ]; then
  echo "engine binary not found: $H/terminal/engine-poly/strata-poly (build it per HALCYON.md)" >&2
  exit 1
fi
TOKENIZER="${TOKENIZER:-$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1])).get("tokenizer",""))' "$CFG")}"
if [ -z "$TOKENIZER" ] || [ ! -d "$TOKENIZER" ]; then
  echo "tokenizer directory not found: $TOKENIZER (set TOKENIZER=...)" >&2
  exit 1
fi
mkdir -p "$H/runtime"
echo "config: $CFG  context: $CTX  models: $(cat "$H/config/models_dir.txt")"

cd "$H/terminal" || exit 1
exec python3 -u -m serve.server --engine strata --config "$CFG" \
  --host "${HALCYON_HOST:-127.0.0.1}" --port "$P" --tokenizer "$TOKENIZER"
