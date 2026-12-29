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
| `mgs_script_init()` | `0` on success, idempotent; negative stage error. Applies Family Mode quota defaults (below) |
| `mgs_script_load(ptr, len)` | `0` on success; negative error for unavailable context, invalid buffer, allocation, or Lua load/run failure; limit 1 MiB. Fires `"start"` once while attached |
| `mgs_script_get_global_int(name, len)` | Numeric global converted to C `int`; `INT_MIN` means missing, wrong type, out of range, or unavailable |
| `mgs_script_set_quota(instr, mem)` | `0` on success. Limits in `[0, INT_MAX]`; `0` disables a limit (explicit). Negative: `-1` not initialized, `-2` invalid value, `-3` no Lua engine |
| `mgs_script_quota_stat(which)` | One statistic as `int`; `INT_MIN` = unavailable (selector table below) |
| `mgs_script_copy_last_error(ptr, cap)` | Full message length in bytes (a return `>= cap` means truncation); `0` = no error recorded; negative = invalid/unavailable |
| `mgs_script_detach_core()` | `0`; removes `emu`, stops core→script callbacks; idempotent |
| `mgs_script_attach_core()` | `0`; attaches player 0's core and fires `"start"` once per attach transition; `-2` if no core |
| `mgs_script_fire_start()` | `0`; fires `"start"` explicitly (host-driven wakeup) |
| `mgs_script_restart(ptr, len)` | `0` on success; fresh context + load + `"start"` (semantics below). Load failure leaves a fresh empty context and returns the load error |
| `mgs_script_quit()` | Detaches and frees the context; safe to repeat |

Without `ENABLE_SCRIPTING`, the integer-returning exports return `-100`, and
`mgs_script_quota_stat` returns `INT_MIN` (consistent with
`mgs_script_get_global_int`). Names are byte strings of 1–128 bytes; the bridge
terminates its local copy. Since `INT_MIN` is the sentinel, it cannot be
returned as a value.

`mgs_script_quota_stat` selectors:

| `which` | Meaning |
| --- | --- |
| 0 | Instruction limit (0 = unlimited) |
| 1 | Approx. instructions executed by the last completed external invocation |
| 2 | Memory limit in bytes (0 = unlimited) |
| 3 | Lua-allocator bytes currently in use |
| 4 | Lua-allocator byte peak |
| 5 | Count of allocations denied by the memory cap |
| 6 | Errors surfaced at load/invocation boundaries |
| 7 | External invocations/loads that ended in a quota error |
| 8 | Last error code (table below) |
| 9 | Consecutive identical error logs suppressed |

Error codes (`mgs_script_quota_stat(8)` and the classification behind
`mgs_script_copy_last_error`): `0` none, `1` instruction quota, `2` memory
quota, `3` memory (real allocation failure), `4` runtime, `5` syntax. Quota
errors carry the unique marker `MGS_QUOTA:` in the message (instruction:
`MGS_QUOTA: instruction limit exceeded`; memory:
`MGS_QUOTA: memory limit exceeded (<N> bytes)`). The last error message and
code persist across successful invocations (they describe the *last* error,
not the current state) until the next error or a `mgs_script_quit()`/
`mgs_script_restart()`.

## Family Mode quota

Every Lua engine context in this fork is bounded (engine side:
`src/script/engines/lua.c`, API in `include/mgba/internal/script/lua.h`):

- **Memory** — the Lua state is created with `lua_newstate(custom_alloc,
  ctx)`, so every Lua-side allocation is tracked (strings, tables, stacks,
  userdata — including the `luaL_openlibs` baseline). A growth request beyond
  the cap returns `NULL` (realloc contract: the old block stays valid) and
  Lua raises a memory error, which the engine records as a memory-quota error
  with the marker above. The accounting is overflow-safe.
- **CPU** — a `LUA_MASKCOUNT` hook fires every 10,000 VM instructions
  (`mSCRIPT_LUA_HOOK_INTERVAL`), approximating executed instructions. The
  budget is **per external invocation** (a frame callback, a load's chunk run,
  a `mgs_script_get_global_int`-style host call): it resets when the host
  enters Lua at nesting depth 0 and is shared by nested invocations (C
  functions calling back into Lua, e.g. thunks). On exhaustion a sticky flag
  is set and the hook raises the marker error.
- **Anti-bypass** — the engine replaces `pcall`, `xpcall`,
  `coroutine.resume` and `coroutine.wrap` with C wrappers installed right
  after `luaL_openlibs`, before any script (or the socket prelude) can run.
  They delegate to the stashed originals from the Lua registry, so
  pass-through behavior is byte-identical when the quota has not tripped; when
  the sticky quota flag is set, a caught error is re-raised, so a quota error
  cannot be swallowed by `while true do pcall(spin) end`. `coroutine.create`
  and `coroutine.wrap` install the same count hook on every new thread (hooks
  are per-thread; Lua 5.4's `lua_newthread` also inherits them, the wrappers
  make it explicit). The originals are reachable only from C; on this bridge
  the `debug` library is cleared by the sandbox prelude, so scripts cannot
  recover them.
- **Errors** — every non-OK status out of `lua_pcall`/`lua_load` (runtime,
  memory, GC-metamethod, syntax) is captured, classified, counted, cleaned
  off the stack, and stored as `lastError`/`lastErrorCode`. Previously only
  `LUA_ERRRUN` was handled and e.g. `LUA_ERRMEM` leaked the error object on
  the stack and recorded nothing. Consecutive identical errors are logged
  once (the counter still tracks each occurrence); that suppression is
  observable via stat 9.

**Defaults (decision).** The engine default is finite and generous: 5,000,000
instructions per external invocation and 32 MiB of Lua memory
(`mSCRIPT_LUA_DEFAULT_*`). The bridge tightens memory per session in
`mgs_script_init` to the **Family Mode defaults: 5M instructions / 16 MiB**
(`MGS_FAMILY_*`), re-applied on every `mgs_script_restart`. Justification:
the measured baseline of one fresh context (openlibs + socket prelude + sandbox
prelude + `emu` adapter) is ~37 KB of Lua-allocator memory, so 16 MiB is ~450x
headroom; 5M VM instructions is roughly 50–100 ms of pure Lua, two orders of
magnitude beyond any sane per-frame script, while still cutting a runaway loop
to milliseconds (measured: a 200k-instruction spin is cut in ~1.5 ms per
frame). The engine default is finite rather than unlimited because this fork
is a Family Mode product first; the registered risk for desktop mGBA builds
of the fork is (a) a pathological legitimate script (long brute-force search
inside one callback) could hit 5M instructions — hosts can raise/remove it
via `mScriptEngineLuaSetQuota`, and (b) the count hook adds a small VM
overhead for every script even when the quota never trips. Both are accepted
for this fork; upstream-only users can pass 0/0 to disable.

## Family Mode surface

Before loading user scripts, a Lua prelude clears `io`, `os`, `package`,
`debug`, `require`, `dofile`, `loadfile`, `load`, and `socket`. Script filenames
have no slash so the engine does not add its `require` shim. The bridge does
not attach the socket, storage, or raw input script APIs. String, table, math,
coroutine, utf8, print, warn, callbacks, and `emu` remain available. `emu`
intentionally exposes memory of player 0's own core. With the quota work the
sandbox is surface reduction **plus** CPU/memory containment, but it is still
not a complete isolation boundary (residuals below).

## Lifecycle: attach, detach, `"start"`, restart

`"start"` fires exactly once per **event**, never per frame:

- every attach transition: the initial attach in `mgs_script_init`, the
  reattach inside `mgs_load_rom` (player 0's core replacement), and each
  `mgs_script_attach_core()` that actually transitions detached→attached
  (idempotent repeats fire nothing);
- every successful `mgs_script_load`/`mgs_script_restart` while attached
  (fired after the load's chunk run, so handlers registered by that very
  chunk receive it);
- every explicit `mgs_script_fire_start()` call.

Consequence for the two script patterns: a deferred-init script
(`if emu then init() else callbacks:add("start", init) end`) loaded while
detached sees `emu == nil`, registers the handler, and wakes on the attach
fire; the same script loaded while attached runs `init()` directly and
registers no handler, so the load fire is a no-op for it ("harmless" by
design). A script that registers a `"start"` handler unconditionally wakes on
the load fire. While detached, core→script callbacks (`frame`, `keysRead`, …)
do not fire at all — `emu` is removed from the context and the Lua global.

`mgs_script_restart(ptr, len)` = `mgs_script_quit()` (detach + release the
context; old globals, callbacks, error state and quota stats all dropped) +
`mgs_script_init()` (the synthetic or real core is **preserved**; Family Mode
quota defaults re-applied; attach fires `"start"`, which reaches no handlers
because the context is empty) + `mgs_script_load` (fires `"start"` once on
success). A load failure (e.g. syntax error) leaves a **fresh, empty**
context — no old callbacks or globals survive — and returns the load error
(`-4`); the next `mgs_script_restart` with a valid script recovers.

## Synthetic proofs

After building, from the repository root:

```sh
node mgba-splitscreen/web/proof/proof-node.mjs          # wave-2 regression
node mgba-splitscreen/web/proof/quota-proof-node.mjs    # wave-3 quota proof (a-i)
```

Browser (Chromium headless via Playwright; reuse `proof-browser.mjs` with
`PROOF_URL` pointed at either page):

```sh
python3 -m http.server 18931 --bind 127.0.0.1 --directory . &
PROOF_URL=http://127.0.0.1:18931/mgba-splitscreen/web/proof/quota.html \
  node mgba-splitscreen/web/proof/proof-browser.mjs
```

The quota proof (`quota-proof.mjs`, `quota-proof-node.mjs`, `quota.html`) uses
inline synthetic scripts only (no ROM) and asserts every scenario:

- **a. regression** — `synthetic.lua`: counter ≥ 600 per 600 frames,
  `sandbox_ok`, `libs_ok`, zero errors under default quota.
- **b. instruction quota** — infinite loop in a frame callback with a 200k
  budget: cut at exactly the limit (`instr_last` 200000), quota error each
  frame, host frames keep advancing, bounded wall time.
- **c. pcall bypass** — `while true do pcall(spin) end`, both as a chunk body
  (load fails fast, `-4`) and as a frame callback (contained each frame).
- **d. coroutine bypass** — spin loops inside `coroutine.resume` and
  `coroutine.wrap`(+`pcall`): both contained each frame.
- **e. memory quota** — a growing table/string loop under a 1 MiB cap:
  memory-quota error each frame, Lua memory peak ≤ cap, denials counted,
  frames keep advancing.
- **f. runtime error** — `error("boom")` every frame: counted every frame,
  emulator survives, consecutive-identical log suppression observed (stat 9).
- **g. deferred-init** — detach → load (`emu` nil, `started` 0, frames do
  nothing) → attach (`started` 1, frames count).
- **h. restart** — old globals gone (`INT_MIN`), counter restarts from zero,
  invalid script leaves a clean context, a following valid restart recovers.
- **i. semantics** — `pcall`/`xpcall` (4 cases incl. catching normal errors
  and message handlers), `coroutine.resume`/`wrap`/`status` (yield, return,
  dead, error propagation through `wrap`), all pass-through identical; a
  healthy script records zero errors; load-fire and explicit `fire_start`
  each run a `"start"` handler exactly once.

The wave-2 proof (`proof.mjs` family) continues to run unchanged as a
regression gate.

## Measured gate run (2026-12-29, nobara-pc, emcc 7.0.5, node v25.4.0, Chromium headless shell r1260 via playwright-core 1.66.1)

**Build**: `bash mgba-splitscreen/web/build.sh` exit 0 (default path: Lua 5.4.7
tarball downloaded, SHA-256 verified, `liblua.a` built). Artifact sizes vs the
wave-2 gate: wasm **1,168,673 B** (+2,943 B, +0.25% over 1,165,730), js
72,045 B, `libmgba.a` 1,837,574 B, `liblua.a` 327,062 B. The +2.9 KB is the
allocator/hook/wrapper machinery and the new exports.

**Node quota proof** (`quota-proof-node.mjs`, 2 runs, both exit 0, all
scenarios a–i asserted; numbers from run 1, run 2 in parentheses where
notable):

| Scenario | Measured |
| --- | --- |
| defaults | instr 5,000,000; mem 16,777,216; fresh-context baseline `mem_used` **37,017 B** |
| a | counter 0→**601** / 600 frames, 0 errors, 239 ms (run 2: 601) |
| b | `instr_last` **200000** at a 200000 limit (run 2: 200000); 30 quota errors / 30 frames; 30 host frames; 45.1 ms / 30 frames (run 2: 43.6) |
| c | chunk-body bypass: load `-4` in 26.3 ms (run 2: 26.0); frame variant: 20 quota errors / 20 frames, 27.7 ms |
| d | 40 quota errors / 20 frames (both resume- and wrap-loop callbacks), 50.9 ms (run 2: 55.7) |
| e | 1 MiB cap: peak **1,048,557 ≤ 1,048,576**, 59 denials, 20 quota errors / 20 frames, 131.5 ms (run 2: 135.7) |
| f | 20 errors counted, **19 suppressed** logs, 7.9 ms / 20 frames |
| g | detached: started 0, 0 frame callbacks; attach: started 1, 30 frames in 11.5 ms |
| h | invalid restart `-4`, clean context (`INT_MIN` globals), valid restart recovers, counter 10/10 frames |
| i | pcall 4/4, coroutine 4/4, wrap 1/1, status 1/1, 0 errors; load-fire 1, explicit fire 2 |

**Chromium headless proof** (`proof-browser.mjs` with `PROOF_URL` →
`quota.html`, playwright-core installed in a temp dir outside the repo):
exit 0, same assertions and consistent numbers (counter 601; `instr_last`
200000; peak 1,048,557; 19 suppressed; a-phase 268 ms). Console carried only
the expected lines: one ROM-less-core notice, one log per distinct error
message (the dedup visible in the log itself), and the wave-2 run's
`GBA Memory: Out of bounds ROM Load8: 0x08000003`.

**Wave-2 regression** (`proof-node.mjs` on the new build): counter 0→601,
`sandbox_ok=1`, `libs_ok=1`, baseline 242.9 ms / callback 233.4 ms for 600
frames each — unchanged within noise.

Compiled, tested, and validated above: everything in the table. **Compiled
but only unit-exercised via the proof**: the Lua 5.1–5.3 branch of the
`coroutine.wrap` wrapper (this fork pins Lua 5.4; the legacy branch routes
through the stashed original `resume` and its error messages may carry
slightly different position info).

## Residual limits (honest list)

- **CPU inside a single C function is not counted.** The count hook fires
  between VM instructions only; a tight loop inside one C function (e.g. a
  host method) is bounded by memory/heap, not by the instruction quota.
- **C-runtime allocations are outside the memory cap.** `struct mScriptValue`,
  `mScriptString`, adapter tables and the like are malloc'd by the C runtime,
  not the Lua allocator; the cap covers Lua-side memory only (that is what
  stat 3/4/5 measure).
- **Instruction counting is approximate** (10k per hook firing, first firing
  may come early/late); `instr_last` granularity is the hook interval.
- **Quota errors re-raised through `xpcall` message handlers** propagate the
  *handler's* message (the marker may be transformed away); classification
  still uses the sticky flag, and `last_error_code` stays correct.
- **`mgs_script_set_quota` after coroutines exist**: already-created coroutine
  threads keep their count hook (they re-read the limit every firing, so only
  the tiny hook overhead remains if the limit is removed).
- **Desktop builds with the `debug` library**: the original `pcall`/
  `coroutine` functions remain reachable from the registry via
  `debug.getregistry`, so the anti-bypass wrappers are a Family Mode
  guarantee (web bridge, where `debug` is nil'd), not a desktop security
  boundary.
- **`emu:runFrame()` recursion from a frame callback** fast-forwards the
  core (upstream `emu` API) but is bounded: Lua's C-stack limit stops it at
  depth ~201 with a `C stack overflow` runtime error, isolated per frame
  (coordinator probe: 3 host frames, 597 nested callbacks, 221 ms, module
  alive). It is not a quota bypass, but a script can advance emulated time
  faster than the host loop; hosts that care should treat `emu` run/step
  methods as trusted-script surface.
- Not proven here: Safari/WebKit, a real ROM session, multiplayer/socket
  compat (future DataChannel-backed `socket`), and long-run GC behavior under
  sustained memory-quota pressure (the proof's 20-frame window shows the peak
  stays within the cap).

Coordinator review probes (2026-12-29, independent of the proof above, same
build, node): `xpcall` bypass loop contained (10 quota errors/10 frames);
top-level infinite loop load cut in 3.7 ms (`-4`); `string.rep` 100 MiB under
a 1 MiB cap contained (peak 38,608 B, memory-quota error); tight-cap load
(baseline+4 KiB, 20k constants) fails cleanly with memory-quota error, no
module abort; Lua self-recursion through `pcall` contained by the instruction
quota; non-string error objects recorded and isolated; double attach fires
nothing, restart re-applies Family defaults (5M/16 MiB); quota `0/0` disables
both limits explicitly (3M-iteration loop completes).
