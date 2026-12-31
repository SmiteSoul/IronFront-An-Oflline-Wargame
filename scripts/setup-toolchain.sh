#!/usr/bin/env bash
set -euo pipefail

# Reproducible toolchain setup for sandboxes whose filesystem does NOT persist
# outside the repo (Arena-style: /tmp, /opt and ~/.local are wiped on refresh,
# and only the workspace/repo is snapshotted).
#
# Why not just install emsdk / zig and be done? In these sandboxes outbound
# network is allowlisted to a few hosts (github.com, codeload.github.com,
# api.github.com, registry.npmjs.org, pypi.org, files.pythonhosted.org).
# Normal installs fail because:
#   * emsdk downloads SDK tarballs from storage.googleapis.com (blocked), and
#     GitHub *release asset* downloads redirect to a blocked CDN (curl 35).
#   * What DOES work: git clone from github.com, codeload archives, npm, PyPI.
#
# So the WASM toolchain is assembled from npm packages (@ai-ecoverse/*, the
# "homescoop" Emscripten packaging) that run inside slicc-kernel, a WASM realm
# kernel cloned from GitHub and built locally. The SDL2 port sources the realm
# would normally download are seeded from the codeload archive instead.
#
# Everything here is idempotent and safe to re-run. Locations default to /tmp
# (ephemeral is fine: re-running this script after a wipe restores everything).
#
# After setup:
#   node --max-old-space-size=3072 scripts/build-wasm-realm.mjs
#
# Overrides: WASMTOOL, SLICC_KERNEL, SDL_PORT_DIR (see build-wasm-realm.mjs).
# Requires: node (>= 20; tested on 22), npm, git, curl, python3.

WASMTOOL="${WASMTOOL:-/tmp/wasmtool}"
SLICC_KERNEL="${SLICC_KERNEL:-/tmp/slicc-kernel}"
SDL_PORT_DIR="${SDL_PORT_DIR:-/tmp/SDL-release-2.32.10}"
SDL_VERSION="2.32.10"   # must match tools/ports/sdl2.py VERSION in the shipped emsdk
SDL_ZIP_URL="https://github.com/libsdl-org/SDL/archive/refs/tags/release-${SDL_VERSION}.zip"

command -v node >/dev/null || { echo "Error: node not found in PATH" >&2; exit 1; }
command -v npm  >/dev/null || { echo "Error: npm not found in PATH" >&2; exit 1; }
command -v git  >/dev/null || { echo "Error: git not found in PATH" >&2; exit 1; }

echo "==> npm toolchain packages into ${WASMTOOL}"
mkdir -p "${WASMTOOL}"
cd "${WASMTOOL}"
[ -f package.json ] || npm init -y >/dev/null
# wasm-emscripten pulls wasm-clang, wasm-binaryen, emscripten-cache and
# wasix-python as pinned dependencies; bash/coreutils/slicc-jsh provide the
# shell commands and the `node` command inside the realm.
npm install @ai-ecoverse/wasm-emscripten @ai-ecoverse/wasm-clang \
            @ai-ecoverse/wasm-bash @ai-ecoverse/wasm-coreutils \
            @ai-ecoverse/slicc-jsh

echo "==> slicc-kernel into ${SLICC_KERNEL}"
if [ ! -f "${SLICC_KERNEL}/dist/node.js" ]; then
  [ -d "${SLICC_KERNEL}" ] || git clone --depth 1 https://github.com/ai-ecoverse/slicc-kernel "${SLICC_KERNEL}"
  cd "${SLICC_KERNEL}"
  # build.mjs needs esbuild (kernel runtime deps are zero). --ignore-scripts
  # avoids the package "prepare" hook (slicc-install-hooks) which we don't need.
  npm install --no-save --ignore-scripts esbuild@0.28.2
  node build.mjs
else
  echo "    (dist/ already built, skipping)"
fi

echo "==> SDL ${SDL_VERSION} port sources into ${SDL_PORT_DIR}"
if [ ! -d "${SDL_PORT_DIR}/include" ]; then
  curl -sL -o /tmp/sdl23210.zip "${SDL_ZIP_URL}"
  python3 -c "import zipfile; zipfile.ZipFile('/tmp/sdl23210.zip').extractall('/tmp')"
fi

echo
echo "Toolchain ready. Build the WASM artifacts with:"
echo "  node --max-old-space-size=3072 scripts/build-wasm-realm.mjs"
