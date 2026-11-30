#!/bin/bash
# Copies the WebAssembly builds next to the page and stamps the build into version.txt.
# CMS_HTML: where cryptominisat5.js/.wasm are (default: ../../sat_solvers/cryptominisat/html)
set -euo pipefail
cd "$(dirname "$0")"
cp ../build-wasm/grainofsalt.js ../build-wasm/grainofsalt.wasm .
cms=${CMS_HTML:-../../sat_solvers/cryptominisat/html}
cp "$cms/cryptominisat5.js" "$cms/cryptominisat5.wasm" .
dirty=$(git diff --quiet HEAD -- .. 2>/dev/null || echo "-dirty")
echo "$(git rev-parse --short HEAD)$dirty-$(date +%Y%m%d%H%M%S)" > version.txt
