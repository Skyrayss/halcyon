#!/usr/bin/env bash
# Stop Halcyon (PolyStrata server): SIGTERM, then strata-poly, wait for the port.
set -u
P="${HALCYON_PORT:-8081}"
pkill -f 'python3 -u -m serve.server' 2>/dev/null || true
sleep 1
pkill -f 'serve\.server --engine strata' 2>/dev/null || true
pkill -x strata-poly 2>/dev/null || true
for i in $(seq 1 30); do
  if ! ss -ltn 2>/dev/null | grep -q ":${P} "; then
    echo "stopped"; exit 0
  fi
  sleep 2
done
echo "stopped (port still busy?)"
ss -ltnp 2>/dev/null | grep ":${P} " | head -2
