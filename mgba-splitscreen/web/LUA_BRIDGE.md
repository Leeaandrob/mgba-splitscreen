# Lua bridge for the web core

`mgs_script_init()` creates one script context and attaches it to player 0. If
there is no core, it creates a GBA core with a branch-to-self instruction in
EWRAM. This proof core uses no ROM or BIOS bytes. The context follows player 0
when `mgs_load_rom()` replaces its core. `mgs_script_quit()` detaches and frees
the context; `mgs_quit()` also does this before destroying cores.

## ABI and build

The bridge must use the same preprocessor layout defines as `libmgba.a`.
`ENABLE_DIRECTORIES`, for example, changes `struct mCore` layout. `build.sh`
reads `C_DEFINES` from `build-wasm/CMakeFiles/mgba.dir/flags.make` after CMake
and passes those defines to the bridge compile. It fails if the file or its
scripting/Lua defines are absent. CMake's UNIX branch forces `USE_PTHREADS=ON`
in the library despite the `-DUSE_PTHREADS=OFF` cache input. The resulting
`-DUSE_PTHREADS` and `-pthread` belong to the library's actual configuration;
the bridge uses its matching defines. Lua 5.4.7 is built with Emscripten
without `LUA_USE_C89` to preserve `lua_Integer` ABI. The module targets both
web and Node with a fixed 256 MiB heap. JSON-C remains disabled.

From the repository root, with the Emscripten SDK environment sourced:

```sh
bash mgba-splitscreen/web/build.sh
```

By default the script downloads Lua 5.4.7 into ignored `build-lua/`, verifies
SHA-256, builds `liblua.a`, and stages headers and library in
`build-lua/prefix/`. To use a prepared Emscripten Lua prefix:

```sh
LUA_PREFIX=/absolute/path/to/lua-prefix bash mgba-splitscreen/web/build.sh
```

The prefix must contain `include/lua.h` and `lib/liblua.a`. The script prints
sizes for the output JS/WASM and both static libraries.

## API

| Export | Result |
| --- | --- |
| `mgs_script_init()` | `0` on success, idempotent; negative stage error |
| `mgs_script_load(ptr, len)` | `0` on success; negative error for unavailable context, invalid buffer, allocation, or Lua load/run failure; limit 1 MiB |
| `mgs_script_get_global_int(name, len)` | Numeric global converted to C `int`; `INT_MIN` means missing, wrong type, out of range, or unavailable |
| `mgs_script_quit()` | Detaches and frees the context; safe to repeat |

Without `ENABLE_SCRIPTING`, the three integer exports return `-100` and quit
is a no-op. Names are byte strings of 1–128 bytes; the bridge terminates its
local copy. Since `INT_MIN` is the sentinel, it cannot be returned as a value.

## Family Mode surface

Before loading user scripts, a Lua prelude clears `io`, `os`, `package`,
`debug`, `require`, `dofile`, `loadfile`, `load`, and `socket`. Script filenames
have no slash so the engine does not add its `require` shim. The bridge attaches the socket only when a synchronous `mgsSocketHost` is
provided; storage and raw input script APIs remain unattached. String, table, math,
coroutine, utf8, print, warn, callbacks, and `emu` remain available. `emu`
intentionally exposes memory of player 0's own core. This surface reduction
does not impose CPU or memory limits and is not a complete isolation boundary.

## Synthetic proof

After building, from the repository root:

```sh
node mgba-splitscreen/web/proof/proof-node.mjs
python3 -m http.server 8000 --directory mgba-splitscreen/web
```

Open `http://localhost:8000/proof/proof.html` in a browser. The page sets
`window.__proofResult` or `window.__proofError` for browser automation. The
proof runs 600 frames with an attached context before the callback script is
loaded, then 600 with one Lua frame callback. It reports raw wall times,
per-frame times, and their difference; the callback count must increase by
at least 600 (`mgs_run_frame` budgets `frameCycles` per call, so a phase can
cross one extra video-frame boundary; 601 was observed consistently). Sequential wall-time measurements are indicative, not a
controlled performance benchmark.

Automated browser run (Chromium headless shell via Playwright):

```sh
python3 -m http.server 18931 --bind 127.0.0.1 --directory . &
npm i playwright-core && npx playwright-core install --only-shell chromium
PROOF_URL=http://127.0.0.1:18931/mgba-splitscreen/web/proof/proof.html \
  node mgba-splitscreen/web/proof/proof-browser.mjs
```

## Measured gate run (2026-12-29, nobara-pc, emcc 7.0.5, node v25.4.0)

Build: `bash mgba-splitscreen/web/build.sh` exit 0 in 34.7 s (default path:
Lua 5.4.7 tarball downloaded, SHA-256 verified, `liblua.a` built).
Artifact sizes vs wave-1 scripting-off baseline (wasm 790,445 B,
rebuilt js 64,837 B): wasm 1,165,730 B (+375,285 B, +47.5%), js 71,685 B,
`libmgba.a` 1,832,358 B, `liblua.a` 327,062 B. Lua is no longer
dead-stripped: the scripting exports are reachable and exercised below.

Node proof (`proof-node.mjs`, 4 runs): `sandbox_ok=1`, `libs_ok=1`
(`string.pack`/`table`/`math`/`coroutine` preserved), counter 0 -> 601 over
600 `mgs_run_frame` calls in every run. Phase wall times: baseline
230.9-235.5 ms, with callback 227.0-244.0 ms; overhead per frame
-0.013 to +0.022 ms, i.e. below this method's noise floor (sequential
phases, JIT warmup in phase A). No overhead number is claimed beyond that
bound.

Browser proof (`proof-browser.mjs`, Chromium headless shell, page served
from localhost): same result, counter 0 -> 601, `sandbox_ok=1`,
`libs_ok=1`, baseline 256.0 ms, with callback 250.3 ms. Console contained
one expected line from the ROM-less core:
`GBA Memory: Out of bounds ROM Load8: 0x08000003`.

Not proven here: Safari/WebKit, a real ROM session, multiplayer/socket
compat (future DataChannel-backed `socket`), CPU/memory quotas for scripts,
and `start` callback timing on attach (scripts loaded after attach see
`emu` directly; deferred-init scripts waiting on `start` need the host to
fire it, which this bridge does not do yet).

## Opt-in host socket

After the Family Mode prelude, `mgs_script_init` checks for
`Module.mgsSocketHost.tcp`. Only then it exports `_arcade_socket.create` and
loads the embedded Lua shim. The shim captures `create`, removes
`_arcade_socket` and `_socket`, and exposes `socket.bind`, `socket.tcp`, and
`socket.connect` plus nonblocking socket methods. Without the host, `socket`
stays nil; the original synthetic proof is unchanged. `io` and `os` remain
nil in both modes.

The synchronous host methods are `bind(addr,port)`, `tcp()`, `listen(handle)`,
`accept(handle)`, `connect(handle,host,port)`, `send(handle,Uint8Array)`,
`receive(handle,cap)`, `hasdata(handle,kind)`, `close(handle,kind)`, and
`last_error()`. Handles are positive integers; `0` signals allocation or
accept failure. Other status calls use `-1` on error. `kind` is 0 for a
session and 1 for a listener. The C bridge clamps receive to 64 KiB, catches
missing host methods and JS exceptions, and translates failures to
`nil, message` using the host error string. A failed nonblocking receive
returns an empty internal mScript string and the shim returns nil plus the
recorded error. `send(data,i,j)` slices with Lua indices before calling the
host. `select` is nonblocking even when given a timeout. Failed `connect`
closes its host handle, so the same socket can retry with a fresh handle;
calling `connect` again after success returns `nil, "invalid state"`. A fresh
unconnected `tcp` socket reports `hasdata() == false` (no poll `error`).

Wrapper state is private to method closures. Closing a socket removes it from
the poll registry and releases its raw userdata; close is idempotent, and
later methods return `nil, "closed"`. The registry has weak values, so a
dropped unclosed wrapper can be collected and its raw deinitializer closes
the host session. `socket._live()` counts registered open wrappers for proofs.

Every boundary copies: Lua string to mScript string, C WASM heap to JS
`Uint8Array` on send, JS bytes into the WASM heap on receive, and mScript
string to Lua string. The page adapter makes further copies into and out of
the Rust hub. No zero-copy claim applies.

After rebuilding the web core, `node mgba-splitscreen/web/proof/socket-node.mjs`
checks the Lua surface against an in-memory host, including close/EOF, the
sandbox globals, hidden wrapper state, 2,000-iteration create/close,
would-block-accept and failed-bind leak loops (`socket._live()` back to
baseline, host sessions deleted on close), connect retry, edge-triggered
poll, closed-socket errors, and dropped-socket GC. This proof does not
exercise the DataChannel or browsers.

The C/EM_JS entry points are `mgs_host_sock_available`, `bind`, `tcp`,
`listen`, `accept`, `connect`, `send`, `receive`, `hasdata`, `close`, and
`last_error` (the latter ten with the `mgs_host_sock_` prefix). The Lua
callback event for readable listeners or sessions is `received`; failures
dispatch `error`. `add` returns a callback id, `remove` deletes it, and
`poll` is invoked every emulated frame for open shim sockets. Poll fires
`received` once on entering ready and `error` once per distinct error; a
not-ready or would-block observation rearms it. If a callback successfully
receives or accepts during dispatch, the next poll may fire again while more
data or connections remain. Frame polling snapshots the registry so callbacks
can close sockets during dispatch.

Measured gate run (2026-12-29, nobara-pc, coordinator, cross-review fix
round): `bash mgba-splitscreen/web/build.sh` exit 0; wasm 1,176,135 B
(+1,929 B vs the 1,174,206 B first socket build; +10,405 B vs the
1,165,730 B wave-2 socketless build), js 72,956 B. `proof-node.mjs`
regression PASS (sandbox_ok=1, counter 0->601/600, socket nil without a
host) and `proof/socket-node.mjs` PASS
(`{"sandbox_ok":1,"surface_ok":1,"gc_skipped":0,"host_live":0}`).
Two-browser DataChannel proof lives in superseed-arcade issue #8.
