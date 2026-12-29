#!/usr/bin/env bash
# Build the in-browser (WASM) engine: libmgba + the mgba-splitscreen bridge.
#
# Produces (in mgba-splitscreen/web/):
#   mgba_splitscreen_web.c   - the bridge source (committed)
#   mgba-splitscreen-web.js  - emscripten glue + exports (tracked; GitHub Pages
#                     stages these alongside mgba-splitscreen/src at deploy time)
#   mgba-splitscreen-web.wasm- the compiled core (tracked; deployed as-is)
#
# The desktop (Tauri) app NEVER ships these: it embeds only mgba-splitscreen/src and
# runs the native Rust backend. The copy into src/ below is a gitignored
# convenience for local previews of the web UI.
#
# Prereqs: Emscripten SDK on PATH (emsdk_env.sh sourced).
#
# The bridge derives its layout defines from libmgba's flags.make after CMake.
set -euo pipefail
cd "$(dirname "$0")/../.."

BUILD_DIR=build-wasm
LUA_VERSION=5.4.7
LUA_SHA256=9fbf5e28ef86c69858f6d3d34eccc32e911c1a28b4120ff3e84aaa70cfbf1e30
if [[ -z "${LUA_PREFIX:-}" ]]; then
  LUA_WORK=build-lua
  LUA_PREFIX="$PWD/$LUA_WORK/prefix"
  mkdir -p "$LUA_WORK" "$LUA_PREFIX/include" "$LUA_PREFIX/lib"
  LUA_TARBALL="$LUA_WORK/lua-$LUA_VERSION.tar.gz"
  if [[ ! -f "$LUA_TARBALL" ]]; then
    curl -fsSL "https://www.lua.org/ftp/lua-$LUA_VERSION.tar.gz" -o "$LUA_TARBALL"
  fi
  printf '%s  %s\n' "$LUA_SHA256" "$LUA_TARBALL" | sha256sum -c -
  if [[ ! -f "$LUA_WORK/lua-$LUA_VERSION/src/liblua.a" ]]; then
    tar -xzf "$LUA_TARBALL" -C "$LUA_WORK"
    emmake make -C "$LUA_WORK/lua-$LUA_VERSION/src" liblua.a CC=emcc
  fi
  cp "$LUA_WORK/lua-$LUA_VERSION/src/"*.h "$LUA_PREFIX/include/"
  cp "$LUA_WORK/lua-$LUA_VERSION/src/liblua.a" "$LUA_PREFIX/lib/"
fi
[[ -f "$LUA_PREFIX/include/lua.h" && -f "$LUA_PREFIX/lib/liblua.a" ]] || {
  echo "LUA_PREFIX must contain include/lua.h and lib/liblua.a" >&2
  exit 1
}
LUA_PREFIX="$(cd "$LUA_PREFIX" && pwd)"

# CMake's UNIX branch forces USE_PTHREADS=ON in the library despite this OFF
# cache input. Its -DUSE_PTHREADS and -pthread are reflected in flags.make.
emcmake cmake -S . -B "$BUILD_DIR" \
  -DCMAKE_BUILD_TYPE=Release \
  -DBUILD_STATIC=ON -DBUILD_SHARED=OFF \
  -DBUILD_GL=OFF -DBUILD_GLES2=OFF -DBUILD_GLES3=OFF \
  -DUSE_PTHREADS=OFF -DENABLE_SCRIPTING=ON -DUSE_LUA=5.4 \
  -DLua_FOUND=TRUE -DLUA_INCLUDE_DIR="$LUA_PREFIX/include" \
  -DLUA_LIBRARY="$LUA_PREFIX/lib/liblua.a" \
  -DLUA_VERSION_MAJOR=5 -DLUA_VERSION_MINOR=4 -DENABLE_GDB_STUB=OFF \
  -DENABLE_DEBUGGERS=OFF -DUSE_FFMPEG=OFF -DUSE_ZLIB=OFF -DUSE_PNG=OFF \
  -DUSE_LZMA=OFF -DUSE_SQLITE3=OFF -DUSE_ELF=OFF -DUSE_EPOXY=OFF \
  -DUSE_LIBZIP=OFF -DUSE_MINIZIP=OFF \
  -DCMAKE_C_FLAGS="-D_GNU_SOURCE" >/dev/null
emmake make -C "$BUILD_DIR" -j"$(nproc)" >/dev/null

# Derive the exact preprocessor arguments (including quoted Lua version) from
# the library target. Bash array parsing intentionally keeps quotes literal.
FLAGS_MAKE="$BUILD_DIR/CMakeFiles/mgba.dir/flags.make"
[[ -f "$FLAGS_MAKE" ]] || { echo "Missing $FLAGS_MAKE" >&2; exit 1; }
DEFINES_LINE="$(sed -n 's/^C_DEFINES = //p' "$FLAGS_MAKE" | head -n 1)"
[[ "$DEFINES_LINE" == *-DENABLE_SCRIPTING* && "$DEFINES_LINE" == *-DUSE_LUA* ]] || {
  echo "Missing scripting/Lua defines in $FLAGS_MAKE" >&2
  exit 1
}
read -r -a DEFINES <<< "$DEFINES_LINE"
# GNU make escapes quotes as \"; the shell does not re-parse array expansion.
for i in "${!DEFINES[@]}"; do
  DEFINES[$i]="${DEFINES[$i]//\\\"/\"}"
done

# Link the bridge + libmgba + Lua into the module.
# Fixed heap (no memory-growth bounds checks in every access) sized for 4 cores
# plus the largest (32MB) ROM copies: 4x32MB + states + core state.
emcc -O3 -D_GNU_SOURCE -DNDEBUG "${DEFINES[@]}" \
  -Iinclude -I"$BUILD_DIR/include" -I"$BUILD_DIR" \
  -sENVIRONMENT=web,node \
  -sEXPORTED_FUNCTIONS=_mgs_init,_mgs_load_rom,_mgs_run_frame,_mgs_get_video_width,_mgs_get_video_height,_mgs_get_platform,_mgs_get_video,_mgs_set_keys,_mgs_get_audio,_mgs_audio_frames,_mgs_get_audio_rate,_mgs_set_audio_source,_mgs_save_state,_mgs_state_ptr,_mgs_load_state,_mgs_load_state_bytes,_mgs_export_save,_mgs_save_ptr,_mgs_import_save,_mgs_reset_sio,_mgs_quit,_mgs_enable_debug,_mgs_get_stats,_mgs_set_fs_assist,_mgs_gb_test_transfer,_mgs_gb_read_sb,_mgs_gb_read_sc,_mgs_script_init,_mgs_script_load,_mgs_script_get_global_int,_mgs_script_set_quota,_mgs_script_quota_stat,_mgs_script_copy_last_error,_mgs_script_detach_core,_mgs_script_attach_core,_mgs_script_fire_start,_mgs_script_restart,_mgs_script_quit,_malloc,_free,_fflush \
  -sEXPORTED_RUNTIME_METHODS=ccall,cwrap,HEAP8,HEAP16,HEAPU8,HEAP32,HEAPU32,HEAP64 \
  -sALLOW_MEMORY_GROWTH=0 -sINITIAL_MEMORY=268435456 -sSTACK_SIZE=1048576 \
  -sMODULARIZE=1 -sEXPORT_NAME=MgbaSplitScreenWasm \
  -sNO_EXIT_RUNTIME=1 -sERROR_ON_UNDEFINED_SYMBOLS=1 -sASSERTIONS=0 \
  -sSTRICT=0 \
  mgba-splitscreen/web/mgba_splitscreen_web.c "$BUILD_DIR/libmgba.a" "$LUA_PREFIX/lib/liblua.a" -o mgba-splitscreen/web/mgba-splitscreen-web.js

# 3. Local-preview copies into src/ (gitignored, so the desktop bundle stays
#    wasm-free; GitHub Pages stages from web/ instead).
cp mgba-splitscreen/web/mgba-splitscreen-web.js mgba-splitscreen/web/mgba-splitscreen-web.wasm mgba-splitscreen/src/
echo "Built mgba-splitscreen/web/mgba-splitscreen-web.{js,wasm} and copied into mgba-splitscreen/src/ (gitignored, local preview only)"
wc -c mgba-splitscreen/web/mgba-splitscreen-web.js mgba-splitscreen/web/mgba-splitscreen-web.wasm "$BUILD_DIR/libmgba.a" "$LUA_PREFIX/lib/liblua.a"
