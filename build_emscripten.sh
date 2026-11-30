#!/bin/bash
# Builds grainofsalt.wasm and the web page into html/, ready for html/rsync.sh
set -euxo pipefail
cd "$(dirname "$0")"

set +u  # emsdk_env.sh reads unset variables
source "${EMSDK:-../emsdk}/emsdk_env.sh"
set -u

mkdir -p build-wasm
cd build-wasm
emcmake cmake ..
make -j"$(nproc)"

cd ../html
npm install
npm run build
