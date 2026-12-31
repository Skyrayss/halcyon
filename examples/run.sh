#!/usr/bin/env bash
# Start Halcyon from the repository root. Prefer ./start-halcyon.sh (it renders
# config/halcyon.json from config/halcyon.json.tpl and reads config/models_dir.txt).
# This wrapper stays for compatibility:
#   MODELS=/path/to/models ./examples/run.sh
set -euo pipefail
HERE="$(cd "$(dirname "$0")/.." && pwd)"
exec "$HERE/start-halcyon.sh" "$@"
