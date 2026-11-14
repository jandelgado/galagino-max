#!/bin/sh
# Serve the remote asset bundles (romconv writes data/g/<hash>) to the
# devices: GALAGINO_ASSETS_URL in config_local.h points here.
# usage: start.sh [port]   (default 8080)
cd "$(dirname "$0")/data" || exit 1
exec python3 -m http.server "${1:-8080}"
