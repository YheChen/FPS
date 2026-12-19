#!/usr/bin/env bash
# Local convenience wrapper. CI passes its existing build to package.py.
set -euo pipefail
cd "$(dirname "$0")/.."
cmake --preset release -DFPS_BUILD_CLIENT=ON -DFPS_PACKAGE_CLIENT=ON
cmake --build --preset release --config Release --target fps_client fps_server --parallel
exec python3 scripts/package.py --build build/release "$@"
