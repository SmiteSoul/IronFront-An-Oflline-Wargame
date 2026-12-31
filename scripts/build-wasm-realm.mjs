// Builds Iron Front WASM inside a slicc-kernel Node realm using the
// @ai-ecoverse npm toolchain packages, then writes public/iron_front.{js,wasm,data}.
//
// Why this exists: in restricted-network sandboxes the normal emsdk install is
// impossible (SDK downloads come from storage.googleapis.com / GitHub release
// CDNs, which are blocked). The only Emscripten reachable from allowed hosts
// (npm registry) is the @ai-ecoverse packaging (homescoop), whose launchers are
// built to run *inside* slicc-kernel, a WASM "realm" kernel. This script boots
// that realm in Node, copies the toolchain packages and the project sources
// into it, seeds the SDL2 port sources (the realm cannot download them), runs
// em++ there, and extracts public/iron_front.{js,wasm,data} back to the repo.
//
// Usage:
//   bash scripts/setup-toolchain.sh           # one-time: fetch toolchain pieces
//   node --max-old-space-size=3072 scripts/build-wasm-realm.mjs
//
// Environment overrides:
//   WASMTOOL        npm install dir for @ai-ecoverse packages (default /tmp/wasmtool)
//   SLICC_KERNEL    slicc-kernel clone dir with a built dist/ (default /tmp/slicc-kernel)
//   SDL_PORT_DIR    extracted SDL 2.32.10 tree (default /tmp/SDL-release-2.32.10)
//   IRONFRONT_REPO  repo root (default: parent dir of this script)
//
// Realm gotchas baked in here (each cost a debugging round):
//   * Must use blocking:'sync' + emscripten:'kernel'. 'async' needs WebAssembly
//     JSPI, which Node 22 does not expose even with --experimental-wasm-jspi.
//   * The SDL2 port must be pre-seeded at ports/sdl2/ + .emscripten_url marker
//     (with the exact archive URL), or emcc tries to download it through the
//     realm proxy and fails.
//   * Extension-less executables (package-root launchers like
//     wasm-emscripten/emcc, and tool scripts like wasm-emscripten/tools/
//     file_packager) are spawned by path, so they need mode 0o755.
//   * Preload flags stay on argv; sources/flags go through a response file.
import { readFileSync, writeFileSync, readdirSync, statSync } from 'node:fs';
import { join, dirname } from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';

const REPO = process.env.IRONFRONT_REPO
  || dirname(dirname(fileURLToPath(import.meta.url)));
const WASMTOOL = process.env.WASMTOOL || '/tmp/wasmtool';
const NM = join(WASMTOOL, 'node_modules');
const SLICC_DIST = join(process.env.SLICC_KERNEL || '/tmp/slicc-kernel', 'dist', 'node.js');
const SDL_PORT_DIR = process.env.SDL_PORT_DIR || '/tmp/SDL-release-2.32.10';

const { createNodeKernel, nodeTransport } = await import(pathToFileURL(SLICC_DIST).href);

const PACKAGES = [
  '@ai-ecoverse/wasm-emscripten',
  '@ai-ecoverse/wasm-clang',
  '@ai-ecoverse/wasm-binaryen',
  '@ai-ecoverse/emscripten-cache',
  '@ai-ecoverse/wasix-python',
  '@ai-ecoverse/wasm-bash',
  '@ai-ecoverse/wasm-coreutils',
  '@ai-ecoverse/slicc-jsh',
  'acorn',
  'acorn-import-phases',
];

const kernel = await createNodeKernel({
  blocking: 'sync',
  emscripten: 'kernel',
  network: { transport: nodeTransport() },
  env: {
    HOME: '/home',
    EM_CACHE: '/home/.cache/emscripten',
    EM_LLVM_PACKAGE: '/node_modules/@ai-ecoverse/wasm-clang',
    EM_BINARYEN_PACKAGE: '/node_modules/@ai-ecoverse/wasm-binaryen',
    EM_CACHE_PACKAGE: '/node_modules/@ai-ecoverse/emscripten-cache',
    EM_PACKAGE_ROOT: '/node_modules/@ai-ecoverse/wasm-emscripten',
    PATH: [
      '/node_modules/@ai-ecoverse/wasm-emscripten/bin',
      '/node_modules/@ai-ecoverse/wasm-clang/bin',
      '/node_modules/@ai-ecoverse/wasm-binaryen/bin',
      '/node_modules/@ai-ecoverse/wasm-coreutils/bin',
      '/node_modules/@ai-ecoverse/wasm-bash/bin',
      '/usr/bin', '/bin',
    ].join(':'),
  },
});

let fileCount = 0;
let byteCount = 0;
const t0 = Date.now();

function modeFor(dst) {
  // Executables: anything under a bin/ dir, plus any extension-less file
  // (package-root launchers like wasm-emscripten/emcc and extension-less tool
  // scripts like wasm-emscripten/tools/file_packager are spawned by path).
  if (dst.includes('/bin/')) return 0o755;
  const base = dst.slice(dst.lastIndexOf('/') + 1);
  if (!base.includes('.')) return 0o755;
  return 0o644;
}

async function copyTree(srcRoot, dstRoot, skipDirs) {
  const stat = statSync(srcRoot);
  if (stat.isFile()) {
    const data = readFileSync(srcRoot);
    const mode = modeFor(dstRoot);
    await kernel.writeFile(dstRoot, data, { mode });
    fileCount++; byteCount += data.length;
    if (fileCount % 1000 === 0) {
      console.log('  copied ' + fileCount + ' files, ' + (byteCount / 1048576).toFixed(0) + ' MiB, ' + ((Date.now() - t0) / 1000).toFixed(0) + 's');
    }
    return;
  }
  for (const entry of readdirSync(srcRoot, { withFileTypes: true })) {
    if (entry.isDirectory() && skipDirs.has(entry.name)) continue;
    const src = join(srcRoot, entry.name);
    const dst = dstRoot + '/' + entry.name;
    if (entry.isDirectory()) await copyTree(src, dst, skipDirs);
    else if (entry.isFile()) {
      const data = readFileSync(src);
      const mode = modeFor(dst);
      await kernel.writeFile(dst, data, { mode });
      fileCount++; byteCount += data.length;
      if (fileCount % 1000 === 0) {
        console.log('  copied ' + fileCount + ' files, ' + (byteCount / 1048576).toFixed(0) + ' MiB, ' + ((Date.now() - t0) / 1000).toFixed(0) + 's');
      }
    } else if (entry.isSymbolicLink()) {
      try {
        if (statSync(src).isFile()) {
          const data = readFileSync(src);
          await kernel.writeFile(dst, data, { mode: 0o644 });
          fileCount++; byteCount += data.length;
        }
      } catch { /* dangling link: skip */ }
    }
  }
}

console.log('== copying toolchain packages ==');
for (const pkg of PACKAGES) {
  console.log('-- ' + pkg);
  await copyTree(join(NM, pkg), '/node_modules/' + pkg, new Set(['node_modules']));
}

console.log('== copying project sources ==');
await copyTree(join(REPO, 'engine'), '/work/engine', new Set());
for (const f of ['europa_1908.ifgeo', 'germany.ifgeo', 'doctrina_iron_front.json']) {
  await kernel.writeFile('/work/data/' + f, readFileSync(join(REPO, 'data', f)));
}

console.log('== seeding SDL2 port sources ==');
await copyTree(SDL_PORT_DIR, '/home/.cache/emscripten/ports/sdl2/SDL-release-2.32.10', new Set());
await kernel.writeFile('/home/.cache/emscripten/ports/sdl2/.emscripten_url', 'https://github.com/libsdl-org/SDL/archive/release-2.32.10.zip\n');

console.log('copy done: ' + fileCount + ' files, ' + (byteCount / 1048576).toFixed(0) + ' MiB in ' + ((Date.now() - t0) / 1000).toFixed(0) + 's');

async function run(label, argv) {
  console.log('== ' + label + ' ==');
  const res = await kernel.run(argv, { cwd: '/work' });
  console.log('status=' + res.status);
  if (res.stdout) console.log('--- stdout ---\n' + String(res.stdout).slice(-6000));
  if (res.stderr) console.log('--- stderr ---\n' + String(res.stderr).slice(-6000));
  return res;
}

const smoke = await run('smoke: emcc --version', ['bash', '-c', 'emcc --version 2>&1 | head -3']);
if (smoke.status !== 0) {
  console.log('SMOKE FAILED — aborting build');
  kernel.terminate();
  process.exit(2);
}

const FLAGS = [
  '-std=c++17', '-O2', '-DNDEBUG', '-Wall', '-Wextra', '-Wpedantic', '-Wshadow',
  '-Wconversion', '-Werror', '-I.', '-DENGINE_HAS_SDL2=1',
];
const SRC = [
  'engine/core/error.cpp', 'engine/core/lifecycle.cpp', 'engine/core/engine_context.cpp',
  'engine/platform/platform_emscripten.cpp', 'engine/memory/memory_tracker.cpp',
  'engine/logging/logger.cpp', 'engine/configuration/config.cpp', 'engine/time/clock.cpp',
  'engine/runtime/app_loop.cpp', 'engine/graphics/camera2d.cpp', 'engine/graphics/resource_manager.cpp',
  'engine/graphics/texture_atlas.cpp', 'engine/graphics/pixel_renderer.cpp', 'engine/graphics/test_sprites.cpp',
  'engine/world/rng_noise.cpp', 'engine/world/world_generator.cpp',
  'engine/geo/geo_binary.cpp', 'engine/geo/geo_projector.cpp', 'engine/geo/geo_scale.cpp',
  'engine/geo/geo_economy_bridge.cpp', 'engine/geo/scenario_save.cpp',
  'engine/simulation/world_clock.cpp', 'engine/simulation/event_queue.cpp',
  'engine/simulation/simulation_scheduler.cpp', 'engine/simulation/simulation_manager.cpp',
  'engine/localization/localization.cpp', 'engine/economy/economy_system.cpp', 'engine/economy/world_market.cpp',
  'engine/military/military_data.cpp', 'engine/military/generals_data.cpp', 'engine/military/naval_graph.cpp',
  'engine/military/military_system.cpp', 'engine/ai/doctrine_manager.cpp', 'engine/ai/diplomacy_system.cpp',
  'engine/ai/intelligence_system.cpp', 'engine/ai/ai_components.cpp', 'engine/ai/ai_manager.cpp',
  'engine/politics/historical_politics_system.cpp', 'engine/victory/coalition_victory_system.cpp',
  'engine/newspaper/news_language_es.cpp', 'engine/newspaper/newspaper_system.cpp',
  'engine/province/province_manager.cpp', 'engine/province/iso_city_renderer.cpp',
  'engine/runtime/feedback_system.cpp', 'engine/runtime/tooltip_system.cpp', 'engine/runtime/economy_ui.cpp',
  'engine/runtime/help_ui.cpp', 'engine/runtime/market_ui.cpp', 'engine/runtime/newspaper_ui.cpp',
  'engine/runtime/province_ui.cpp', 'engine/runtime/diplomacy_ui.cpp', 'engine/runtime/coalitions_ui.cpp',
  'engine/runtime/intel_ui.cpp', 'engine/runtime/army_ui.cpp', 'engine/runtime/combat_ui.cpp',
  'engine/runtime/quick_build_ui.cpp', 'engine/runtime/generals_ui.cpp', 'engine/runtime/iron_front_main.cpp',
];
const SETTINGS = [
  '-sUSE_SDL=2', '-sINITIAL_MEMORY=33554432', '-sALLOW_MEMORY_GROWTH=1',
  '-sMAXIMUM_MEMORY=268435456', '-sENVIRONMENT=web', '-lidbfs.js',
  '-sEXPORTED_RUNTIME_METHODS=FS,IDBFS',
];
const PRELOAD = '--preload-file data/europa_1908.ifgeo@/data/europa_1908.ifgeo '
  + '--preload-file data/germany.ifgeo@/data/germany.ifgeo '
  + '--preload-file data/doctrina_iron_front.json@/data/doctrina_iron_front.json';

await kernel.writeFile('/work/build.rsp', FLAGS.concat(SRC, SETTINGS).join(' ') + '\n');
const build = await run('build: em++ (Iron Front)', ['bash', '-c', 'mkdir -p public && em++ @build.rsp ' + PRELOAD + ' -o public/iron_front.js']);
if (build.status !== 0) {
  console.log('BUILD FAILED');
  kernel.terminate();
  process.exit(3);
}

console.log('== extracting outputs ==');
for (const f of ['iron_front.js', 'iron_front.wasm', 'iron_front.data']) {
  const bytes = await kernel.readFile('/work/public/' + f);
  writeFileSync(join(REPO, 'public', f), bytes);
  console.log('public/' + f + ': ' + bytes.length + ' bytes');
}
kernel.terminate();
console.log('DONE');
