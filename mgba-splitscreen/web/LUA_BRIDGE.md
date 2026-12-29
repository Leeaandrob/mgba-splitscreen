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
| `mgs_script_load(ptr, len)` | `0` on success; negative error for unavailable context, invalid buffer, allocation, or Lua load/run failure; limit 1 MiB. Natural `"start"` fire while attached (pending handlers only, below) |
| `mgs_script_get_global_int(name, len)` | Numeric global converted to C `int`; `INT_MIN` means missing, wrong type, out of range, or unavailable |
| `mgs_script_set_quota(instr, mem)` | `0` on success. Limits in `[0, INT_MAX]`; `0` disables a limit (explicit). Negative: `-1` not initialized, `-2` invalid value, `-3` no Lua engine. Never removes the count hook (below) |
| `mgs_script_quota_stat(which)` | One statistic as `int`; `INT_MIN` = unavailable (selector table below) |
| `mgs_script_copy_last_error(ptr, cap)` | Full message length in bytes (a return `>= cap` means truncation); `0` = no error recorded; negative = invalid/unavailable |
| `mgs_script_detach_core()` | `0`; removes `emu`, stops core→script callbacks, and marks every `"start"` handler pending again (new attach epoch) |
| `mgs_script_attach_core()` | `0`; attaches player 0's core and fires the natural `"start"` fire (pending handlers only); `-2` if no core |
| `mgs_script_fire_start()` | `0`; fires **every** `"start"` handler regardless of pending state (host-driven wakeup) |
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
| 1 | Approx. instructions charged to the last completed external invocation (VM hook + allocator/wrapper work charges) |
| 2 | Memory limit in bytes (0 = unlimited) |
| 3 | Lua-allocator bytes currently in use |
| 4 | Lua-allocator byte peak |
| 5 | Count of allocations denied by the memory cap |
| 6 | Errors surfaced at load/invocation boundaries |
| 7 | External invocations/loads that ended in a quota error |
| 8 | Last error code (table below) |
| 9 | Consecutive identical error logs suppressed |
| 10 | Approx. instructions charged to the last completed **callback batch** (the aggregate; 0 if no batch ran since the last reset) |
| 11 | Derived **load chunk-run budget**: 10× the instruction limit, saturating (default 50,000,000; `INT_MIN` if it does not fit an int; 0 = unlimited) |
| 12 | Derived **load deadline** in ms: `clamp(instructionLimit/10000, 50, 500)` (default 500; 0 = unlimited) |

Error codes (`mgs_script_quota_stat(8)` and the classification behind
`mgs_script_copy_last_error`): `0` none, `1` instruction quota, `2` memory
quota, `3` memory (real allocation failure), `4` runtime, `5` syntax. Quota
errors carry the unique marker `MGS_QUOTA:` in the message (instruction:
`MGS_QUOTA: instruction limit exceeded`, with ` (time budget)`, ` (work
budget)` or ` (callback batch exhausted)` variants; memory:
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
- **CPU (VM)** — a `LUA_MASKCOUNT` hook fires every 10,000 VM instructions
  (`mSCRIPT_LUA_HOOK_INTERVAL`), approximating executed instructions. The
  budget is **per external invocation** (a frame callback, a load's chunk run,
  a `mgs_script_get_global_int`-style host call): it resets when the host
  enters Lua at nesting depth 0 and is shared by nested invocations (C
  functions calling back into Lua, e.g. thunks). On exhaustion a sticky flag
  is set and the marker error is raised.
- **CPU (C work charge)** — the count hook only fires between VM
  instructions, so a Lua loop driving heavy C library functions would never
  trip it (the wave-3 review probe: 300× `string.rep('x', 4 MiB)` +
  `collectgarbage('collect')` ran ~7.7 s per frame with `quotaErrors=0` and
  `instrLast=0`). Now the allocator charges `ceil(bytes/16)` "instructions"
  for **every allocation/growth made inside an external invocation** — both
  the per-invocation counter and the batch aggregate — and denies the
  allocation (returning `NULL`; realloc contract) when the charge exhausts
  the budget. A denial surfaces as `LUA_ERRMEM`, which the engine re-labels
  as a quota-instructions error. Frees are never charged or never denied.
  In addition, every known heavy-C entry point is wrapped: the wrapper
  **pre-charges an estimate of the C work before delegating** to the stashed
  original (charges capped at ~2× the limit; exhaustion raises the
  `(work budget)` variant **before the work starts**), checks the deadline
  before and after delegating — a **throttled checkpoint since FIX3b**:
  between two real reads it only counts wrapper calls and charged units,
  and reads the clock at ≥ 256 calls or ≥ 4096 charged units accumulated
  since the last read (pre-armed at every external entry, so the first
  checkpoint of an invocation always reads; measured rationale and the
  bounded residual overshoot are documented under the wall-clock bullet
  and the residual list) — **except the pattern wrappers since FIX4:
  `string.find`/`match`/`gmatch`/`gsub` and the gmatch iterator force a
  real clock read in their POST-delegation checkpoint** (defense in
  depth for the one C call no other checkpoint can see mid-flight; see
  the wall-clock bullet) — and delegates untouched for non-estimable
  argument shapes so the original's own error text surfaces:
  - `collectgarbage` (`'collect'`/`'step'`: live-heap-bytes/16 — a full GC
    traces the whole live heap); `string.rep` (estimated result size/16;
    the allocator charges the actual allocation again — deliberate double
    accounting: the estimate covers the memset work, the allocator the
    allocation).
  - `string.find`/`string.match`/`string.gsub`/`string.gmatch` — the
    **pattern charge model** (pattern matching is non-allocating backtracking
    C work; the re-review probe `s:find('^a*a*…*c$')` on `'a'*48..'b'` ran
    >15 s per call with the quota never firing, and a plain-find loop on a
    4 MiB subject ran 871 ms per frame). Charge = base
    `#subject_eff/16 + #pattern/16 + 1` (the effective subject starts at
    the `init` offset, mirroring Lua's posrelat; gsub/gmatch use the whole
    subject) plus a backtracking term computed by parsing the pattern into
    items (literal/`.`/`%class`/`[set]` single-char matchers with optional
    `* + - ?` quantifiers, `%bxy`, `%f[set]`, `%1`–`%9`, captures, `$`).
    **Since FIX4 the segment analysis registers dangerous-segment
    INSTANCES with multiplicity**: for every byte it tracks the run of
    consecutive quantified items that can all consume it, and every time
    such a run is *closed* by a failing suffix — a mandatory item or `+`
    that cannot consume the byte, `%b`, a backreference, a **`%f`
    frontier since FIX5** (the zero-width assertion fails at almost
    every partition endpoint, so the matcher enumerates every split of
    the preceding quantified segment before giving up, exactly like a
    failing literal — before FIX5 the frontier was transparent and
    `^a*a*%f[%z]` over `'a'*4000..'b'` ran 155–194 ms per call, 801 ms
    unanchored, at zero charge; a **leading** frontier keeps the word
    pattern `%f[%a]%a+` linear — nothing closes its trailing segment),
    `$`, or the end-of-pattern flush when a mandatory item still follows
    the run's last quantified item — the closing registers one instance
    (a snapshot of the run's intersection bitmap and quantified-item
    count; several bytes of the SAME segment closing together dedup
    into one instance, keeping the strongest count — `[ab]*[ab]*c` is
    1, not 2). **Closings do not deduplicate across events**: a
    repeated `(a*a*c)` registers one instance per repetition, because
    each repetition's failing suffix enumerates its own partition tree
    (the FIX4 re-review probe `^(a*a*c)^5a*a*d` over `(a^12c)^5a^12b`
    ran 544 ms per call, 4.1 s unanchored, at zero charge: six
    identical sequential segments collapsed into one ~546-attempt
    candidate). The term: one cached subject scan per distinct
    `(bitmap, count)` shape computes `runSum` — the sum over every
    subject run `R` of the segment's common bytes of `binomial(R+E, E)`
    (many medium runs backtrack as surely as one long run; `E` = the
    quantified-item count, +1 when every start position is tried —
    unanchored find/match/gsub, always for gmatch — and +1 again when
    a backreference multiplies the attempts) — and `maxRun`; the term
    is the **largest instance's runSum multiplied by
    `binomial(maxRun+count, count)` for every other instance**
    (`a*a*cb*b*d` partitions both runs; the gmatch per-iteration term
    multiplies that factor over all instances — one start's
    backtracking). Why the run-sum carries the starts/backref factors
    once and each further segment only its per-run partition count:
    summing `binomial(runRest+E, E)` over the starts inside a run is
    exactly that run's run-sum term (hockey stick), so one segment's
    run-sum fully accounts the start dimension while each additional
    sequential segment contributes its own partitions — multiplying
    full run-sums per instance would cube legitimate repeated-segment
    patterns over many-run subjects (a date pattern over a large
    text). Single-instance patterns keep exactly the previous model's
    term. Estimator cost is bounded: at most 8 distinct dangerous
    shapes are scanned (a 9th saturates, conservatively), repeated
    identical instances hit the cache (no rescans), and the instance
    list is capped at 1024 (beyond saturates).
    Calibrated against native Lua: anchored `a*a*c` over an `'a'` run of
    4000 makes ~`binomial(4002,2)` = 8M attempts (~45 ms native); since
    FIX9 the partitions term carries the `× W` factor (`×5` for `a*a*c`),
    so the default 5M budget rejects `R > ~1413` before delegating; the
    12-star probe (`R=48`) is astronomically over. Runs without a failing
    suffix are linear (`R/16`); **since FIX6 EVERY unanchored pattern is
    additionally charged the literal-scan shape** `F × W` —
    the old model gated it on "no quantified items", which a can-empty
    quantifier prefix escaped (`"b*" .. rep("a",5000) .. "b"` over
    `rep("a",100000)` closed only its tiny `b*` segment — runSum 0
    over an all-`a` subject, a 3-unit term — while every start
    recursively compared ~5000 literal items: 2.85 s per frame, 11.4 s
    at load, measured). FIX6 charged this term at `/4` (125M for the
    probe shape — containing both budgets), but a shape **scaled to
    the budget** escaped the calibration: `F × #pattern` just under
    4× the budget charged just under the budget and burned that many
    recursive item steps — **120–177 ms per frame, 1469 ms at load**
    (deadlines 50/500 ms, FIX7 re-review). **Since FIX7 the divisor
    is 1**: the matcher does ~1 item step per charged unit (5e8 steps
    = 2.85 s, ~175M steps/s), so the most work a fitting charge can
    buy is ~5M steps (~28 ms) in a frame and ~50M (~285 ms) at load,
    inside both deadlines (`/2` would buy ~57 ms/frame — rejected;
    plain find keeps `/16`, lmemfind being genuinely faster per
    compare). The probe shape now charges 500.3M. `F` = subject bytes
    in the charset of the **gate item** —
    the first MANDATORY CHAR item (quant 0 or `+`) after skipping
    leading captures, `%f` frontiers and can-empty quantified CHAR
    items (`* - ?`, which match empty and so do not gate candidate
    starts); a leading blocker (`%b`, a backreference, `$`) or no gate
    item at all means every start is a candidate and `F` = the whole
    effective subject (no scan). **Since FIX8 the width is the
    EXPANDED per-attempt width**
    `W = #pattern + Σ (bounded capture length)` over every
    backreference item, saturating: a backreference memcmp-compares its
    whole capture at every start, so the pattern bytes understate the
    per-attempt compare width (the FIX8 probe
    `(a^295)%1×147b` over `a`^80000 has `#pattern` 592 — `F × 592` =
    47.4M fits the 50M LOAD budget — while the matcher compares up to
    295 bytes per `%1` at every start, **1124 ms at load**; `W` =
    592 + 147×295 = 43,957 charges `F × W` = 3,516,560,000 and the
    precharge rejects before the matcher runs). **Since FIX9 a
    VARIABLE capture charges its mandatory MINIMUM length instead of
    0**: `(b*a^295)%1×147b` over `a`^80000 has `#pattern` 594 and
    `F × 594` = 47,520,000 fits the load budget, but the capture's
    mandatory `a^295` content made every `%1` compare 295 bytes at
    every start, **1128 ms at load**; `W` = 594 + 147×295 = 43,959
    charges `F × W` = 3,516,720,000. **Since FIX9 the two shapes also
    COMPOSE as a product**: `term = max(segmentTerm × W, F × W)`,
    where `segmentTerm` is the dangerous-partitions term (instances
    or suffix candidates; the linear `R/16` candidate term is not
    multiplied, and the gmatch per-iteration term carries the same
    factor) — every partition walks up to `W` suffix item steps
    before failing, so charging partitions alone let `^a*a*a^500b`
    over an `a` run sized to fit the partition term (frame `R`=2000:
    `binomial(2002,2)` = 2,003,001 < 5M; load `R`=9000: 40,513,501 <
    50M) burn partitions × suffix steps, **1025 ms/frame and 19.9 s
    at load**, and the frontier-closer variant `^a*a*a^500%f[%z]b`
    **568 ms**; the product charges 2,003,001 × 505 = 1,011,515,505
    and 40,513,501 × 505 = 20,459,318,005. No suffix-position
    tracking: the full `W` multiplies even when the suffix precedes
    the segment or sits behind a frontier that fails before it is
    walked — one conservative dimension instead of another estimator
    axis, no new cap. The calibrated shapes survive because the
    literal term dominates them (y: the `b*` instance runSum is 0
    floored to 1, product = `W`; x3: segment 3 × `W` 1003 under the
    31M literal c1) or the segment term is tiny against the budget
    (v6 date ~13,500 × `W` 19; x7 anchored `^b*`+`a^5000` segment
    2 × `W` 5003); small patterns pay `W`× more segment charge
    (`a*a*c` ×5), documented conservative worst case. **Since FIX10
    the product's attempt width is `max(W, B)`**, where `B`
    (balanceScanWidth) is the subject-derived longest span a `%b`
    matchbalance scan can walk in this subject: `W` priced a `%b`
    item at its 4 pattern bytes, but the scan walks the balanced
    CONTENT, which the balance term cannot see (it only runs over
    open/close bytes) — `^a*a*%b()z` over `a`^450 `(` `c`^400000 `)`
    charged partitions `binomial(452,2)` = 101,926 × balance runs 4
    × `W` 9 = 3,669,336, fitting the frame budget, while the 451
    splits reaching `(` each rescanned the 400,002-byte span:
    **119 ms/frame** measured pre-FIX10 (count-3 segment
    `^a*a*a*%b()z` over `a`^60, **484 ms**; load-scaled `a`^1400
    `(` `c`^900000 unclosed, **823 ms** at load under a fitting
    17,677,818 charge; gmatch `a*a*%b()z` first iteration,
    **492 ms**). `B` is computed exactly per distinct `%b` pair —
    one charged subject scan per pair, at most 8 pairs (stack
    matching for open≠close, largest occurrence gap for
    open==close, unmatched opens scan to the end; more than 8
    distinct pairs, or a failed stack allocation, falls back to
    the conservative `nEff − firstOpenPos` bound in one scan, never
    saturating) — so `B` = 400,002 on the probe and the product
    charges 407,704 × 400,002 = 163,082,415,408, rejected in the
    precharge. Exactness is the fidelity side: a legitimate
    `^a*a*%b()` over `a`^10 `(` `c`^40 `)` plus 100,000 trailing
    bytes has `B` = 42 and passes exactly (an `nEff`-conservative
    width would reject it), and a gmatch over repeated small
    balanced blocks keeps `B` at the block span (proof ab5-fit).
    The literal term stays `F × W`. A `B/16` linear floor prices
    one bare balance scan after the product/max, never multiplied
    by it. The gmatch per-iteration term carries the same
    `max(W, B)` factor, with its balance floor `max(Rb, B)/16`
    applied after the product (audit: it previously priced a `%b`
    iteration at `Rb/16` = 0 over `(c^400000)`, `Rb` being only
    the open/close run). **Since FIX11 a starts floor `F × B/16`
    also applies whenever every start is tried (unanchored
    find/match/gsub, always gmatch) and a `%b` item is reachable
    from a candidate start**: FIX10 claimed the balance run term
    already prices the candidate-start dimension, so `F × B`
    would double-count — false with NO segment when the gate byte
    breaks the open runs. `a%b()z` over (`a(` ×1400) `c`^900000
    (`)` ×1400) charged 1,947,910 total (balance run term
    986,301 — 1400 isolated `(` runs plus `binomial(1402,2)` =
    982,101 for the `)` run; literal `F × W` = 9,800; `B/16` one
    scan; base/analysis/scan charge the rest), fitting both the
    5M frame and 50M load budgets, while each of the 1400 starts
    rescanned a ~904,199-byte span: **813 ms/frame, 818 ms at
    load, 812 ms gmatch first iteration** measured pre-FIX11.
    The floor uses exactly the literal term's `F` (gate-charset
    count, capped the same way — an over-cap count already
    saturates the literal term; `nEff` when a blocker/no gate
    leaves every start a candidate), `/16` like the other linear
    scan terms, after the product/literal max and never
    multiplied by it: 1400 × 904,199/16 = 79,117,412 on the
    probe, rejected in the precharge at both budgets. Anchored
    patterns try one start and keep `B/16` only; a gate byte
    absent from the subject gives `F` = 0 and no start reaches
    the `%b` item. Gmatch audit: the floor lands in c1, paid by
    the first iteration of every invocation; later iterations
    scan starts from an advanced iterator position — a suffix of
    the starts c1 priced, never a rescan of earlier starts — so
    c2 keeps its one-scan `max(Rb, B)/16` floor. Small-block
    fidelity: `B` is the exact block span, so repeated small
    blocks pay `F × blockSpan/16` (proof ac5: 5000 × `a(c^40)z`
    and 5000 × `(c^40)` pure-`%b` gmatch exact in one frame),
    and anchored/single-start `%b` over one huge span passes
    exactly (ac6). A capture-`%b` backreference re-compares at
    most `B` memcmp bytes per start beyond the priced scan.
    **Since FIX12 every `%b` width dimension uses the sequential
    width `S = min(nEff, Σ Bi)`** — the sum over `%b` ITEMS of
    `Bi`, the exact span of that item's pair (occurrences summed,
    distinct pairs still scanned once each, no new scans): the
    FIX11 audit claimed sequential items' disjoint spans make
    one `B` per start the right dimension, but disjointness
    bounds their SUM by the subject, not by `B`.
    `"a" .. ("%b()a" ×500) .. "z"` over (`a(c^1045)`) ×1000
    charged 3,935,913 total (literal `F × W` = 2,502,000; FIX11
    floor `F × B/16` = 65,437 at `B` = 1047, one block;
    base/analysis/scan the rest), fitting the frame budget,
    while each start walked up to 500 sequential blocks:
    **271 ms/frame, 267 ms gmatch first iteration** measured
    pre-FIX12; load-scaled (128-byte blocks ×8000, 1000 items)
    41,744,569 fitting the load budget, **734 ms at load**. The
    starts floor is now `F × S/16` (probe `S` = 523,500, floor
    32,718,750, total 34,152,663, rejected at frame budget; the
    same shape fits load at that total and burns ~279 ms, inside
    the 500 ms deadline; load shape `S` = 127,000, floor
    63,500,000, rejected at load), the segment product's attempt
    width `wf = max(W, S)` in BOTH the first term and the gmatch
    per-iteration term (every partition path walks the items in
    sequence), the bare/anchored floor `S/16` and the
    per-iteration balance floor `max(Rb, S)/16`. The
    `min(nEff, …)` cap is the disjointness bound itself — one
    attempt's successful spans are disjoint and a failing scan
    walks at most to the subject end, so no attempt or partition
    path scans more than `nEff` `%b` bytes; an uncapped sum
    would reject legitimate many-item patterns over small
    subjects (proof ad5 pins that passing side). `S ≥ B` with
    equality for a single `%b` item, so single-item charges are
    exactly FIX11's and ac5/ac6 pass unchanged; a capture
    containing sequential `%b` items re-compares at most its
    capture length, whose invisible part is bounded by `S` the
    same way.
    Capture-`%b` + backreference audit: a backreference to a
    capture containing `%b` re-compares up to the capture length,
    whose invisible part is bounded by `B` (`W` already adds the
    capture's mandatory minimum, `%b` contributing 2), so
    scan + compare is at most ~2`B` per reaching split against
    partitions × `B` charged, partitions ≥ reaching splits, and
    scan/memcmp bytes run far faster than the recursive item steps
    `W` is calibrated on (proof ab4/ab6 pin both sides).
    **Since FIX13 `W` charges a backreference to a capture
    containing `%b` at the capture's subject-bounded length per
    occurrence, not its minimum**: that audit priced ONE compare
    per reaching split/start, but a REPEATED backreference
    compares once per occurrence — `"(a%b())" .. ("%1" ×600) ..
    "z"` over (`a(c^664)`) ×1200 charged 4,614,725 total
    (literal `F × W` = 3,609,600 with `W` = 1208 + 600×3, the
    capture minimum; base 50,101 + analysis 154,624 + scan
    800,400; starts floor `F × S/16` = 49,950 at `S` = 666)
    fitting the frame budget, while each start captured a
    667-byte block and compared it up to 600 times:
    **152.7 ms/frame, gmatch first iteration the same**
    (measured pre-FIX13; sequential k = 2 capture
    `"(a%b()%b())" .. ("%1" ×300)` 96.1 ms at a fitting
    3,465,750, nested `((a%b()))` + `%2`×600 159.6 ms at
    4,617,381, load-scaled 46,615,493 fitting load and
    640 ms). The per-occurrence charge is
    `min(nEff, fixed parts + Σ Bi over the %b items inside the
    capture)` — `Bi` the exact span of each item's pair,
    occurrences summed, distinct pairs still scanned once each
    (no new scans, scan charge unchanged; >8 pairs / alloc
    failure price every item at the fallback bound, an
    uncomputed width at `nEff`), propagated through nested
    captures and inner backreferences (`(a%b())(%1)%2` prices
    `%2` at the same bound). Probe: capture length 1 + 666 =
    667, `W` = 1208 + 600×667 = 401,408, literal 481,689,600,
    total 482,694,725, rejected pre-delegation at both budgets;
    the sequential capture sums both spans (1 + 334 + 334 =
    669). The `min(nEff, …)` cap is the capture-in-subject
    bound itself, so a many-`%b` capture over a small subject
    still passes and small repeated blocks pay the block span
    per occurrence, not the subject (proof ae5); the anchored
    `W/16` floor, the segment product `wf = max(W, S)` and
    gmatch c1 carry the same `W`. Captures without `%b` keep
    the FIX8/FIX9 bounded-max / variable-minimum charge
    exactly. The capture
    lengths come from a single O(#items) walk that runs only when
    the pattern has a backreference (no-backref patterns keep
    `W = #pattern` exactly): every frame tracks a maximum, a
    mandatory minimum and a subject-bounded length with a
    contains-`%b` flag — CHAR quant 0: min+1/max+1/bounded+1,
    `?`: min+0/max+1/bounded+1, `+`: min+1/bounded+1 and
    VARIABLE, `*`/`-`: min+0/bounded+0 and VARIABLE (a
    quantified run's excess is priced by the segment
    partitions), `%b`: min+2/bounded+`Bi`/contains-`%b` and
    VARIABLE, `%f`/`$` zero-width; `()` position captures
    consume a capture number but push NO frame and are never backref
    targets (the parser consumes both parens, so no `)` item
    follows — a frame would never pop and would desynchronize the
    stack; numbers > 9 are not backref targets either); nested
    captures accumulate (on close the child's minimum and
    subject-bounded length always add to the parent's, its
    maximum when bounded — `((a^25)%2)` has capture1 length 50,
    `((b*a^20)%2)` capture1 minimum 40); a `%k` to a closed
    capture adds to `W` its subject-bounded length
    `min(nEff, …)` when it contains `%b` (FIX13, per
    occurrence, never less than its minimum), else its maximum
    (bounded) or minimum (variable), and a `%k` to a
    position/unclosed/unknown
    capture adds 0 and marks the enclosing capture VARIABLE
    (invalid/unfinished backrefs error cheaply in stock Lua on first
    reach, and the delegation keeps stock's own error). All length additions saturate; the open-capture stack is
    capped at 64 frames (Lua itself errors past 32 captures, so no
    legitimate pattern is affected) and beyond it `W` saturates — the
    saturated width rejects in the precharge with the quota error
    (delegation never runs, so stock's "too many captures" error does
    not surface on that path). The
    candidate count stops at `fcap = remaining/W + 1` (saturation-safe
    arithmetic, the same shape as the plain-find guard at /16). Since
    FIX5 the width is
    the FULL pattern, no `min(#pattern,64)` cap (the literal
    matcher compares up to the whole pattern at
    every candidate start, and the capped
    charge let a 10001-byte needle-shaped pattern over a homogeneous
    100000-byte subject run 344–372 ms per call at zero charge);
    anchored patterns keep the `W/16` single-attempt floor;
    `%b` items get their own term (`binomial(Rb+Eb, Eb)` over the
    longest run of open/close bytes — unanchored `%b()` on `'(((…'` is
    O(n²)). Plain find (`find` with `plain=true`) charges
    `#subject_eff/16 + #needle/16 + 1 + F × #needle/16` (`F` = candidate
    starts, full needle width for the same reason — plain needles have
    no pattern-length cap, and the candidate count saturates instead of
    overflowing when `#needle` alone exceeds 16× the remaining budget;
    the scan stops once past the budget). **Since FIX5 every analysis
    path also charges `#pattern × 128` for the estimator's own CPU**
    (parse plus the O(items × 256) segment scan — a 30-byte pattern pays
    3840, noise; a pattern at the 16384-byte cap pays 2,097,152, ~42%
    of the default frame budget, cutting a loop of such finds at ~2
    calls per frame; FIX6 raised the per-byte charge from 64 because
    the 16384-byte charset cap patterns measured the estimator at
    67 / 60 ms per call — see the scan-cost fixes below),
    and the charge is **pre-checked before the analysis runs** on every
    analysis path — the find/match/gsub pre-charge and gmatch creation
    (charged at creation, not deferred to the first iteration, so
    creating iterators in a loop pays) trip with base+analysis alone
    when the budget cannot pay for the estimator, never burning its
    CPU; the lazy first-armed-iteration of iterators created while no
    limit was armed pre-charges the analysis the same way (a trip there
    leaves the iterator armed for a retry that re-checks). **Since FIX6
    the estimator's SUBJECT scans are charged and pre-checked too**:
    one analysis runs at most ~18 of them (distinct-shape run sums,
    candidate linear/suffix scans, the `%b` run scan, the literal gate
    count), and each full scan measured ~0.38 budget units per
    byte-check (64M checks = 246 ms) — the charge is
    `extraScans × #subject / 2` (the scans beyond the one the base
    `#subject/16` already covers), **pre-checked inside the analyzer:
    a budget that cannot pay for the scans gets saturated terms and NO
    subject scan runs at all**, and it is paid where the analysis ran
    (find/match/gsub fold it into their pre-charge; gmatch creation
    pays it at creation — creating iterators in a loop over a
    many-shape 1 MiB subject pays per creation, ~4.2M units for the
    8-shape probe; the lazy path folds it into the stored first
    charge). Saturated branches that run no scans surface no scan
    charge. The segment
    scan's bitmap work is generation-tracked since FIX5 — an all-ones
    charset item (`.`-shaped) performs no 32-byte AND, and a peak
    snapshot is copied only when the intersection actually changed —
    and since FIX6 the AND itself is **64-bit-word-wise with a fused
    superset skip** (a word whose current value has no bits outside the
    item is already the AND result; repeated complement-set or class
    items whose intersection equals the item do no AND work at all)
    and **`%class` bitsets are cached per parse** (the 11 class letters
    computed at most once per parse, memcpy after — `rep("%a*")`
    patterns used to loop 256 ctype tests per item) —
    with unchanged semantics (same instances, peaks and terms for every
    pattern; the a–aa proof rows are the regression net). Patterns
    longer than 16384 bytes, and **since FIX6 pattern subjects
    (the effective subject of find/match/gsub, the whole subject of
    gmatch creation, the subject of a lazy gmatch iteration) longer
    than 1 MiB**, are rejected with a quota error while a
    limit is armed (documented caps; plain find is exempt from the
    subject cap — lmemfind plus its F charge — and an init offset that
    brings the effective subject under the cap passes). `gmatch`
    charges the base plus the
    analysis charge and the scan charge at creation and wraps the
    returned iterator in a closure: **since FIX6 the full first-charge
    (`4 +` the full term, the literal term included) applies to the
    first iteration of EVERY external invocation** — the state table
    remembers the invocation serial in which it was last paid, and a
    new external entry means a fresh budget, so a match-then-failing
    tail iterator re-pays it and trips up front in every later frame
    (a one-match-per-frame gmatch over a candidate-rich subject pays
    the full scan estimate every frame, conservative by design) —
    later iterations of the same invocation pay `4 +` the per-start
    term, and after the
    iterator's first empty return only a token charge remains.
    Iterators created while no limit is armed defer their analysis to
    their first iteration under an armed limit (the wrapper reads the
    subject and pattern back from the original closure's upvalues),
    closing the `SetQuota(0)` → create iterator → re-enable sequence.
    **This is a conservative worst-case estimate**: some legitimate
    calls whose actual match would be fast are rejected — an unanchored
    quantifier pattern over a long homogeneous run with a failing
    suffix (the per-instance factors keep repeated-segment patterns
    cheap on short runs — the proof's v6 fixture family — but long-run
    subjects still trip), since FIX5 a **long needle/pattern
    that would actually match over a subject with many first-byte
    candidates** (`F × #needle/16` can exceed the budget even though
    the one true match would compare cleanly — the proof's w8 fixture
    family keeps the passing side of that line exact, though the same
    5000-byte needle that passes a LOAD at `5000×5000` = 25M since
    FIX7 is rejectable in a 5M frame), since FIX6 also a
    **long literal run behind a can-empty quantifier prefix**
    (`F × W` is the bound since FIX7/FIX8), a **pattern call over a >1 MiB
    subject**, and a **one-match-per-frame gmatch over a
    candidate-rich subject** (the full first charge re-applies per
    invocation). Plain find,
    anchored patterns and short runs are the cheap paths.
  - `string.format`: `(format + string arguments)/16 +` the widest parsed
    width/precision `/16` — **since FIX6 string arguments are charged at
    /2 instead of /16 when the format contains a valid `%q` conversion**
    (`%q` walks every argument byte and can more than double it —
    quotes, backslashes and control bytes become multi-byte escapes,
    and `format("%q", rep("\1a",500000))` ran ~2-3 MB of work at ~65k
    units under the /16 charge; `%%q` false positives charge the same
    conservative /2); a huge width like `'%100000000d'` is rejected
    up front (Lua itself caps real widths at two digits, so some specs the
    original would reject as invalid conversions are rejected by the
    charge first); `string.byte`: range/4; `string.pack`:
    format + string-argument bytes/16; `string.unpack`:
    (format + subject)/16; `string.packsize`: format/16.
  - `table.sort`: `n×ceil(log2(n+1))` comparisons plus
    `n×ceil(log2(n+1))×min(maxLen,256)/16` where **since FIX6 maxLen is
    the maximum string length over ALL elements of a real table** (the
    walk rawgeti/rawlen's every element with an early stop at the 256
    clamp, O(n) C work bounded by the comparisons charge it feeds; the
    old 3-element sample at indices 1, `n/2`, `n` was evadable by
    putting short strings exactly there and long common-prefix strings
    elsewhere, running the full memcmp work at a comparisons-only
    charge; userdata-with-`__len` tables keep the previous behavior —
    no length term, `lua_rawgeti` cannot see adapter elements); a
    comparator function's own VM work is hook-counted on
    top; `table.move`: element count; `table.insert`/`table.remove`:
    shifted-element count; `table.unpack`: range/2; `table.concat`:
    element count (the allocator already charges its result buffer).
  - `utf8.len`/`codepoint`/`offset`: subject/16 (the utf8 table may be
    absent — guarded); `tonumber` (string form): length/16; `rawequal`
    (two strings): `min(len)/16`.
  Replacing fields of the `string` table also covers method syntax
  (`("x"):find(...)`) because the string metatable's `__index` IS that
  same table (asserted by the proof). Wrappers are only installed for
  fields that actually hold the stock function (a host may have removed a
  library), so absent functions keep raising "attempt to call a nil
  value" exactly like stock. Host-side setup — `luaL_openlibs`, the socket
  prelude, the compile step of `lua_load`, coercion of host values,
  `lua_close` — runs at invocation depth 0 and is never charged or denied.
- **CPU (wall-clock deadline)** — every external invocation and every
  callback batch gets a deadline derived from the instruction limit:
  `clamp(instructionLimit/100000, 5, 50)` ms (200k → 5 ms, 5M → 50 ms; limit 0
  disables the deadline) — **except a load's chunk run, which gets the
  one-shot load budget below**. An invocation's deadline never extends past its
  batch's. It is checked at external-invocation entry, in the count hook, in
  the wrappers, and in the allocator on sizable operations (growth ≥ 64 KiB
  and frees of blocks ≥ 64 KiB). A trip sets the same sticky flag as the
  instruction budget; the allocator denies the current allocation, so the
  error usually surfaces as the `(work budget)` variant. **Since FIX3b the
  wrapper checkpoint reads the clock throttled** (measured rationale: the
  socket E2E's byte-wise verify loop — `data:byte(i)` twice per byte over
  64 KiB, 131k wrapper calls / 262k clock reads per frame, only ~0.7M
  charged instructions — measured 52–55 ms per frame against the 50 ms
  deadline and died mid-verify, while the identical loop with the quota
  disabled took 32 ms: ~20 ms of pure clock-read platform cost
  (wasm `clock_gettime` → JS `performance.now`) eating the user's budget;
  single-read loops measured 35 ms armed vs 16 ms off). Between two real
  reads the checkpoint only counts: it reads when ≥ 256 wrapper
  checkpoints have accumulated since the last read **or** ≥ 4096 charged
  units have advanced since it (a heavy pre-charged call crosses the
  instruction arm in its own post-check), and the counters are pre-armed at
  every external invocation entry so the first checkpoint of each
  invocation always reads. Residual overshoot: at most 255 light wrapper
  calls or < 4096 charged units can pass an already-tripped deadline
  between two reads; the hook (10k instructions) and allocator (≥ 64 KiB)
  checkpoints are unchanged. **Since FIX4 the pattern wrappers force the
  post-delegation read** (`string.find`/`match`/`gmatch`/`gsub` and the
  gmatch iterator): a single underestimated matcher call is exactly the
  shape the throttle cannot see — few calls, few charged units, so
  neither arm ever crosses — while the delegated call can burn hundreds
  of milliseconds inside one C call that no other checkpoint reaches
  mid-flight (the count hook only fires between VM instructions). Pattern
  calls are rare and heavy enough that one real clock read each is noise;
  the u5 byte-verify loop (131k calls/frame) never touches them. No budget
  number changes: frame 5M/50 ms,
  load 50M/500 ms, batch aggregate and memory are all intact.
- **CPU (load chunk-run budget)** — the chunk run of a load
  (`mScriptContextLoadVF`'s second half: the engine runs the just-compiled
  chunk) is a one-shot, host-initiated external invocation — the
  adapter-shaped top-level init path — not a recurring 60 Hz frame callback,
  so it derives its own finite budget from the **configured** limit:
  - effective instruction limit = **10× the configured limit**, saturating
    (the bridge accepts limits up to `INT_MAX`; the engine counts in
    `uint64_t`, so the multiply never wraps);
  - deadline = `clamp(instructionLimit/10000, 50, 500)` ms (default 5M →
    **50M instructions / 500 ms**; 200k → 50 ms; 1 → 50 ms, but the
    10-instruction budget trips first);
  - configured limit 0 = unlimited for both (explicit).
  Every per-invocation ceiling — the count hook, the allocator work charge,
  the heavy-C wrapper charges and the pattern estimator's ~2× cap and
  remaining budget — enforces this **effective** limit; batch-aggregate
  checks keep the **configured** limit, so a load with a batch open never
  buys aggregate headroom. A load entered while another invocation is
  running (nesting depth > 0) gets **no** new budget: it shares the outer
  invocation's. The memory cap is unchanged in loads. Justification
  (measured): the socket proof's legitimate top-level init — 4 loops of
  2000 socket operations through the shim's per-object closures — runs
  ~71 ms / ~1.3M instructions: 26% of the 5M instruction budget, but past
  the 50 ms frame deadline, so the socket proof failed its load before this
  round. Containment of an abusive top-level loop is still finite: it is
  cut at ≤ 500 ms (plus one C unit of overshoot), once per load — not per
  frame. Alternatives rejected: raising the global deadline (would weaken
  per-frame contention), exempting socket operations from the quota (a
  free CPU bypass), and restructuring the socket proof into callbacks
  (would hide the real adapter init pattern the budget must support).
- **Callback batch aggregate** — all callbacks fired by one outermost
  `mScriptContextTriggerCallback` (a `frame`, `start`, `keysRead`, … event)
  share **one** aggregate instruction budget with the same ceiling as the
  per-invocation limit, plus one deadline anchored at the start of the batch.
  A nested trigger (`emu:runFrame()` inside a frame callback) joins the
  running batch instead of resetting it. Once the aggregate (or the batch
  deadline) is exhausted, each remaining callback of that batch **fails fast
  without executing** and records one quota error (message variant
  `(callback batch exhausted)`); the next batch starts fresh. Invocations
  outside any batch (a load's chunk run) are bounded only by their own
  per-invocation budget (the load budget above); the aggregate always
  uses the **configured** limit, even when a load runs with a batch open.
  Trade-off: a legitimate script with many heavy
  callbacks in one frame is cut at the shared ceiling even if each individual
  callback would fit its own budget — raise the quota for such scripts.
- **Anti-bypass** — the engine replaces `pcall`, `xpcall`,
  `coroutine.resume` and `coroutine.wrap` with C wrappers installed right
  after `luaL_openlibs`, before any script (or the socket prelude) can run.
  They delegate to the stashed originals from the Lua registry, so
  pass-through behavior is identical when the quota has not tripped; when the
  sticky quota flag is set, a caught error is re-raised, so a quota error
  cannot be swallowed by `while true do pcall(spin) end`. `coroutine.create`
  and `coroutine.wrap` install the same count hook on every new thread. The
  originals are reachable only from C; on this bridge the `debug` library is
  cleared by the sandbox prelude, so scripts cannot recover them.
- **Hook always installed** — the count hook is armed on the main thread and
  on every coroutine thread **regardless of the current limit**, and
  `mgs_script_set_quota` never removes it. With limit 0 the hook, the
  allocator charges and the aggregate only count — nothing trips. This closes
  the `SetQuota(0)` → create coroutine → re-enable bypass: a thread born
  while the quota was disabled would otherwise run unhooked forever.
- **Sticky trip** — once the quota fires, the allocator denies all further
  **growth** inside that invocation (frees and shrinks always pass) so heavy
  C cannot keep working after the trip; the count hook re-raises the marker
  error at the next VM instruction boundary. The quota error literals are
  pinned string objects in the Lua registry (Lua does not deduplicate long
  strings, so raising from a literal would allocate — and allocation is
  denied after a trip).
- **Errors** — every non-OK status out of the protected call around an
  invocation or `lua_load` (runtime, memory, GC-metamethod, syntax) is
  captured, classified, counted, cleaned off the stack, and stored as
  `lastError`/`lastErrorCode`. Classification precedence: a memory-cap denial
  wins over a CPU trip (more specific when both happened); a CPU trip wins
  over the generic `LUA_ERRMEM` branch (the allocator denies growth to
  enforce the work budget/deadline, and `LUA_ERRMEM` is Lua's only signal
  for a failed allocation). Consecutive identical errors are logged once (the
  counter still tracks each occurrence); that suppression is observable via
  stat 9. Invocations run inside a single protected call (argument
  translation included), so an allocation denial at any point of an
  invocation is a recorded quota error, never an unprotected panic.

**Defaults (decision).** The engine default is finite and generous: 5,000,000
instructions per external invocation and 32 MiB of Lua memory
(`mSCRIPT_LUA_DEFAULT_*`). The bridge tightens memory per session in
`mgs_script_init` to the **Family Mode defaults: 5M instructions / 16 MiB**
(`MGS_FAMILY_*`), re-applied on every `mgs_script_restart`; a load's chunk
run derives 50M instructions / 500 ms from the same configured limit (the
load budget above). Justification:
the measured baseline of one fresh context (openlibs + socket prelude + sandbox
prelude + `emu` adapter) is ~38 KB of Lua-allocator memory, so 16 MiB is ~450x
headroom; 5M VM instructions plus the 50 ms wall-clock deadline and the
allocator/wrapper work charges is roughly two orders of magnitude beyond any
sane per-frame script, and the 10×/500 ms load budget covers one-shot
adapter init (measured: the socket proof's ~71 ms / ~1.3M-instruction
top-level) with ~7× time headroom while staying finite. Coverage
qualification: every runaway *measured* (VM
spins, allocation storms, heavy-C loops, and the pattern shapes the estimator
recognizes — see the q–w gate rows) is cut at ≤ ~52–60 ms/frame, and an
abusive top-level load at ≤ ~500 ms once; a pathological
shape the pre-charge estimator does not recognize remains bounded only by the
deadline checkpoints (the residual above), not by a hard mid-call cut. The
engine default is finite rather than unlimited because this fork is a Family
Mode product first; hosts can raise/remove limits via `mScriptEngineLuaSetQuota`
(upstream-only users can pass 0/0 to disable).

## Family Mode surface

Before loading user scripts, a Lua prelude clears `io`, `os`, `package`,
`debug`, `require`, `dofile`, `loadfile`, `load`, and `socket`. Script filenames
have no slash so the engine does not add its `require` shim. The bridge attaches the socket only when a synchronous `mgsSocketHost` is
provided; storage and raw input script APIs remain unattached. String, table, math,
coroutine, utf8, print, warn, callbacks, and `emu` remain available. `emu`
intentionally exposes memory of player 0's own core. With the quota work the
sandbox is surface reduction **plus** CPU/memory containment, but it is still
not a complete isolation boundary (residuals below).

## Lifecycle: attach, detach, `"start"`, restart

`"start"` is delivered **exactly once per handler per attach epoch**:

- a `"start"` handler registered by a script is born **pending** for the
  current attach epoch;
- the natural fires — the initial attach in `mgs_script_init`, the reattach
  inside `mgs_load_rom`, each `mgs_script_attach_core()` transition, and every
  successful `mgs_script_load`/`mgs_script_restart` while attached — deliver
  **only handlers still pending**, and mark each one delivered **before**
  invoking it (exactly-once even if the handler errors). A second load
  therefore fires only the handlers registered by that load (or still pending
  from before) — it never re-fires delivered handlers, so repeated loads
  cannot duplicate init/socket setup;
- detaching (`mgs_script_detach_core`, the ROM swap in `mgs_load_rom`,
  `mgs_script_quit`) marks every `"start"` handler pending again: the next
  attach epoch re-delivers each one exactly once;
- `mgs_script_fire_start()` is host-driven and fires **all** handlers
  (delivered or not), marking pending ones delivered;
- a handler registered during a `"start"` dispatch stays pending for the next
  natural or explicit fire (no dispatch loop). A delivered one-shot skipped by
  a natural fire is neither run nor removed.

Consequence for the two script patterns: a deferred-init script
(`if emu then init() else callbacks:add("start", init) end`) loaded while
detached sees `emu == nil`, registers the handler, and wakes on the attach
fire; the same script loaded while attached runs `init()` directly and
registers no handler, so the load fire is a no-op for it. A script that
registers a `"start"` handler unconditionally wakes on the load fire of the
load that registered it — and only that one. While detached, core→script
callbacks (`frame`, `keysRead`, …) do not fire at all — `emu` is removed from
the context and the Lua global.

`mgs_script_restart(ptr, len)` = `mgs_script_quit()` (detach + release the
context; old globals, callbacks, error state and quota stats all dropped) +
`mgs_script_init()` (the synthetic or real core is **preserved**; Family Mode
quota defaults re-applied; the attach fire reaches no handlers because the
context is empty) + `mgs_script_load` (natural fire on success). A load
failure (e.g. syntax error) leaves a **fresh, empty** context — no old
callbacks or globals survive — and returns the load error (`-4`); the next
`mgs_script_restart` with a valid script recovers.

## Synthetic proofs

After building, from the repository root:

```sh
node mgba-splitscreen/web/proof/proof-node.mjs          # wave-2 regression
node mgba-splitscreen/web/proof/quota-proof-node.mjs    # wave-3 quota proof (a-aa)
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
  budget: cut at the limit (`instr_last` 200003), quota error each frame,
  host frames keep advancing, bounded wall time. Phase 2 registers the host
  counter **first**: with the batch aggregate, callbacks dispatched after the
  budget is exhausted are skipped for that frame, so the witness must run
  before the spin (with two handlers the dispatch order is the registration
  order) — a semantics-required adjustment of the wave-3 original.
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
- **j. heavy-C default quota (new, the review probe)** — a frame callback
  running 300× `string.rep('x', 4 MiB)` + `collectgarbage('collect')` under
  the **default** 5M/16 MiB quota: one quota error per frame, host frames
  keep advancing, the C work is charged (`instr_last` ~1.8M–2.9M instead of
  the bypass's 0), per-frame time clamped by the 50 ms deadline (~52–60 ms
  measured vs ~7.7 s uncontained).
- **k. heavy-C small budget + pcall (new)** — the same probe under a 200k
  budget: the `string.rep` estimate (4 MiB/16 = 262144) trips **before** any
  of the 4 MiB work happens (`instr_last` 262148, ~0.4 ms per contained
  frame); a `pcall` wrapped around the loop cannot escape (re-raised, one
  quota error per frame).
- **l. aggregate cap (new)** — 50 spinning frame callbacks @200k: every frame
  does real emulated work (per-frame core cycles > 0 via `mgs_get_stats`),
  50 quota errors per frame (1 trip + 49 fail-fast), the batch aggregate
  stays at the shared limit (+ one hook interval: 200003 ≤ 220000), and the
  frame time is ~1.6–1.8 ms (60 ms/frame before the aggregate). The host
  witness is the core's own stepping stats, not a "host counter registered
  first" frame callback: the callback table dispatches in **bucket order**
  (`id & (tableSize-1)`), not registration order, so with 50+ handlers ids
  8/16/24/32 land in bucket 0 and iterate before an early-registered counter
  — a separate, order-independent witness is the deterministic choice.
- **m. aggregate invisible to legit sets (new)** — 50 light frame callbacks
  incrementing a counter: all 500 runs over 10 frames execute, zero quota
  errors, batch aggregate 0.
- **n. start exactly-once (new)** — load1 registers A (A=1); load2 registers
  B (A=1, B=1 — A is NOT re-fired); load3 registers nothing (unchanged);
  detach+attach (A=2, B=2); explicit `fire_start` (A=3, B=3).
- **o. SetQuota(0) coroutine bypass (new)** — with the quota disabled, a
  coroutine that spins 400k iterations and yields is created and resumed
  (bounded, no trips — limit 0 never trips); after re-enabling 200k, the
  resume is contained (the hook was armed all along), and a main-thread spin
  activated afterwards is contained every frame with the host advancing.
- **p. wrapper fidelity (new)** — `string.rep` (separator, `n=0`, negative
  `n`, length, number coercion `string.rep(123, 2) == "123123"`),
  `collectgarbage('count')` (number > 0), `table.concat` (numbers with
  separator, plain), and the original argument errors (missing `n`:
  "number expected, got no value"; missing `s`: "string expected, got no
  value"; `collectgarbage('bogus')`: "invalid option") — all identical
  through the wrappers, zero errors recorded. Known cosmetic divergence: the
  function name inside an argument-error message is `'?'` (the original is
  called from a C wrapper), same class as the documented `coroutine.wrap`
  position-info divergence.
- **q. pattern backtracking containment (FIX2, the re-review probe)** —
  at the **default** quota, a pre-built 48×`'a'`+`'b'` subject and the
  anchored 12-star pattern `^a*a*…*c$`: rotating frame callbacks run
  `s:find(pat)` (the exact probe, method syntax), `string.match`,
  `string.gsub`, a `gmatch` iterator's first call, and a `pcall`-wrapped
  variant. 20 frames: one quota error per frame (the pre-charge rejects
  `binomial(48+12,12)` ≈ 1.4e11 attempts before the matcher runs), host
  frames advance 20/20, ~0.4 ms/frame (one uncontained call was >15 s).
- **r. plain-find loops (FIX2)** — at the default quota: a loop of up to
  100000 `big:find('b', 1, true)` calls on a pre-built 4 MiB subject
  (the n_eff/16 base charge alone contains it: ~19 calls per 5M budget;
  was 871 ms/frame), plus a long-needle phase — a single
  `big:find(a^100000 b, 1, true)` per frame, rejected up front by the
  F-term every frame, fast.
- **s. new-wrapper fidelity (FIX2)** — 94 exact-result checks across
  three loads (each load's chunk run is one invocation with its own load
  budget — 500 ms at the default since FIX3; the fixtures were sized for
  the old 50 ms deadline and still fit trivially, so the split is kept):
  find/match
  captures and dates, anchored patterns, init offsets incl. negative,
  plain find, classes/sets/`%b`/`%f`/backreferences, gmatch word
  iteration (incl. the 5.4 `init` argument), every gsub replacement form
  (string/function/table/`%1`, limit `n`), format widths, sorts (numbers/
  strings/comparator), move/insert/remove/concat/unpack, utf8
  len/codepoint/offset, tonumber, rawequal, byte/pack/unpack/packsize,
  method syntax `("x").find == string.find`, stock error texts through
  `pcall`, and legitimate larger uses (find `%d+`/`%d+x` over ~256 KiB,
  gsub/gmatch over ~64 KiB, a plain find at the end of a 4 MiB string).
  Zero errors.
- **t. other heavy-C containment (FIX2)** — at the default quota, four
  loops: `table.sort` on a pre-built 50k-element table of 85-byte strings
  (the reviewer's 200k reverse-sorted 7-char fixture exceeded the 50 ms
  load deadline this fixture was shrunk under; the FIX3 load budget
  (500 ms) would fit its build, but the fixture is kept for continuity
  with the recorded gate numbers and still exercises the same charge
  model),
  `utf8.len` on a 4 MiB string, a single `string.format('%100000000d', 1)`
  per frame, and `table.move` on a 200k-element table. One quota error
  per frame each, host advancing; the sort/format phases trip the
  pre-charge instantly (~0.4 ms/frame), utf8/move are deadline-clamped
  (~51–52 ms/frame).
- **u. load chunk-run budget (FIX3)** — the load's chunk run is a
  one-shot host invocation with its own finite budget (10× the
  configured instruction limit; `clamp(limit/10000, 50, 500)` ms —
  default 50M/500 ms), replacing the frame-recurrence deadline that
  made the socket proof's legitimate ~71 ms / ~1.3M-instruction
  top-level init fail:
  - **u1** a big legitimate top-level load (150k-entry table build + 40
    read passes; measured Lua memory peak ~8.4 MiB, half the 16 MiB cap)
    loads under the default quota with `instr_last` between the 5M frame
    budget and the 50M load budget, wall time between 50 ms and 500 ms,
    zero new quota errors, and selectors 11/12 reporting the derived
    50,000,000 / 500 (selector 0 still reports the configured 5M);
  - **u2** an abusive top-level `while true do end` fails the load
    contained (`-4`, quota-instructions, near the load budget — not
    hanging), and a good load right after succeeds (host alive);
  - **u3** `set_quota(1, mem)`: the derived load budget is 10
    instructions / 50 ms (selectors 11/12), the spin load fails fast and
    contained (no abort — the entry is allocation-free), and a good
    load works after restoring the default quota;
  - **u4** after a big load, 5 frames with a spinning frame callback
    are still contained by the FRAME budget: one quota error per frame,
    host frames advancing, ms/frame far below the load deadline (no
    budget leak from the load into frames);
  - **u5 (FIX3b)** a frame callback verifying 64 KiB byte-wise with
    `data:byte(i)` twice per byte — the socket E2E host's
    `verify_bytes` shape, 131k wrapper calls per frame — completes
    under the DEFAULT quota: the completion marker increments on
    every frame, zero quota errors, checksum matches, and the frame
    fits the 50 ms deadline with margin (before FIX3b this exact
    shape died mid-verify on ~20 ms of clock-read platform cost —
    the E2E timeout).
- **v. repeated sequential dangerous segments (FIX4)** — the re-review
  probe family `^(a*a*c)^5a*a*d` over `(a^12c)^5a^12b`: the estimator
  now registers one INSTANCE per closing (identical sequential
  segments multiply: 546 × `binomial(14,2)`^5 = 3.4e12 attempts vs the
  old deduplicated 546), and the pattern wrappers force a real clock
  read after delegating. All at the DEFAULT quota, host frames
  advancing:
  - **v1** anchored, rotating `s:find`/`string.match`/`string.gsub`
    per frame (the exact probe): one quota error per frame for 20
    frames, contained ~instantly (one uncontained call was 544 ms);
  - **v2** the same shape WITHOUT `^` (E=3, every start position):
    `find` per frame, one quota error every frame (one uncontained
    call was 4.1 s);
  - **v3** the load-time R=14/k=6 variant built and called at top
    level: the load fails contained (`-4`, quota-instructions, fast —
    was rc 0 after 1443 ms), and a good load succeeds right after;
  - **v4** a `gmatch` iterator over the unanchored shape: the first
    iteration per frame carries the full term and is rejected every
    frame;
  - **v5** R/k variants rotating per frame — (R=8,k=5) 225×45⁴ = 9.2e8,
    (R=6,k=6) 168×28⁵ = 2.9e9, (R=20,k=3) 693×231² = 3.7e7, all over
    the 5M budget — plus a distinct-segments control
    (`a*a*cb*b*de*e*g` over `a³⁰cb³⁰de³⁰f`, anchored, 496³ = 1.2e8)
    that the old candidate product already contained and the instance
    model must keep contained;
  - **v6** legitimate fidelity: a fresh context runs repeated segments
    that MATCH (`^(a*a*c)^3$` over `"aac"`×3, exact start/end), a
    distinct-segment match, a small gmatch over a repeated-segment
    pattern, and a date-pattern find/match/gsub over a 100-date text —
    9 exact-result checks, zero errors, zero quota errors (scenario
    s's 94/94 also re-passes on the same build).
- **w. %f frontier blocker, full-width literal charge, analysis charge
  (FIX5)** — the re-review findings of the FIX4 re-review, all at the
  DEFAULT quota, host frames advancing. Before FIX5 (measured on the
  FIX4 build of this worktree): the frontier was transparent to the
  estimator, so `^a*a*%f[%z]` over `a`^4000 `b` ran **159.6 ms/frame**
  (coordinator: 155–194), unanchored `a*a*%f[%z]` over `a`^600 `b`
  **724 ms/call** (coordinator: 801), the load-time R=12000 variant was
  contained only at the delegated call's own exit after **1415 ms**
  (coordinator: rc 0 after 1494 ms on pre-FIX4); the literal/plain
  charge capped the needle width at `min(len,64)` while lmemfind
  compares up to the whole needle at every candidate (`a`^10000 `b`
  over `a`^100000: **344–372 ms/call**, zero charge); and a pattern at
  the 16384-byte cap (`rep(".*",8192)`) cost the **estimator itself
  ~31.2 ms/frame** while being charged ~`#p/16` (8192 items × 256 bytes
  × (32-byte bitmap AND + peak-snapshot memcpy per byte per item)):
  - **w1** anchored `^a*a*%f[%z]` over `a`^4000 `b`, rotating
    find/match/gsub per frame — the frontier now closes the count-2
    segment (term `binomial(4002,2)` = 8,006,001 > 5M): one quota
    error per frame, rejected before the matcher runs;
  - **w2** the same shape without `^` (E=3, `binomial(603,3)` ≈ 36M):
    rotating find/match per frame, one quota error every frame;
  - **w3** the load-time R=12000 variant (`binomial(12002,2)` ≈ 72M >
    the 50M load budget): the load fails contained `-4` in ~1 ms,
    quota-instructions with the marker, and a good load succeeds right
    after;
  - **w4** `gmatch` on the w2 shape: the iterator's first call per
    frame carries the full term and is rejected every frame; and the
    lazy variant (iterator created while the quota is 0 — **FIX6 fixed
    the mechanics: the old restartWith loaded the whole script at the
    DEFAULT quota first and only then disabled it, so the iterator was
    analyzed at creation and the lazy path never ran; now the restart
    loads only the host placeholder, the quota is disabled BEFORE the
    iterator-creating script loads, and the default is re-enabled
    before any frame**, the same ordering scenario o uses for its
    coroutine) is contained at its first ARMED iteration — the lazy
    path pre-charges
    the analysis, analyzes, and the first-iteration term then rejects;
    a trip leaves the iterator armed for a retry that re-checks;
  - **w5** quantifier/class/set variants rotating per frame over
    `a`^4000 `b` — lazy `^a-a-%f[%z]`, greedy `^a+a+%f[%z]`, class
    `^%a*%a*%f[%d]` (the `%a` run includes the trailing `b`, R=4001),
    set `^[a]*[a]*%f[%z]` — all count-2 closings over a 4000-run,
    `binomial(4002,2)` > 5M each, one quota error per frame;
  - **w6** the full-width literal charge: `a`^10000 `b` over
    `a`^100000 built at load, the frame callbacks rotating plain find,
    pattern find, match, gsub and the gmatch first iteration — every
    variant rejected up front (charge `100000×10001/16` = 62.5M; the
    pattern/gsub/gmatch variants of the same shape measured up to ~1 s
    per call uncontained on this machine);
  - **w7** the pattern-cap / estimator-cost shape, `rep(".*",8192)`
    over `"abc"`: (i) one find per frame must SUCCEED with the exact
    result 1..3 (charge = base + the 2,097,152-unit analysis charge
    (plen×128 since FIX6) + the no-gate literal term
    `3×16384` = 49,152 since FIX7 + a linear term of 0 < 5M), zero quota
    errors, and be fast — the
    generation-tracked bitmap scan (all-ones items skip the AND,
    unchanged intersections skip the snapshot copy) cut the estimator
    from ~31.2 ms/frame to ~6.5 ms/frame on this machine; (ii) a
    capped loop of finds in one frame is cut mid-way by the quota
    error every frame — the analysis charge exhausts the 5M budget in
    ~2 calls (2 complete + the pre-check trip that never analyzes,
    since FIX6 raised the charge to plen×128);
  - **w8** fidelity on both sides of every new charge, fresh context,
    zero errors: leading-frontier word patterns (`%f[%a]%a+` over
    `"  hello world"` find 3..7 / match `"hello"` / gmatch
    hello,world; `%f[%w]%w+` find 3..7) stay LINEAR and exact; a
    trailing segment closed by a frontier (`%a+%f[%A]` over
    `"hello "` 1..5; `^a*a*%f[%s]` over `"aaa "` 1..3) is charged
    ~`binomial(R+2,2)` and passes on ordinary words; a frontier gsub
    word shape (`%f[%w]%w` → `string.upper`, `"Hello World"`, 2) is
    exact; the literal side — a 5000-byte needle that matches over a
    5000-byte subject (plain find `5000×5000/16` = 1.56M, pattern find
    `5000×5000` = 25M since FIX7 — both < the 50M LOAD budget and exact
    1..5000; the same
    pattern call is now legitimately rejectable in a 5M FRAME) and a
    long failing needle over zero
    first-byte candidates (exact nil, plain AND pattern) — 11
    exact-result checks, zero errors, zero quota errors (scenario s's
    94/94 and v6's 9/9 also re-pass on the same build).
- **x. literal+quantifier, subject cap, scan charge, estimator cost
  (FIX6)** — the re-review findings of the FIX5 re-review, all at the
  DEFAULT quota, host frames advancing. Before FIX6 (the
  coordinator's re-review measurements): a long literal behind a
  can-empty quantifier prefix (`"b*"..rep("a",5000).."b"` over
  `rep("a",100000)`) escaped the qmax==0-gated literal scan at a
  3-unit term and ran **2.85 s per frame / 11.4 s at load**; 8
  distinct dangerous shapes over an unanchored `z`^8M subject cost
  the estimator **246 ms of subject scans per call**; the charset cap
  patterns (`rep("[^a]*",3276).."[^a]"`, `rep("%a*",…)`) looped at
  **67 / 60 ms per frame** (the 32-byte AND per byte per item and the
  256-ctype class build per `%class` item outran the plen×64 charge);
  the sort sample was evadable and `%q` walked megabytes at /16:
  - **x1** the literal+quantifier frame: `big = a`^100000, `pat =
    "b*"..a`^5000..`"b"` built at load, rotating
    find/match/gsub/gmatch-first per frame — every call rejected up
    front (literal charge `100000×5003` = 500,300,000 > 5M since FIX7), one
    quota error per frame;
  - **x2** the load-time variant: the top-level find of the x1 shape
    fails the load contained (`-4`, quota-instructions, fast — 500.3M >
    the 50M load budget; was 11.4 s), and a good load succeeds right
    after;
  - **x3** the gmatch match-then-failing-tail shape: the iterator is
    created and its first iteration taken AT LOAD (exact match
    1..1001; the full first charge `4 + 31000×1003` = 31.1M fits
    the 50M load budget — the fixture needle is a^1000 with an
    a^30000 tail since FIX7, because at divisor 1 the FIX6 fixture
    would charge 175M and fail the load itself), and the frame
    callback's `it()` — the
    first iteration of a NEW invocation — re-pays the full charge
    through the FIX6 invocation-serial amortization and trips up
    front, one quota error per frame; plus the lazy-true variant
    (quota 0 before creation, the FIXED mechanics) contained at its
    first armed iteration 20/20;
  - **x4** the subject cap and the scan charge: 8 distinct dangerous
    shapes `(a*a*c)(b*b*d)…(o*o*p)` over `z`^8000000 — every
    find/match/gsub/gmatch-creation rejected by the 1 MiB cap BEFORE
    any analysis (was 246 ms of estimator scans per call); the same
    pattern over `z`^1048576 (exactly the cap, allowed): a find loop
    is cut after ~1 scan-paying call per frame (scan charge
    `8 extra scans × 1 MiB / 2` = 4.19M; the second call's scan
    pre-check saturates and no scan runs at all), and a gmatch
    creation loop pays the scan charge at the first creation and is
    bounded every frame;
  - **x5** the charset cap patterns — `rep("[^a]*",3276).."[^a]"`
    (16384 B) over `"aaa"` (exact nil) and `rep("%a*",5461)`
    (16383 B — `"%a*"` is 3 bytes per item, so the re-review's stated
    8192 items would be 24576 B, over the pattern cap and correctly
    rejected by it) over `"123"` (exact empty match 1..0): one find
    per frame exact with zero errors and ~4.3 ms/frame (the
    word-wise AND with the superset skip and the per-parse class
    cache; was 67 ms/frame), and a loop of up to 8 finds cut at ~2
    calls per frame;
  - **x6** the sort sample evasion (short strings at exactly the old
    sample indices 1, 2, n/2, n, 256-byte common-prefix strings
    elsewhere — the all-elements maxLen walk cuts a sort loop every
    frame) and the `%q` walk (`format("%q", rep("\1a",500000))` in a
    loop, contained by the /2 string-arg charge);
  - **x7** FIX6 fidelity, fresh context, zero errors: small
    `b*`+needle find/match/gsub/gmatch; the anchored
    `^b*..a`^5000..`"b"` needle over its exact match; the 8-shape
    pattern exact on a small matching subject (captures and all);
    complement-set and class shapes exact on words; a sort of
    long common-prefix strings in exact order; `%q` exact with
    control-byte escapes; a `gmatch %a+` walk over ~128 KiB with the
    exact 32768 match count (the per-invocation amortization keeps it
    cheap); and a pattern find over an 800002-byte subject (just
    under the 1 MiB cap, charge ~450k) — 18 exact-result checks, zero
    errors, zero quota errors (s's 94/94, v6's 9/9 and w8's 11/11
    also re-pass on the same build).

- **y. scaled-to-budget literal calibration (FIX7)** — the re-review
  HOLD on FIX6's `/4` divisor: a literal shape scaled TO the budget
  (`F × #pattern` just under 4× the budget) charged just under the
  budget and burned that many recursive item steps, **120–177 ms per
  frame / 1469 ms at load** against the 50/500 ms deadlines. The
  divisor is now **1** (~1 item step per charged unit; `/2` ≈ 57
  ms/frame rejected, plain find keeps `/16`):
  - **y1** frame scaled: `b?`/`b-`/`(b*)`/`b*` + `a^42..b` over
    `a^100000`, rotating find/match/gsub — literal charge 4.5M
    (`(b*)` 4.7M) of the 5M frame budget, exact nil/0 every frame,
    **zero quota errors** (the forced post-delegation clock read
    makes that the deadline proof), inside 50 ms/frame;
  - **y2** load scaled: top-level find (`b?`), match (`b-`), gsub
    (`(b*)`) of prefix+`a^450..b` over `a^100000` — literal charge
    45.3M (`(b*)` 45.5M) of the 50M load budget, exact nil/0, each
    load inside the 500 ms deadline.
  x1/x2 re-measure at the new charge (500.3M, still contained fast),
  x3's fixture is resized (needle a^1000, tail a^30000, c1 31.1M —
  stated in the proof), x7 fidelity 21/21 unchanged.

- **z. expanded-width literal charge (FIX8)** — the re-review HOLD on
  FIX7: the literal term charged the pattern bytes, but a
  backreference memcmp-compares its whole capture at every start, so
  the per-attempt compare width is the EXPANDED width
  `W = #pattern + Σ (bounded capture length)` over every backreference
  item. The probe — subject `a`^80000, pattern `(a^295)%1×147b` —
  has `#pattern` 592: `F × #pattern` = 47,360,000 fits the 50M LOAD
  budget, but the matcher compared up to 295 bytes per `%1` at every
  start, **1124 ms at load** (deadline 500 ms). `W` = 592 + 147×295 =
  43,957 charges `F × W` = 3,516,560,000 and the precharge rejects
  before the matcher runs; no-backref patterns keep `W = #pattern`
  exactly, so every FIX7 charge is unchanged:
  - **z1** frame containment, the original shape: rotating
    find/match/gsub over 20 frames at the DEFAULT quota — 20/20 quota
    errors, frames advancing, ~sub-ms per frame;
  - **z2** frame scaled-to-budget FITTING (the calibration pin):
    `a`^10000 subject, `(a^20)%1×20b` — `W` = 63 + 400 = 463,
    `F × W` = 4,630,000 < 5M (+ analysis 8,064 + base ~630):
    20/20 exact nil/0, **zero quota errors** (the forced
    post-delegation clock read makes that the deadline proof), inside
    50 ms/frame;
  - **z3** load containment, the original shape: top-level
    find/match/gsub (and gmatch FIRST-ITERATION) loads — `rc -4`
    quota each, fast (was 1124 ms), a good load right after; the
    gmatch shape asserted as the model has it (creation fits, the
    first iteration carries the saturated c1);
  - **z4** load scaled FITTING: `a`^80000, `(a^20)%1×25b` — `W` = 73
    + 500 = 573, `F × W` = 45,840,000 < 50M: find/match/gsub loads
    `rc 0`, exact nil/0, inside the 500 ms deadline each;
  - **z5** variants: can-empty prefix `b*..(a^295)%1×147b` (gate
    still `a`, frame-contained); class/set capture `([a]×295)%1×147b`
    (load-contained); **nested discriminating** `((a^25)%2)%1×20b`
    over `a`^5000 (plen 72, `W` = 72 + 25 + 20×50 = 1,097, `F × W` =
    5,485,000 > 5M must trip — a naive capture1=25 would charge
    2,985,000 and fit); **multiple captures discriminating**
    `(a^30)(a^30)(%1%2)×10b` over `a`^10000 (plen 105, `W` = 105 +
    10×60 = 705, `F × W` = 7,050,000 > 5M must trip — counting only
    %1 would fit); **variable capture** `(a*)%1×147b` (W adds 0 by
    design; the SEGMENT term contains it, `rc -4` fast); **anchored**
    `^(a^295)%1×147b` (single attempt, floor `W/16` = 2,747: load
    `rc 0` exact nil, fast); **position capture inside a bounded
    capture** `((a^295)())%1×147b` over `a`^80000 at load (the
    audit escape: the zero-width `()` consumes capture 3, capture1
    keeps bounded length 295 — plen 596, `W` = 596 + 147×295 =
    43,961, `F × W` = 3,516,880,000 >> 50M, `rc -4` fast; a walk
    that pushed a frame for the `()` would leave capture1 unclosed
    in the walk, every `%1` would add 0, and `80,000×596` =
    47.68M would FIT the load budget — the matcher would run the
    full HOLD);
  - **z6** legitimate backref fidelity, run in a frame callback,
    zero errors of any kind, 12 exact checks: `(ab)%1%1` over
    "ababab" (find 1..6; match returns the capture "ab"), `(%a+)%s%1` over "hello hello" (capture "hello"),
    `((a)(b))%2%3%1` over "ababab" (nested captures), `(a^100)%1`
    over `a`^200 (find 1..200), `()(a^10)%2` over `a`^20 (position
    capture numbering), `((a^10)())%1` over `a`^20 (position capture
    inside a bounded capture — the `()` consumes capture 3, capture1
    keeps length 10 and `%1` repeats it: exact find 1..20), gmatch
    `(%a)%1` over "aa bb aa" (yields
    a, b, a), anchored `^(a^100)%1$` over `a`^200, and the invalid
    backref `pcall(string.match, "aaa", "%1")` failing with stock's
    own "invalid capture index %1" message through the delegation.
- **aa. variable-capture minimum + segment × width product (FIX9)**
  — the re-review HOLD, three composition escapes of the
  `max(segmentTerm, F × W)` model with `W` adding 0 for a variable
  capture: **(1)** `(b*a^295)%1×147b` over `a`^80000 (`#pattern`
  594, `F × 594` = 47,520,000 fits the load budget, every `%1`
  comparing the mandatory 295 bytes — **1128 ms at load**); **(2)**
  `^a*a*a^500b` over an `a` run sized so partitions fit the budget
  (anchored literal term only the `W/16` floor; every partition
  walking the ~500-item suffix — **1025 ms/frame, 19.9 s at
  load**); **(3)** `^a*a*a^500%f[%z]b`, same product through a
  frontier closer (**568 ms**). FIX9 charges a variable capture's
  mandatory MINIMUM length in `W` and composes
  `term = max(segmentTerm × W, F × W)` (linear `R/16` term not
  multiplied; no suffix-position tracking):
  - **aa1** escape 1 containment frame+load: 20/20 quota errors in
    frames; load find/match/gsub/gmatch-first `rc -4` each, fast
    (was 1128 ms), good load after;
  - **aa2** escape 1 scaled FITTING frame+load: `(b*a^20)%1×20b`
    over `a`^10000 (`W` = 465, `F × W` = 4,650,000 of 5M) 20/20
    exact, zero quota errors; `(b*a^20)%1×25b` over `a`^80000
    (`W` = 575, `F × W` = 46,000,000 of 50M) loads `rc 0` exact;
  - **aa3** escape 2 containment frame+load: `^a*a*a^500b` over
    `a`^2000 (partitions 2,003,001 fit the old term; product
    1,011,515,505) 20/20 quota; over `a`^9000 at load
    (partitions 40,513,501; product 20,459,318,005) `rc -4` fast
    (was 19.9 s);
  - **aa4** escape 2 scaled FITTING frame+load: `^a*a*a^40b` over
    `a`^450 (101,926 × 45 = 4,586,670 of 5M) 20/20 exact, zero
    quota errors; `^a*a*a^25b` over `a`^1800 (1,622,701 × 30 =
    48,681,030 of 50M) loads `rc 0` exact inside the deadline;
  - **aa5** escape 3 containment + scaled fitting:
    `^a*a*a^500%f[%z]b` over `a`^2000/`a`^9000 contained
    frame+load (product 1,023,533,511 / 20,702,399,011);
    `^a*a*a^34%f[%z]b` over `a`^450 (101,926 × 45 = 4,586,670)
    20/20 exact, zero quota errors;
  - **aa6** variants: `(a^295b+)%1×147b` (min 296 — a leading `b+`
    would BE the gate item, `F` = 0, genuinely cheap), `(b-a^295)`,
    `([b]*a^295)`, nested `((b*a^295))` load-contained;
    **inner-backref discriminating** `((b*a^20)%2)%1×20b` over
    `a`^10000 (`W` = 69 + 20 + 20×40 = 889, `F × W` = 8,890,000
    must trip — variable-adds-0 would fit at 690,000);
    **unanchored product discriminating** `a*a*a^500b` over `a`^200
    (runSum 1,373,701 fits the old term; ×505 = 693,719,005);
    gmatch product (creation fits, first iteration trips);
    frontier-before-suffix `^a*a*%f[%z]a^500b` contained
    (conservative product: the frontier fails before the suffix
    walk, charged anyway);
  - **aa7** legitimate fidelity, frame callback, zero errors, 8
    exact checks: `(b*a^20)%1` over `a`^40, `(b+aaa) %1`,
    `((b*aaa)%2)%1` over `a`^12, `(%b()a^20)%1` (capture min 22),
    `^a*a*a^40b` over `a`^42b, `^a*a*a^34%f[%b]b` over `a`^36b,
    `a*a*c` over "aac", date `(%d+)-(%d+)-(%d+)` exact.

- **ab. segment × balance-scan width product (FIX10)** — the
  re-review HOLD: the FIX9 product priced a `%b` item at its 4
  pattern bytes while matchbalance walks the balanced content,
  invisible to the balance term's open/close runs. `^a*a*%b()z`
  over `a`^450 `(` `c`^400000 `)` fit the frame budget at
  3,669,336 and ran **119 ms/frame**; count-3 **484 ms**;
  load-scaled **823 ms**; gmatch first iteration **492 ms** (all
  measured pre-FIX10 on this machine). FIX10 composes
  `term = max(segmentTerm × max(W, B), F × W)` with `B` the exact
  subject-derived balance-scan width (≤ 8 pairs scanned/charged,
  fallback `nEff − firstOpenPos`), a `B/16` floor after the
  product, and the same factor in the gmatch per-iteration term:
  - **ab1** HOLD shape frame containment: 20/20 quota errors,
    pre-delegation rejection (product 163,082,415,408);
  - **ab2** load containment, HOLD shape and load-scaled
    `a`^1400 `(` `c`^900000 unclosed (product
    1,767,783,764,202; old charge 17,677,818 fit the load budget):
    `rc -4` each, fast, good load after;
  - **ab3** count-3 segment `^a*a*a*%b()z` over `a`^60
    `(` `c`^400000 `)` frame+load containment (product
    63,537,917,688; old 1,588,440 fit the frame budget);
  - **ab4** scaled FITTING frame+load: `^a*a*%b()z` over `a`^450
    `(` `c`^10 `)` (407,704 × `B` 12 = 4,892,448 of 5M) 20/20
    exact, zero quota errors; over `a`^1400 at load
    (3,928,404 × 12 = 47,140,848 of 50M) loads `rc 0` exact;
  - **ab5** gmatch audit: first-iteration containment in frames
    (20/20 quota) and at load (creation fits, first iteration
    trips; c1 product 95,306,876,532, old max with the literal
    term 3,200,496 fit), plus a scaled FITTING iterator over
    8 × `a`^10 `(` `c`^40 `)` — 8 exact matches of 52 bytes in
    one frame, c1 109,824 × `B` 42 = 4,612,608 of 5M and
    c2/itTerm 66 × 42 = 2,772 per later iteration (`B` exact at
    the 42-byte block span, not the 416-byte subject — an `nEff`
    width would charge 45.7M and reject);
  - **ab6** capture-`%b` + backreference audit:
    `^a*a*(%b())%1z` over `a`^60 `(c^450000)(c^450000)`
    frame+load containment (product 125,090,205,954; old
    × `W` 16 = 4,447,632 fit the frame budget, `W` adding only
    the capture minimum 2), plus capture-before-segment
    `(%b())a*a*%1z` at load (product 142,960,235,376; old
    5,083,008 fit the load budget — no suffix-position tracking);
  - **ab7** legitimate segment+`%b` fidelity, frame callback,
    zero errors, 12 exact checks: small span with 100,000
    trailing bytes (the shape an `nEff` width rejects),
    unanchored segment+`%b`, capture-`%b` backrefs (plain and
    with mandatory suffix), gmatch `%b()` lengths, `%b[]`,
    nested `%b`, no-open nil, depth-100 nesting, open==close
    `%baa`, multiple pairs, and 9 pairs on the fallback bound.

- **ac. starts × balance-scan floor (FIX11)** — the re-review
  HOLD: starts × `B` with NO segment. FIX10 claimed the balance
  run term prices the candidate-start dimension, but `a%b()z`
  over (`a(` ×1400) `c`^900000 (`)` ×1400) — gate byte breaking
  the open runs — charged 1,947,910 total fitting both budgets
  while 1400 starts each rescanned a ~904,199-byte span:
  **813 ms/frame, 818 ms at load, 812 ms gmatch first
  iteration** (measured pre-FIX11). FIX11 adds a floor
  `F × B/16` after the product/literal max whenever every start
  is tried and a `%b` item is reachable from a candidate start
  (`F` = gate count, or `nEff` with a blocker/no gate; anchored
  keeps `B/16` only; gmatch pays it in c1, c2 keeping its
  one-scan floor since later iterations scan a suffix of the
  priced starts):
  - **ac1** HOLD shape frame containment: 20/20 quota errors,
    pre-delegation rejection (floor 79,117,412);
  - **ac2** load containment find/match/gsub/gmatch-first:
    `rc -4` each (floor > 50M; creation fits, first iteration
    trips), good load after;
  - **ac3** gmatch audit: first-iteration frame containment
    20/20, plus the blocker-gate variant `%b()z` over `(` ×1400
    `c`^900000 `)` ×1400 at load (`F` = `nEff` = 902,800, floor
    50,940,490,000; old total 6,376,794 fit the load budget —
    the literal `nEff × W` already contained frames);
  - **ac4** scaled FITTING frame+load: (`a(` ×75) `c`^450000
    (`)` ×75) floor 2,110,500, total 2,589,761 of 5M, 20/20
    exact zero quota; load (`a(` ×550) `c`^750000 (`)` ×550)
    floor 25,837,934, total 26,637,459 of 50M, `rc 0` exact
    (sized ~52% of each budget so the real per-start rescan
    work, ~26 ms/frame measured, keeps deadline margin under
    machine load);
  - **ac5** gmatch small-block fidelity at scale: 5000 ×
    `a(c^40)z` exact (5000 matches, 220,000 bytes; `B` = 42,
    floor 13,125, c1 35,000, c2 6) and 5000 × `(c^40)` pure
    `%b()` exact (210,000 bytes; blocker-gate `F` = `nEff`,
    c1 floor 551,250), each in one frame, zero errors;
  - **ac6** legitimate starts+`%b` fidelity, frame callback,
    zero errors, 12 exact checks: anchored and single-start
    `%b` over one 400,002-byte span, repeated small blocks
    (find + gsub count), capture-`%b` backreference,
    open==close, no-open nil, nested, multiple pairs, capture
    match, frontier+gate.

- **ad. sequential `%b` width `S = min(nEff, Σ Bi)` (FIX12)** —
  the re-review HOLD: starts × Σ spans of sequential `%b` items.
  FIX11's audit claimed disjoint sequential spans make one `B`
  per start the right dimension; disjointness bounds the sum by
  the subject, not by `B`. `"a" .. ("%b()a" ×500) .. "z"` over
  (`a(c^1045)`) ×1000 charged 3,935,913 fitting the frame budget
  while each start walked up to 500 blocks: **271 ms/frame,
  267 ms gmatch first iteration** (measured pre-FIX12);
  load-scaled (128-byte blocks ×8000, 1000 items) 41,744,569
  fitting load, **734 ms**. Every width dimension now uses
  `S = min(nEff, Σ Bi)` over `%b` items (occurrences summed,
  distinct pairs scanned once): starts floor `F × S/16`,
  segment product `wf = max(W, S)` in firstTerm and itTerm,
  bare floor `S/16`, per-iteration floor `max(Rb, S)/16`:
  - **ad1** HOLD shape frame containment: 20/20 quota errors,
    pre-delegation rejection (`S` = 523,500, floor 32,718,750,
    total 34,152,663);
  - **ad2** load-scaled containment find/match/gsub/gmatch-first:
    `rc -4` each (`S` = 127,000, floor 63,500,000, total
    65,228,569), good load after;
  - **ad3** gmatch audit: first-iteration frame containment
    20/20 (floor in c1), plus the segment variant
    `"a*a*" .. ("%b()a" ×500) .. "z"` at load
    find/match/gsub/gmatch-first `rc -4` each (`wf = max(W, S)`
    in the segment product of both terms);
  - **ad4** scaled FITTING frame+load: (`a(c^1045)`) ×250 with
    120 items, floor 1,963,125, total 2,318,594 of 5M, 20/20
    exact zero quota; load (`a(c^253)`) ×3500 with 450 items,
    floor 25,101,562, total 26,341,959 of 50M, `rc 0` exact
    (sized ~46%/~53% of each budget so the real sequential-walk
    work keeps deadline margin under machine load, like ac4);
  - **ad5** legitimate multi-`%b` fidelity, frame callback,
    zero errors, 10 exact checks: sequential match/fail,
    multiple pairs, nested sequential, capture-`%b`
    backreference, open==close sequential, segment+sequential,
    the `min(nEff, Σ Bi)` cap passing side (300 items over a
    106-byte subject — uncapped Σ = 12,600 would reject via the
    segment product, `S` = 106 passes exact nil), gmatch
    multi-`%b` small blocks ×200 exact, 9 pairs sequential on
    the fallback bound. ac5/ac6 fixtures run unchanged in the
    same suite (single-`%b` charges are exactly FIX11's).

- **ae. repeated backref to a `%b`-containing capture (FIX13)**
  — the re-review HOLD: repeated backreference × capture-`%b`
  compare. The FIX10–FIX12 audit priced ONE compare per
  reaching split/start, but a repeated backreference compares
  per OCCURRENCE and `W` added only the capture minimum per
  occurrence: `"(a%b())" .. ("%1" ×600) .. "z"` over
  (`a(c^664)`) ×1200 charged 4,614,725 fitting the frame
  budget and burned **152.7 ms/frame, gmatch first iteration
  the same** (measured pre-FIX13); sequential k = 2 capture
  96.1 ms at 3,465,750, nested `%2` 159.6 ms at 4,617,381,
  load-scaled 46,615,493 fitting load and **640 ms**. `W` now
  charges each backreference to a capture containing `%b`
  (directly, nested, or through an inner backreference) at
  `min(nEff, fixed parts + Σ Bi inside the capture)` per
  occurrence (`Bi` exact per distinct pair, no new scans):
  - **ae1** HOLD shape frame containment: 20/20 quota errors,
    pre-delegation rejection (capture length 667, `W` =
    401,408, literal 481,689,600, total 482,694,725);
  - **ae2** load-scaled containment find/match/gsub/
    gmatch-first: `rc -4` each (capture length 223, `W` =
    450,008, total 2,026,615,493), good load after;
  - **ae3** gmatch audit: first-iteration frame containment
    20/20 (the charge lands in c1), plus sequential k = 2
    capture frame containment 20/20 (capture length
    1 + 334 + 334 = 669, `W` = 201,312, total 242,505,750)
    and nested `%2` frame containment 20/20 (`W` = 401,410,
    total 482,697,381);
  - **ae4** scaled FITTING frame+load: (`a(c^664)`) ×120 with
    `%1`×30, total 2,503,111 of 5M, 20/20 exact zero quota;
    load ×1200, total 24,952,734 of 50M, `rc 0` exact (sized
    ~50% of each budget; an `nEff`-per-occurrence width would
    reject both, compare bytes charged at the `W` /1 rate);
  - **ae5** legitimate small-block fidelity, frame callback,
    zero errors, 12 exact checks: capture-`%b` backreference,
    gmatch small blocks ×200 exact, sequential k = 2 capture,
    nested `%2`, inner-backreference propagation, multiple
    pairs in one capture, open==close capture, 9 pairs in one
    capture on the fallback bound with the `min(nEff, Σ Bi)`
    cap passing side, fixed-suffix capture, no-open nil,
    anchored single huge span capture+backref, gsub small
    blocks. aa7/ab7/ac6/ad5 fixtures run unchanged in the
    same suite (captures without `%b` keep the FIX8/FIX9
    charge).

The wave-2 proof (`proof.mjs` family) continues to run unchanged as a
regression gate.

## Measured gate run (2026-12-29, nobara-pc, emcc 7.0.5, node v25.4.0, Chromium headless shell r1260 via playwright-core 1.66.1)

This round covers the review-fix work: allocator work charge + wall-clock
deadline (finding 1), the callback-batch aggregate (finding 2), start
exactly-once per handler/epoch + always-armed hook (finding 3), and the MIT
attribution (finding 4).

**Build**: `bash mgba-splitscreen/web/build.sh` exit 0. Artifact sizes vs the
wave-3 gate: wasm **1,174,096 B** (+5,423 B, +0.46% over 1,168,673), js
72,045 B, `libmgba.a` 1,846,742 B, `liblua.a` 327,062 B. The +5.4 KB is the
allocator charge/deadline machinery, the three heavy-C wrappers, the batch
aggregate, the pending-start snapshot, the permanent protected-invocation
thunk and the pinned quota-error strings.

**Node quota proof** (`quota-proof-node.mjs`, 2 runs, both exit 0, all
scenarios a–p asserted; run 1 / run 2):

| Scenario | Measured |
| --- | --- |
| defaults | instr 5,000,000; mem 16,777,216; fresh-context baseline `mem_used` **38,002 B** |
| a | counter 0→**601** / 600 frames, 0 errors, 239.4 ms (run 2: 240.6) |
| b | `instr_last` **200003** at a 200000 limit; 30 quota errors / 30 frames; 30 host frames; 44.5 ms / 30 frames (run 2: 43.4) |
| c | chunk-body bypass: load `-4` in 26.4 ms (run 2: 25.6); frame variant: 20 quota errors / 20 frames, 27.6 ms (run 2: 29.3) |
| d | 40 quota errors / 20 frames (both resume- and wrap-loop callbacks), 29.8 ms (run 2: 30.2) |
| e | 1 MiB cap: peak **1,048,561 ≤ 1,048,576**, 59 denials, 20 quota errors / 20 frames, 239.5 ms (run 2: 220.0) |
| f | 20 errors counted, **19 suppressed** logs, 8.0 ms / 20 frames |
| g | detached: started 0, 0 frame callbacks (11.3 ms); attach: started 1, 30 frames in 12.6 ms |
| h | invalid restart `-4`, clean context (`INT_MIN` globals), valid restart recovers, counter 10/10 frames |
| i | pcall 4/4, coroutine 4/4, wrap 1/1, status 1/1, 0 errors; load-fire 1, explicit fire 2 |
| j | 4 MiB `string.rep` + `collectgarbage` × 300 @ **default 5M/16 MiB**: 20 quota errors / 20 frames, 20 host frames, `instr_last` **1,836,410** (run 2: 1,836,410), **60.2 ms/frame** (run 2: 52.9) — deadline-clamped at 50 ms + one C unit of overshoot, vs ~7.7 s/frame uncontained |
| k | same probe @200k: `instr_last` **262148** (the estimate trips first), **0.40 ms/frame** (run 2: 0.41); `pcall` variant: 20 quota errors / 20 frames, 8.0 ms (run 2: 8.2) |
| l | 50 spin callbacks @200k: **10/10 frames advanced** (core cycles 281,129/frame), **500 quota errors** (50/frame: 1 trip + 49 fail-fast), aggregate **200003 ≤ 220000**, **1.51 ms/frame** (run 2: 1.54; 60 ms/frame before the aggregate) |
| m | 50 light callbacks: **500/500 runs**, 0 quota errors, batch aggregate **0** |
| n | start exactly-once: load1 **A=1**; load2 **A=1,B=1**; load3 **A=1,B=1**; detach+attach **A=2,B=2**; explicit fire **A=3,B=3** |
| o | quota 0: 3 frames, 0 quota errors, bounded spin; reactivated @200k: coroutine contained (**2** quota errors on the first frame — 1 trip + 1 fail-fast — then the dead coroutine is skipped), host **20/20**; main-thread spin after reactivation: **10 quota errors / 10 frames**, host 10/10 |
| p | rep 1/1, cg 1/1, concat 1/1, rep-err 1/1, rep-err2 1/1, cg-err 1/1, 0 errors |

**Chromium headless proof** (`proof-browser.mjs`, `PROOF_URL` → `quota.html`,
playwright-core reused from a temp dir outside the repo): exit 0, same
assertions and consistent numbers (counter 601, 260.5 ms a-phase;
`instr_last` 200003; peak 1,048,561; 19 suppressed; j: 56.5 ms/frame,
`instr_last` 2,886,375; k: 0.45 ms/frame; l: 1.68 ms/frame, 500 quota errors,
aggregate 200003; m: 500/500; n and o exactly as node). Console carried only
the expected lines (74): the ROM-less-core notice, and one log per distinct
quota error message (the dedup visible in the log itself).

**Wave-2 regression** (`proof-node.mjs` on the new build): counter 0→601,
`sandbox_ok=1`, `libs_ok=1`, baseline 234.3 ms / callback 231.7 ms for 600
frames each — overhead within noise (the
count hook and per-frame deadline add nothing measurable).

**Edge probes beyond the proof** (node, same build): quota `0/0` — a 3M
iteration loop completes (56–91 ms, 0 quota errors; unlimited is still
unlimited); `string.rep` 100 MiB under a 1 MiB cap — contained in ~6 ms
(work-budget trip before the memory cap, peak ~41 KB, host advanced 5/5); an
**absurd budget of 1 instruction** — every invocation is denied/recorded as a
quota error and the module stays alive (before this round's
permanent-protected-thunk + registry-slot fixes, an allocation at invocation
entry escaped the protected call and aborted the module); an unbounded
coroutine created while the quota was disabled — contained immediately after
re-enabling (module alive).

## FIX2 measured gate run (2026-12-29, same machine/toolchain: nobara-pc, emcc 7.0.5, node v25.4.0)

This round covers the FIX2 re-review work (equivalent pattern-matching
bypass): the pre-charging wrapper family (pattern/plain charge model with
segment + binomial backtracking analysis, gmatch iterator charging,
format/byte/pack/sort/move/insert/remove/unpack/concat/utf8/tonumber/
rawequal charges) and the q–t proof extension. Implemented by the opencode
agent (glm-5.3); the coordinator audited the full diff, applied fixes
(gmatch iterator retry after a quota trip no longer downgrades its charge;
the backtracking term sums over all subject runs and multiplies across
sequential dangerous segments; candidate dedup keeps the strongest shape;
`table.*` wrappers also estimate userdata-with-`__len` shapes), rebuilt and
re-measured — the numbers below are the coordinator's final-build runs.

**Build**: `bash mgba-splitscreen/web/build.sh` exit 0. Artifact sizes vs the
wave-3 FIX gate: wasm **1,195,234 B** (+21,138 B, +1.80% over 1,174,096), js
72,045 B, `libmgba.a` 1,876,614 B, `liblua.a` 327,062 B. The +21 KB is the
pattern parser/segment analyzer (per-byte 256-bit charset tracking), the 20
new wrappers, the gmatch iterator closure machinery and its lazy
(re)analysis path.

**Node quota proof** (`quota-proof-node.mjs`, scenarios a–t, 2 runs, both
exit 0; run 1 / run 2):

| Scenario | Measured |
| --- | --- |
| q | 12-star anchored probe + match/gsub/gmatch/pcall variants @ **default 5M**: **20 quota errors / 20 frames**, host **20/20**, **0.41 ms/frame** (run 2: 0.45) — every variant rejected before the matcher runs (one uncontained call was **>15 s**) |
| r (loop) | 100000× plain find on 4 MiB @ default: 20 quota errors / 20 frames, host 20/20, **13.5 ms/frame** (run 2: 13.6; was **871 ms/frame**) |
| r (needle) | single `find(a^100000 b, 1, true)` per frame: 20 quota errors / 20 frames, host 20/20, **1.56 ms/frame** (run 2: 1.55; F-term rejects up front) |
| s | **94/94** fidelity checks across 3 loads (small / ~256 KiB scans + ~64 KiB gsub+gmatch / 4 MiB plain find), 0 errors, 0 quota errors |
| t (sort) | `while true do table.sort(50k×85 B strings)` @ default: 20 quota errors / 20 frames, host 20/20, **0.39 ms/frame** (run 2: 0.42; pre-charge; fixture shrunk from 200k×7 B — see the note in the scenario) |
| t (utf8) | `while true do utf8.len(4 MiB)`: 20 quota errors / 20 frames, host 20/20, **51.6 ms/frame** (run 2: 51.6) — deadline-clamped |
| t (format) | single `string.format('%100000000d', 1)` per frame: 20 quota errors / 20 frames, host 20/20, **0.38 ms/frame** (run 2: 0.43; width charge rejects up front) |
| t (move) | `while true do table.move(big, 1, 200000, 2)`: 20 quota errors / 20 frames, host 20/20, **51.4 ms/frame** (run 2: 51.3) — deadline-clamped |

a–p all re-passed unchanged on the same build (same assertions, numbers
within noise of the previous gate; `p` fidelity 1/1 across the board).
Scenario s is split across three `mgs_script_load`s because each load's
chunk run is one 50 ms invocation and the larger-uses fixtures (256 KiB
pattern scans, 64 KiB gsub/gmatch, 4 MiB plain find) do not fit together
under one deadline — noted in the scenario. (FIX3 note: a load's chunk
run is now one 500 ms load-budget invocation; the recorded numbers were
measured under the 50 ms deadline of that round, and the split is kept.)

**Chromium headless proof** (`proof-browser.mjs`, `PROOF_URL` → `quota.html`,
headless shell r1260): exit 0, all scenarios a–t, counter 601, q 0.46
ms/frame, r (loop) 13.7, r (needle) 1.53, s 94/94, t 0.43/54.5/0.43/51.7
ms/frame; console carried only the expected lines (81).

**Wave-2 regression** (`proof-node.mjs` on the FIX2 build): counter 0→601,
`sandbox_ok=1`, `libs_ok=1`, baseline 230.3 ms / callback 231.7 ms for 600
frames each — wrapper overhead within noise for the light per-frame path.

**Edge probes beyond the proof** (node, same build): a **gmatch iterator
created while the quota is disabled** (`set_quota(0)` → load creating
`s:gmatch(a*…c)` over `'a'`*4000+`'b'`), then re-enabled at 5M and iterated
in a loop — the first iteration **analyzes lazily** (the wrapper pulls the
subject/pattern from the original closure's upvalues) and rejects the
catastrophic shape up front: 20 frames in ~12 ms, one quota error per frame,
host 20/20, `instr_last` 10,000,003 (the 2×-limit capped estimate). Without
the lazy analysis this sequence would run the matcher unbounded inside one
C call (no checkpoint reaches mid-matcher). A 32 KiB pattern at the default
quota is rejected by the 16384-byte pattern cap, one quota error per frame.
`table.sort` with a **comparator function** on a 200k-element table is
contained at ~34 ms/frame with a quota error each frame (the comparator's
own VM work is hook-counted on top of the charge).

Compiled, tested, and validated above: everything in the table. **Compiled
but only unit-exercised via the proof**: the Lua 5.1–5.3 branch of the
`coroutine.wrap` wrapper (this fork pins Lua 5.4) and the `string.rep`
estimate path for Lua < 5.3 (no `lua_isinteger` there, so the wrapper
delegates and the allocator's charge alone bounds it).

## FIX3 measured gate run (2026-12-29, same machine/toolchain: nobara-pc, emcc 7.0.5, node v25.4.0)

This round covers the FIX3 load-budget work: the chunk run of a load is a
one-shot, host-initiated invocation and now derives its own finite budget
from the configured limit — effective instructions 10× the limit
(saturating), deadline `clamp(limit/10000, 50, 500)` ms — while frames,
callbacks, batch aggregates, `start` handlers and the memory cap keep their
existing budgets. Implemented by the opencode agent (glm-5.3); numbers below
are that agent's runs on this machine.

**Why (measured)**: the socket proof's legitimate top-level init — 4 loops
of 2000 socket operations through the shim's per-object closures — needs
**72.7 ms / 1,323,394 instructions** (default quota): only 26% of the 5M
instruction budget, but past the 50 ms frame-recurrence deadline, so
`socket-node.mjs` failed its load with `MGS_QUOTA: instruction limit
exceeded (time budget)` (raising the limit to 20M did not help — the clamp
was the binding constraint). With the load budget the same load runs rc=0,
0 quota errors, selectors 11/12 = 50,000,000/500. Raising the global
deadline, exempting socket ops or restructuring the proof into callbacks
were rejected (would weaken frame contention / open a free-CPU bypass /
hide the real adapter init pattern).

**Build**: `bash mgba-splitscreen/web/build.sh` exit 0. Artifact sizes vs
the socket-merge build: wasm **1,206,285 B** (+652 B, +0.05% over
1,205,633), js 73,316 B, `libmgba.a` 1,877,314 B, `liblua.a` 327,062 B.
The +652 B is the two struct fields, the two derivation helpers, the
external-entry budget selection and the two stat selectors.

**Node quota proof** (`quota-proof-node.mjs`, scenarios a–u, 2 runs, both
exit 0; run 1 / run 2, ~5.2–5.5 s per run):

| Scenario | Measured |
| --- | --- |
| u1 | big legitimate load (150k table + 40 read passes): rc 0, `instr_last` **18,862,146** (identical both runs; > 5M frame budget, < 50M load budget), loadMs **135.5 / 130.3** (> 50 ms old deadline, < 500 ms load deadline), 0 errors, selectors 0/11/12 = **5,000,000 / 50,000,000 / 500** |
| u2 | top-level `while true do end`: load `-4` in **328.8 / 261.1 ms** (the 50M instruction budget trips first at ~152M instr/s; the 500 ms deadline is the backstop), quota-instructions, MGS_QUOTA marker; a good load right after: `u2_ok = 7` |
| u3 | `set_quota(1)`: selectors 11/12 = **10 / 50**; spin load `-4` in **0.11 / 0.09 ms** (first count-hook firing, no abort — the entry is allocation-free); default restored, good load `u3_ok = 3` |
| u4 | big load + frame-spin callbacks: load 145.8 / 130.7 ms, then 5 frames = 5 quota errors, host **5/5**, **29.7 / 27.3 ms per frame** (the frame budget — not the load budget — contains the spin; no leak) |

a–t all re-passed on the same build. One expected number change: the
load-time pcall-bypass of scenario **c** (a contained *load*, not a frame)
now measures **285.6 / 250.3 ms** — it is bounded by the 500 ms load budget
instead of the old 50 ms frame deadline (was 26.4/25.6 ms in the wave-3
gate); its assertion (`< 5000 ms`) still passes. Frame-side numbers are
unchanged within noise: a 252.5/239.2 ms per 600 frames, j **52.3/51.4
ms/frame** (deadline-clamped as before), s 94/94 with 0 errors.

**Socket proof** (`socket-node.mjs`, NOT modified): PASS, exit 0, 3 runs
(0.11–0.14 s each whole run) — `{"sandbox_ok":1,"surface_ok":1,
"gc_skipped":0,"host_live":0}`. Its load chunk run measured separately
under the default quota: **72.7 ms / 1,323,394 instructions**, rc 0, 0
quota errors, Lua memory peak 110,446 B (a custom probe reusing the
proof's exact source; the proof file itself is untouched).

**Wave-2 regression** (`proof-node.mjs` on the FIX3 build): counter 0→601,
`sandbox_ok=1`, `libs_ok=1`, baseline 237.0 ms / callback 232.3 ms for 600
frames each — the load-budget derivation adds nothing measurable to the
per-frame path.

## FIX3b measured gate run (2026-12-29, same machine/toolchain: nobara-pc, emcc 7.0.5, node v25.4.0)

This round is the FIX3b sub-change of the quota work: the heavy-C wrapper
checkpoint (`_luaQuotaTimeTrip`) now reads the wall clock **throttled** —
a real read only at ≥ 256 accumulated wrapper checkpoints or ≥ 4096 charged
units since the last read, counters pre-armed at every external invocation
entry — while every budget number stays untouched (frame 5M/50 ms, load
50M/500 ms, batch aggregate, memory). Implemented by the opencode agent
(glm-5.3) on top of the socket+quota merge; numbers below are that agent's
runs on this machine. No quota check was weakened: the count hook
(10k instructions), allocator (≥ 64 KiB), precharge and the direct
`collectgarbage`/`string.rep` deadline checks are byte-identical, and a
throttled read still checks both the invocation and the batch deadline via
the same `_luaQuotaDeadlineTripped`.

**Why (measured by the coordinator, in the wasm build where every
`clock_gettime` crosses into JS/`performance.now`)**: the socket E2E's
host-side `verify_bytes` — `data:byte(i)` twice per byte over a 64 KiB
take, i.e. 131,072 wrapper calls and **262,144 clock reads per frame** —
charges only ~0.7M instructions (14% of the default 5M budget), but the
frame measured **52–55 ms** against the 50 ms deadline and died mid-verify
with a `(time budget)` quota error → E2E timeout. The identical loop with
the quota disabled took **32 ms** (≈20 ms of pure clock-read platform cost
eating the user's budget), and a single-read-per-byte variant measured
35 ms armed vs 16 ms off. The baseline E2E with the fork's socket merge but
without the quota passed twice; with quota+socket (pre-FIX3b) it timed out.
Throttling to ~1k reads/frame recovers the frame without moving any
budget. Alternatives rejected: raising the 50 ms deadline (would weaken
frame contention), exempting the wrappers (a free-CPU bypass), or charging
the reads to the script (double-charging platform cost).

**Build**: `bash mgba-splitscreen/web/build.sh` exit 0. Artifact sizes vs
the pre-FIX3b socket+quota working tree: wasm **1,206,413 B** (+85 B over
1,206,328), js 73,316 B, `libmgba.a` 1,877,448 B, `liblua.a` 327,062 B.
The +85 B is the two throttle fields, the two `_LUAQ_TIME_TRIP_*`
constants, the arm check in `_luaQuotaTimeTrip` and the pre-arm at
external invocation entry.

**Node quota proof** (`quota-proof-node.mjs`, scenarios a–u5, 2 gate runs +
1 recapture, all exit 0; run 1 / run 2):

| Scenario | Measured |
| --- | --- |
| u5 | 64 KiB byte-wise verify, `data:byte(i)` 2×/byte, DEFAULT quota: **5/5 frames complete** (`u5_done` 5), `u5_ok=1`, checksum **8,355,840** (matches the pattern sum), `quota_errors` delta **0**, `errors` delta **0**, `instr_last` **1,181,072** (< 5M frame budget), **33.25 / 32.10 ms per frame** — inside the 50 ms deadline with ~35% margin (this exact shape died at 52–55 ms pre-FIX3b); load 17.0 / 16.0 ms |
| j | 4 MiB `string.rep` + `collectgarbage` × 300 @ default: 20 quota errors / 20 frames, host 20/20, `instr_last` **1,836,540** (all runs), **64.05 ms/frame** (recapture run: 54.04) — same deadline-clamp family as the FIX3 gate (52.3–60.2), unchanged shape |
| t | `utf8.len(4 MiB)` 51.58 / 51.38 ms/frame; `table.move` 200k 51.55 / 51.41 ms/frame (deadline clamp unchanged); sort/format pre-charge trips 0.40 / 0.39 ms/frame |
| u1–u4 | unchanged within noise: u1 `instr_last` 18,862,146, load 127.3 / 128.3 ms; u2 contained spin `-4` in 253.6 / 255.4 ms; u3 `-4` in 0.099 / 0.085 ms; u4 27.7 / 28.5 ms per contained spin frame |

All other scenarios re-passed on the same build (a 0.39 ms/frame, b/c/d/e/f
through s within their recorded gate ranges).

**Socket proof** (`socket-node.mjs`, NOT modified): exit 0 × 3 —
`{"sandbox_ok":1,"surface_ok":1,"gc_skipped":0,"host_live":0}`.

**Wave-2 regression** (`proof-node.mjs`): counter 0→**601** / 600 frames,
`sandbox_ok=1`, `libs_ok=1`, baseline 233.97 ms / callback 229.03 ms
(overhead −0.008 ms/frame) — the throttle adds nothing measurable to the
per-frame path.

**Socket E2E, the target failure** (`~/Projects/wave3-e2e`,
`FORK_WEB_DIR` → this worktree, `scripts/run-socket-e2e.sh`): **PASS,
exit 0, 2 internal runs** (was: timeout pre-FIX3b; socket-only fork
baseline passed 2×):

| Run | pingMs | bwMs | rttAvgMs | bandwidth | hostSent/Recv | guestSent/Recv | hostEof | errors | reconnect (g-s/g-r/h-s/h-r) |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 1 | 796.20 | 144.20 | 15.92 | 1.73 MiB/s | 478 / 275,912 | 275,912 / 478 | 2 | 0 | 16/15/15/16 |
| 2 | 796.10 | 148.10 | 15.92 | 1.69 MiB/s | 478 / 275,912 | 275,912 / 478 | 2 | 0 | 16/15/15/16 |

The 256 KiB bandwidth take is verified byte-wise in ~6 frames of ≤ 64 KiB
each (`verify_bytes`), the exact shape scenario u5 exercises headlessly.

Residual (documented above and in `lua.h`): between two real reads at most
255 light wrapper calls or < 4096 charged units can pass an
already-tripped deadline before the next read trips — the hook and
allocator checkpoints are unthrottled, so VM-executing or allocating loops
keep meeting the clock at their original granularity.

## FIX4 measured gate run (2026-12-29, same machine/toolchain: nobara-pc, emcc 7.0.5, node v25.4.0)

This round covers the FIX4 re-review work (repeated sequential dangerous
segments counted once): the pattern estimator now registers one
dangerous-segment INSTANCE per closing — identical sequential segments
multiply instead of deduplicating into one candidate — and the pattern
wrappers force a real clock read after delegating (defense in depth: the
throttle cannot see a single underestimated matcher call). Implemented by
the opencode agent (glm-5.3); the table below is that agent's runs, and the
coordinator audited the full diff (fixing two exponent slips in the
arithmetic comments and the v6 check count), rebuilt, and re-ran every
gate — coordinator numbers in the verification paragraph after the table.

**Why (measured by the coordinator's re-review)**: `s:find(pat)` with
`s = rep(rep("a",12).."c",5) .. rep("a",12).."b"` and
`pat = "^"..rep("a*a*c",5).."a*a*d"` ran **544 ms per call** in a frame
with `quotaErrors 0` (4.1 s unanchored; 1443 ms for the load-time R=14
variant, rc 0). The estimator kept only a per-byte peak segment and
deduplicated candidates by intersection bitmap, so the six sequential
dangerous segments — all `{a}` with count 2 — collapsed into ONE
~546-attempt term (6 runs × `binomial(14,2)`) while the partition bound
is ~`binomial(14,2)`^6 = 91⁶ = 5.7×10¹¹ attempts; the FIX3b
throttle also never re-read the clock after delegation (few calls, few
charged units — neither arm crosses). The instance model prices the probe
at 546 × 91⁵ ≈ 3.4×10¹² (early-exit once past the budget), rejected before
the matcher runs.

**Build**: `bash mgba-splitscreen/web/build.sh` exit 0. Artifact sizes vs
the FIX3b gate: wasm **1,209,634 B** (+2,221 B, +0.18% over 1,206,413),
js 73,316 B, `libmgba.a` 1,881,000 B, `liblua.a` 327,062 B. The +2.2 KB is
the instance machinery (per-closing-event snapshot dedup, the shape cache,
the instance list, the end-of-pattern flush with per-segment last-quant
tracking) and the forced-checkpoint flag through the 37 wrapper
checkpoint call sites.

**Node quota proof** (`quota-proof-node.mjs`, scenarios a–v, 2 runs, both
exit 0; run 1 / run 2, ~5.5 s per run):

| Scenario | Measured |
| --- | --- |
| v1 | anchored probe rotating find/match/gsub @ default: **20 quota errors / 20 frames**, host **20/20**, **0.404 / 0.407 ms per frame** — every call rejected before the matcher runs (one uncontained call was **544 ms**) |
| v2 | the same shape WITHOUT `^` (E=3): 20 quota errors / 20 frames, host 20/20, **0.398 / 0.401 ms/frame** (one uncontained call was **4.1 s**) |
| v3 | top-level R=14/k=6 load: **`-4` in 0.383 / 0.529 ms**, quota-instructions, MGS_QUOTA marker, a good load right after (`v3_ok = 5`) — was **rc 0 after 1443 ms** |
| v4 | first `gmatch` iteration of the unanchored shape per frame: 20 quota errors / 20 frames, host 20/20, **0.396 / 0.405 ms/frame** |
| v5 | (R=8,k=5) 225×45⁴ = 9.2e8, (R=6,k=6) 168×28⁵ = 2.9e9, (R=20,k=3) 693×231² = 3.7e7, rotating per frame + the distinct-segments control (`a*a*cb*b*de*e*g` over `a³⁰cb³⁰de³⁰f`, anchored, 496³ = 1.2e8): **20 quota errors / 20 frames** (every variant call rejected), host 20/20, **0.396 / 0.413 ms/frame** |
| v6 | legitimate fidelity, fresh context: **9/9 exact-result checks** (repeated segments matching `^(a*a*c)^3$` over `"aac"`×3 at exact start/end, a distinct-segment match, a gmatch over a repeated-segment pattern, a date find/match/gsub over a 100-date text), **0 errors, 0 quota errors** |
| q | 12-star probe + variants: 20 quota errors / 20 frames, host 20/20, **0.421 / 0.41 ms/frame** — unchanged shape (single-instance patterns keep exactly the old term) |
| s | **94/94** fidelity checks, 0 errors, 0 quota errors — unchanged |
| u5 | 64 KiB byte-wise verify (the FIX3b target shape): 5/5 frames complete, 0 quota errors, **31.69 / 31.72 ms/frame** — unchanged within noise of the FIX3b gate (33.25/32.10): the forced reads live only in the pattern wrappers, which this loop never calls |
| u1–u4 | unchanged within noise: u1 `instr_last` **18,862,146** (identical both runs and to the FIX3/FIX3b gates), load 134.0 / 128.1 ms; u2 contained spin `-4` in 252.9 / 253.9 ms; u3 `-4` in 0.095 / 0.094 ms; u4 28.78 ms per contained spin frame |
| j, r, t | unchanged within recorded gate ranges: j 54.1 ms/frame `instr_last` 1,836,540 (deadline-clamped family); r 14.5 / 1.59 ms/frame; t 0.40 / 52.4 / 0.41 / 51.6 ms/frame |
| a | counter 0→**601** / 600 frames, 0 errors, 250.1 ms |

**Socket proof** (`socket-node.mjs`, NOT modified): PASS, exit 0 —
`{"sandbox_ok":1,"surface_ok":1,"gc_skipped":0,"host_live":0}`.

**Wave-2 regression** (`proof-node.mjs`): counter 0→**601** / 600 frames,
`sandbox_ok=1`, `libs_ok=1`, baseline 235.2 ms / callback 0.383 ms per
frame (overhead −0.007 ms/frame) — the instance machinery adds nothing
measurable to the per-frame path.

**Coordinator verification** (same build, wasm 1,209,634 B): quota proof
a–v **2 runs, both exit 0** — v1 20/20 quota errors, host 20/20,
0.465/0.416 ms/frame; v2 20/20, 0.550/0.388; v3 load `-4` in
0.742/0.388 ms; v4 20/20, 0.399/0.389; v5 20/20, 0.432/0.383; v6 9/9,
0 errors; s 94/94; q 0.456/0.516; u1 `instr_last` 18,862,146; u5 5/5
frames, 0 quota errors, 34.62/33.52 ms/frame. Socket proof PASS
`{"sandbox_ok":1,"surface_ok":1,"gc_skipped":0,"host_live":0}`; wave-2
counter 0→601. **Socket E2E** (`~/Projects/wave3-e2e`,
`FORK_WEB_DIR` → this worktree, `scripts/run-socket-e2e.sh`): **PASS,
exit 0, 2 internal runs** — pingMs 797.6/795.7, bwMs 143.9/144.2,
counters hostSent 478, hostRecv 275,912, guestSent 275,912,
guestRecv 478, hostEof 2, errors 0, reconnect 16/15/15/16, exact in
both runs.

Edge probes beyond the proof (a standalone C harness driving the exact
estimator section): the exact probe's term returns **411,449,766** against
a 5M remaining (the early-exit value of 546×91⁵; the precharge trips
regardless), the v6 repeated-match shape **648**, the distinct-match shape
**3375**, the 100-date text **13,500**, the FIX2 calibration
`a*a*c` over `'a'`×4000 **8,006,001** = `binomial(4002,2)` exactly
(single-instance patterns unchanged), `[ab]*[ab]*c` over a 12-run **455**
(one instance — the event-local dedup), `(a*)(b*)a` over `'a'`×10 **11**
(the end-of-pattern flush), 12 distinct dangerous shapes and 2001
repetitions of `(a*a*c)` both **saturate** (the shape and instance caps).
Estimator cost on the probe family is one 89-byte subject scan per
distinct shape — microseconds.

**Honest scope note**: the forced post-delegation clock read bounds an
*underestimated* delegated matcher at its own exit (one call's runtime
past the deadline, then the error), not mid-call — a shape that both
escapes the estimator AND burns hundreds of milliseconds still overshoots
one deadline window before tripping. The estimator's instance model now
covers the known repeated-segment family; the residual is shapes it still
underestimates (see the residual list).

## FIX5 measured gate run (2026-12-29, same machine/toolchain: nobara-pc, emcc 7.0.5, node v25.4.0)

This round covers the FIX5 re-review work: the `%f` frontier is now a
failing-suffix segment BLOCKER (closing every open segment like
`%b`/backreference/`$`, and counting as mandatory for the
end-of-pattern flush and the peak/linear suffix test — it was
transparent before, so a dangerous segment closed only by a frontier was
never registered), the literal/plain charge scales with the FULL needle
or pattern width (`F × plen/16`, the `min(plen,64)` cap removed — the
literal matcher compares up to the whole needle at every candidate
start, with saturation-safe arithmetic when the width alone exceeds
16× the remaining budget), and every analysis path charges — and
PRE-CHECKS — a `plen×64` analysis charge for the estimator's own CPU
(find/match/gsub pre-charge, gmatch creation, the lazy first-armed
iteration), while the segment scan's bitmap work became
generation-tracked (all-ones charset items skip the 32-byte AND, peak
snapshots are copied only when the intersection actually changed) with
unchanged semantics. Implemented by the opencode agent (glm-5.3); the
coordinator re-measures and corrects the table below.

**Why (measured by the coordinator's re-review, re-measured on this
worktree's FIX4 build by the agent)**: `s:find("^a*a*%f[%z]")` with
`s = rep("a",4000).."b"` ran **159.6 ms/frame** in a frame (coordinator:
155–194 ms; the FIX4 forced post-delegation read caught each call only
at its own exit, 3–4× past the 50 ms deadline), unanchored
`a*a*%f[%z]` over `rep("a",600).."b"` **724 ms/call** (coordinator:
801 ms), and the load-time R=12000 variant was contained only after
**1415 ms** inside the delegated call (coordinator: rc 0 after 1494 ms
on the pre-FIX4 tree). The term for the anchored shape is
`binomial(4002,2)` = 8,006,001 > 5M. Separately, plain and
literal-pattern `find` of `rep("a",10000).."b"` over
`rep("a",100000)` ran **344–372 ms/call at zero charge** (the honest
charge is `100000×10001/16` = 62.5M, not `F×64/16` = 400k), and
`rep(".*",8192)` — a pattern at the 16384-byte cap — cost the
**estimator itself 31.2 ms/frame** while being charged ~`#p/16`:
8192 items × 256 bytes × (32-byte bitmap AND + peak-snapshot memcpy
per byte per item, the snapshot firing every item because count kept
beating peak).

**Build**: `bash mgba-splitscreen/web/build.sh` exit 0. Artifact sizes vs
the FIX4 gate: wasm **1,210,942 B** (+1,309 B over 1,209,634), js
73,316 B, `libmgba.a` 1,882,780 B, `liblua.a` 327,062 B. The +1.3 KB is
the blocker-arm relocation of `%f`, the generation arrays and
all-ones/changed tests in the segment scan, the analysis-charge helper
and the pre-check branches in the three analysis paths.

**Node quota proof** (`quota-proof-node.mjs`, scenarios a–w, 2 runs, both
exit 0; run 1 / run 2, ~6 s per run):

| Scenario | Measured |
| --- | --- |
| w1 | anchored frontier rotating find/match/gsub @ default: **20 quota errors / 20 frames**, host 20/20, **0.393 / 0.392 ms per frame** — rejected before the matcher runs (was **159.6 ms/frame** on the FIX4 build of this worktree) |
| w2 | unanchored (E=3, `binomial(603,3)` ≈ 36M): **21 / 21 quota errors**, host 21/21 for 20 `mgs_run_frame` calls (the known +1 batch artifact — scenario a itself records 601/600), **0.389 / 0.387 ms/frame** (one uncontained call was **724 ms**) |
| w3 | top-level R=12000 load: **`-4` in 0.611 / 0.563 ms**, quota-instructions, MGS_QUOTA marker, a good load right after (`w3_ok = 5`) — was contained only after **1415 ms** inside the delegated call |
| w4 | gmatch first call per frame 20/20 quota errors, host 20/20, **0.395 / 0.391 ms/frame**; the lazy quota-0-created iterator (default re-enabled before any frame) 20/20, host 20/20, **0.383 / 0.396 ms/frame** — contained at the first ARMED iteration, the trip leaving the iterator armed for the retry |
| w5 | lazy/plus/class/set frontier variants rotating per frame: **20 quota errors / 20 frames**, frame_n 20/20, **0.395 / 0.395 ms/frame** (`binomial(4002,2)` and `binomial(4003,2)` both > 5M) |
| w6 | full-width literal: plain find / pattern find / match / gsub / gmatch-first of `a`^10000 `b` over `a`^100000, rotating: **20 quota errors / 20 frames**, **3.627 / 3.792 ms/frame** (the pattern variants pay a ~640k analysis charge + a 10001-item parse per call; was **344–372 ms per plain call at zero charge**, up to ~1 s for the gsub/gmatch variants on this machine) |
| w7 | pattern at the cap, `rep(".*",8192)` over `"abc"`: (i) one find per frame — **exact 1..3 every frame**, 0 quota errors, 0 errors, **128.4 / 135.5 ms per 20 frames (6.4 / 6.8 ms/frame)** — the generation-tracked bitmap scan cut the estimator from **31.2 ms/frame** (FIX4 build, same machine) to ~6.5 ms/frame (≈4.8×; the rest is the 16384-byte parse + 8192×256 count/peak bookkeeping + the 1,048,576-unit charge itself); (ii) a capped loop of 8 finds per frame — **20/20 quota errors**, exactly **4 complete calls + 1 pre-check trip per frame** (`w7_loops = 4`: 4×1,049,601 = 4.20M < 5M, the 5th call's base+analysis = 1,049,601 ≥ the 801,596 remainder trips BEFORE analyzing), **24.5 / 24.8 ms/frame** |
| w8 | fidelity, fresh context: **11/11 exact-result checks** (leading-frontier `%f[%a]%a+`/`%f[%w]%w+` find/match/gmatch over `"  hello world"`, `%a+%f[%A]` 1..5, `^a*a*%f[%s]` 1..3, `%f[%w]%w` gsub → `"Hello World"`/2, plain+pattern find of a 5000-byte needle in itself 1..5000, long failing needle over zero candidates exact nil), **0 errors, 0 quota errors** |
| s | **94/94** fidelity checks, 0 errors, 0 quota errors — unchanged |
| v6 | **9/9** repeated-segment fidelity, 0 errors — unchanged |
| q, r | unchanged shape: q 0.431 ms/frame 20/20; r (needle) 0.392 ms/frame 20/20 (the full-width charge keeps the FIX2 long-needle probe contained — its fcap arithmetic moved to the new width) |
| u1–u5 | unchanged: u1 `instr_last` **18,862,146** (identical both runs and to the FIX3/FIX3b/FIX4 gates), load 127.2 / 128.7 ms; u5 5/5 frames complete, 0 quota errors, **31.7 / 32.3 ms/frame**, `instr_last` 1,181,072 |

Coordinator verification (independent rebuild + re-run before commit):
build exit 0, wasm **1,210,942 B** (identical size), quota proof a–w
**2x exit 0** — w1 0.388/0.394, w2 0.386/0.392 (21/21), w3 `-4` in
0.485/0.600 ms, w4 0.390/0.397 + lazy 0.381/0.388, w5 0.394/0.395,
w6 3.655/3.680, w7(i) 130.3/131.1 ms per 20 frames exact 1..3 with
0 errors, w7(ii) 4 loops/frame 25.2/25.0 ms/frame, w8 11/11,
s 94/94, v6 9/9, u1 `instr_last` 18,862,146, u5 31.9/31.9 ms/frame
0 quota errors (all ms/frame at DEFAULT quota, 20/20 quota errors
where the scenario is a containment probe); socket-node PASS
unmodified; wave-2 counter 0→601/600; socket E2E arcade
(`FORK_WEB_DIR` = this worktree) PASS exit 0, 2 internal runs —
pingMs 796.3/796.1, bwMs 168.1/145.8, counters hostSent 478,
hostRecv 275912, guestSent 275912, guestRecv 478, hostEof 2,
errors 0, reconnect 16/15/15/16 exact in both runs.
| a | counter 0→**601** / 600 frames, 0 errors, 239 ms |

**Socket proof** (`socket-node.mjs`, NOT modified): PASS, exit 0 —
`{"sandbox_ok":1,"surface_ok":1,"gc_skipped":0,"host_live":0}`.

**Wave-2 regression** (`proof-node.mjs`): counter 0→**601** / 600 frames,
`sandbox_ok=1`, `libs_ok=1`, baseline 234 ms / callback 0.391 ms per
frame — the blocker arm and the generation tracking add nothing
measurable to the per-frame path.

**Edge probes beyond the proof** (a throwaway node harness outside the
repo driving one call per frame and bisecting the exact minimal passing
instruction limit — a callback body is far under one hook interval, so
minimal passing limit = total charge + 1): non-frontier patterns keep
EXACTLY their FIX4 terms, with the delta being precisely the new
analysis charge — `^a*a*b` over `a`^200 `b`: 20,314 → 20,634
(Δ320 = 5×64; term `binomial(202,2)` = 20,301 unchanged);
`a*a*cb*b*d` over `a`^50`cb`^50`d`: 31,062,883 → 31,063,523 (Δ640 =
10×64, the two-instance product unchanged); `%d+d` over 20 digits:
233 → 489; `[ab]*[ab]*c` over `"ab"`×30`"c"`: 39,715 → 40,419;
`^a*b*c*` (linear peaks): 5 → 389; `find("world")` (literal scan):
5 → 325. The frontier flips as designed: `^a*a*%f[%z]` over `a`^200 `b`
was 25 (transparent → linear) and is now 20,954 = 13 + 640 +
`binomial(202,2)` (the partition term), while the leading-frontier word
pattern `%f[%a]%a+` over `"  hello world"` was 4 and is now 580 = 1 +
576 + 0 — still LINEAR, term unchanged at 0.

**Honest scope notes**: (1) the conservative worst case got wider —
since FIX5 a long needle or quantifier-free pattern that WOULD match
over a subject with many first-byte candidates can be rejected
(`F × plen/16` is the bound, not the cost); w8 pins the passing side of
that line but a sufficiently long matching needle over a sufficiently
candidate-rich subject is now legitimately rejectable. (2) The cap
pattern's estimator cost is ~6.5 ms per analysis, not zero — the
analysis charge (1,048,576 units) pays for ~5 analyses per frame at the
default quota, and the pre-check bounds the rest; a caller with a
raised quota still pays the O(items × 256) scan per analysis in wall
time. (3) A `%f` whose set makes it succeed at MANY partition
endpoints (e.g. `%f[%z]` over a subject whose only NUL is at the very
end) is still charged the full partition term — conservative, like
every other failing-suffix closer.

## FIX6 measured gate run (2026-12-29, same machine/toolchain: nobara-pc, emcc 7.0.5, node v25.4.0)

This round covers the FIX6 re-review work: the literal scan is charged
independently of the quantifier shape at `F × #pattern / 4` over the
GATE item (the first mandatory CHAR item after skipping leading
captures/frontiers/can-empty quantified items; a leading blocker or no
gate leaves `F` = the whole effective subject; plain find keeps
`F × #needle/16`, anchored patterns keep the `#pattern/16` floor), a
gmatch iterator's full first charge now applies once per external
INVOCATION (a serial in the engine context; the state table remembers
when it was last paid), pattern subjects are hard-capped at 1 MiB
(plain find exempt, init-offset nEff respected), every subject scan the
estimator runs is charged `extraScans × #subject / 2` and PRE-CHECKED
inside the analyzer (a budget that cannot pay runs none at all; gmatch
creation pays it per creation), the analysis charge rose to
`#pattern × 128`, the bitmap AND became 64-bit-word-wise with a fused
superset skip, `%class` bitsets are cached per parse, `table.sort`
charges the max string length over ALL elements (userdata-with-`__len`
unchanged), and `string.format` charges string args at /2 when the
format has a valid `%q` conversion. The w4 lazy-gmatch and scenario-o
proof mechanics were also fixed: the lazy iterator is now genuinely
created while the quota is disabled (placeholder restart →
`SetQuota(0)` → the iterator script load → re-enable), not analyzed at
creation under the default quota. Implemented by the opencode agent
(glm-5.3); the coordinator audited the full diff (correcting the
class-cache bitmap to OR-accumulate set elements — `[a%d]` must keep
both — and bounding the sort length walk against sparse huge-border
tables), rebuilt, and re-measured the table below.

**Why (the coordinator's re-review numbers, re-verified shapes)**:
`"b*" .. rep("a",5000) .. "b"` over `rep("a",100000)` closed only its
tiny `b*` segment (runSum 0 over an all-`a` subject) while every start
recursively compared ~5000 literal items — **2.85 s per frame, 11.4 s
at load**, at a 3-unit term; 8 distinct dangerous shapes over an
unanchored `z`^8M subject made the estimator's 9 subject scans cost
**246 ms per call**; the 16384-byte charset cap patterns measured
**67 / 60 ms per call** while `plen×64` charged 1,048,576; a sort with
short strings at exactly the sampled indices 1, `n/2`, `n` evaded the
length term; and `format("%q", …)` walked escape-heavy megabytes at
`/16`.

**Build**: `bash mgba-splitscreen/web/build.sh` exit 0. Artifact sizes
vs the FIX5 gate: wasm **1,211,782 B** (+840 B over 1,210,942), js
73,316 B, `libmgba.a` 1,883,496 B, `liblua.a` 327,062 B.

**Node quota proof** (`quota-proof-node.mjs`, scenarios a–x, 2 runs,
both exit 0; run 1 / run 2, ~11 s per run):

| Scenario | Measured |
| --- | --- |
| x1 | literal+quantifier frame, rotate find/match/gsub/gmatch-first of `b*..a^5000..b` over `a^100000`: **20 quota errors / 20 frames**, host 20/20, **2.89 / 2.88 ms per frame** — the literal charge `100000×5003/4` = 125,075,000 rejects before the matcher runs (was **2.85 s per frame**) |
| x2 | top-level find of the x1 shape: **`-4` in 3.75 / 3.73 ms**, quota-instructions, marker, good load right after (`x2_ok = 5`) — 125M > the 50M load budget (was **11.4 s**) |
| x3 | gmatch tail: iterator created + first iteration AT LOAD — **exact match 1..5001** (`x3_len = 5001`, charge `4 + 35000×5003/4` = 43.8M fits the load budget); the frame callback's `it()` re-pays c1 through the invocation serial and trips up front **20/20**, **0.386 / 0.383 ms per frame**. Fixture adjusted (and said so): the mandated `a^100000` tail would make c1 = 131M > the 50M load budget and fail the load itself, so the tail is 30000. Lazy-true variant (quota 0 before creation, the fixed mechanics): **20/20 contained**, **0.509 / 0.533 ms per frame** |
| x4 | 8-shape pattern over `z^8000000`: **20 quota errors / 20 frames**, **0.389 / 0.385 ms per frame** — rejected by the 1 MiB subject cap BEFORE any analysis (was 246 ms of estimator scans per call). Under-cap (`z^1048576`): a find loop is cut after **1 loop per frame** (the first call pays 4.27M incl. the 4.19M scan charge; the second's scan pre-check saturates and no scan runs), **40.7 / 39.3 ms per frame**; a gmatch creation loop: **11 creations per frame** (the first pays the scan charge, the rest pay base+analysis with saturated terms until the pre-check trips), **14.7 / 14.8 ms per frame** |
| x5 | charset cap patterns: `rep("[^a]*",3276).."[^a]"` over `"aaa"` (exact nil) and `rep("%a*",5461)` over `"123"` (exact empty 1..0), one find per frame — **exact, 0 quota errors, 0 errors**, **4.44 / 3.54 ms per frame** (was 67 / 60 ms per call pre-FIX6; the word-wise AND + superset skip + class cache). patB fixture adjusted: `"%a*"` is 3 bytes per item, so the stated 8192 items = 24576 B is OVER the 16384 pattern cap (correctly rejected by it); 5461 items = 16383 B sits at the cap like patA. Loop of 8 finds: **20/20 quota errors**, exactly **2 loops per frame** (2×~2.1M < 5M, the 3rd trips the base+analysis pre-check), **7.28 / 6.75 ms per frame** |
| x6 | sort sample evasion (short at 1/2/2500/5000, 256-byte common-prefix elsewhere): **20/20 quota errors**, host 20/20, **37.5 / 36.1 ms per frame** (4 sorts + trip; the all-elements walk early-stops at the 256 clamp). `%q` loop `format("%q", rep("\1a",500000))`: **20/20 quota errors**, **60.1 / 60.4 ms per frame** (~9 escapes per frame at the /2 charge + allocator, deadline-clamped) |
| x7 | FIX6 fidelity, fresh context: **21/21 exact-result checks** (small `b*`+needle find/match/gsub/gmatch, anchored `^b*..a^5000..b` over its exact match, the 8-shape pattern exact incl. captures, complement-set/class shapes on words, common-prefix sort order, `%q` escapes, `gmatch %a+` 32768/32768 over ~128 KiB, `%d+` at the end of an 800002-byte subject), **0 errors, 0 quota errors** |
| w7 | pattern at the cap, `rep(".*",8192)` over `"abc"`: (i) one find per frame — **exact 1..3 every frame**, 0 quota errors, **5.48 / 5.47 ms per frame** (the no-gate literal term 3×16384/4 = 12,288 replaces the FIX5 linear-0 term; slightly faster than FIX5's 6.4/6.8 — the word-wise AND); (ii) the capped loop of 8 finds — **20/20 quota errors**, exactly **2 complete calls + 1 pre-check trip per frame** (`w7_loops = 2`: 2×2.11M < 5M, the 3rd's base+analysis = 2,098,177 ≥ the 789,270 remainder), **13.1 / 10.6 ms per frame** |
| w4 | gmatch frontier 20/20 at 0.395/0.385 ms/frame; the lazy variant now exercises the REAL lazy path (placeholder → SetQuota(0) → script load → re-enable) and stays **20/20 contained at 0.385 / 0.377 ms per frame** — same assertions as FIX5, now actually z-armed |
| w1–w3, w5, w6 | unchanged shape: w1 0.402/0.387, w2 0.394/0.382 (21/21), w3 `-4` in 0.61/0.49 ms, w5 0.394/0.387, w6 4.13/4.06 ms/frame (the pattern variants now pay the /4 literal — same trip, same time) |
| s, v6, w8 | **94/94**, **9/9**, **11/11** — 0 errors, 0 quota errors, unchanged |
| q, r | unchanged shape: q 0.429/0.426 ms/frame 20/20 |
| u1–u5 | unchanged: u1 `instr_last` **18,862,146** (identical both runs and to the FIX3/FIX3b/FIX4/FIX5 gates), load 127.6 / 126.0 ms; u5 5/5 frames complete, 0 quota errors, **31.7 / 32.2 ms per frame**, `instr_last` 1,181,072 |
| o | SetQuota(0) coroutine reactivation unchanged (ordering now explicitly the placeholder mechanics the w4 lazy variant shares) |

**Socket proof** (`socket-node.mjs`, NOT modified): PASS, exit 0 —
`{"sandbox_ok":1,"surface_ok":1,"gc_skipped":0,"host_live":0}`.

**Wave-2 regression** (`proof-node.mjs`): counter 0→**601** / 600
frames, `sandbox_ok=1`, `libs_ok=1`, baseline 234.9 ms / callback
0.385 ms per frame — the gate search, the serial and the word-wise AND
add nothing measurable to the per-frame path.

**Honest scope notes**: (1) the conservative worst case is wider — see
the residual list's four new FIX6 entries (long literal behind a
can-empty prefix at `/4`, >1 MiB pattern subjects, one-match-per-frame
gmatch re-paying the full charge, cap-pattern loops cut at ~2/frame).
(2) The x4 under-cap find loop still pays ~40 ms of REAL estimator
scans once per frame (9 scans × 1 MiB) before the scan charge catches
the second call — bounded by the scan charge itself, but a caller with
a raised quota pays that wall time per call. (3) The x6 `%q` loop
measures ~60 ms per frame: the instruction charge cuts it at ~9 calls,
the 50 ms deadline clamps the rest — a >50 ms frame overshoot of the
documented one-checkpoint kind. (4) Two FIX6 fixtures deviate from the
task's stated numbers and say so in the proof source: the x3 tail
(a^100000 → a^30000, else the load itself fails) and the x5 class
pattern (`rep("%a*",8192)` → `rep("%a*",5461)`, else it is over the
pattern cap); the measured charges elsewhere confirmed the mandated
arithmetic exactly (e.g. `%a*`×100 charges 19 + 300×128 + 225 =
38,644, matching the probe to the unit).

## FIX7 measured gate run (2026-12-29, same machine/toolchain: nobara-pc, emcc 7.0.5, node v25.4.0)

This round covers only the FIX7 re-review calibration: the unanchored
pattern literal term's divisor **4 → 1**. FIX6's `/4` contained the
original probe (`100000×5003/4` = 125M) but not a shape scaled to the
budget — `F × #pattern` just under 4× the budget charged just under
the budget and burned that many recursive item steps, measured by the
re-review at **120–177 ms per frame and 1469 ms at load** (deadlines
50/500 ms). At `/1` (~1 item step per charged unit, ~175M steps/s)
the most work a fitting charge can buy is ~28 ms in a frame and
~285 ms at load; `/2` (~57 ms/frame) was rejected. Plain find keeps
`/16`, the anchored floor keeps `/16`, and nothing else in the model
changed. Implemented by the coordinator directly (opencode glm-5.3
spent over an hour in the read phase with no diff under provider
contention and was stopped; the FIX7 prompt is preserved with the
coordinator's records) — the coordinator built and re-proved
everything below.

**Build**: `bash mgba-splitscreen/web/build.sh` exit 0. Artifact sizes
vs the FIX6 gate: wasm **1,211,737 B** (−45 B vs 1,211,782), js 73,316 B,
`libmgba.a` 1,883,448 B, `liblua.a` 327,062 B.

**Node quota proof** (`quota-proof-node.mjs`, scenarios a–y, 2 runs,
both exit 0; run 1 / run 2):

| Scenario | Measured |
| --- | --- |
| y1 | scaled frame, rotate `b?`/`b-`/`(b*)`/`b*`+`a^42..b` over `a^100000`, find/match/gsub: **20/20 exact nil/0, 0 quota errors, 0 errors**, **27.51 / 27.67 ms per frame** (literal charge 4.5M/4.7M of 5M; was **120–177 ms/frame** at `/4`) |
| y2 | scaled loads, find(`b?`)/match(`b-`)/gsub(`(b*)`) of prefix+`a^450..b` over `a^100000`: **rc 0, exact nil/0**, loadMs **find 263.0 / 268.8, match 264.0 / 264.9, gsub 265.3 / 270.1 ms** (literal 45.3M/45.5M of 50M; was **1469 ms** at `/4`) |
| x1 | literal+quantifier frame rotate: **20/20 quota errors**, **2.90 / 2.94 ms per frame** (charge now `100000×5003` = 500,300,000) |
| x2 | top-level find of the x1 shape: **`-4` in 3.69 / 3.81 ms**, good load right after |
| x3 | gmatch tail, resized fixture (needle a^1000, tail a^30000, c1 `4 + 31000×1003` = 31,093,004): **exact match 1..1001 at load**, frame `it()` **20/20 contained**, **0.452 / 0.396 ms per frame**; lazy-true variant **20/20**, **0.412 / 0.421 ms per frame** |
| x7 | FIX6 fidelity: **21/21 exact**, 0 errors, 0 quota errors |
| s, v6, w8 | **94/94**, **9/9**, **11/11** — 0 errors, 0 quota errors (w8 pattern needle now 25M at load, still < 50M) |
| rest a–x | unchanged shape, all passing (u1 `instr_last` 18,862,146 identical; u5 32.50 / 32.45 ms per frame, 0 quota errors; x4 cap 0.391 / 0.395 + find loop 40.7 / 40.9 + creation loop 14.2 / 14.1; x5 single exact 4.26 / 3.55, loop 2/frame 6.87 / 6.77; x6 sort 33.3 / 33.2, `%q` 59.9 / 59.0; w7 single exact 6.03 / 5.65, loop 2/frame) |

**Socket proof** (`socket-node.mjs`, NOT modified): PASS, exit 0 —
`{"sandbox_ok":1,"surface_ok":1,"gc_skipped":0,"host_live":0}`.

**Wave-2 regression** (`proof-node.mjs`): counter 0→**601** / 600
frames, `sandbox_ok=1`, `libs_ok=1`, baseline 234.7 ms / callback
0.381 ms per frame.

**Socket E2E** (arcade, `FORK_WEB_DIR` = this worktree): PASS exit 0,
2 runs — pingMs 796.1 / 796.0, bwMs 144.1 / 144.2, counters hostSent
478, hostRecv 275912, guestSent 275912, guestRecv 478, hostEof 2,
errors 0, reconnect 16/15/15/16 exact in both runs.

**Honest scope notes**: (1) the conservative worst case widens again
— a long literal behind a can-empty prefix is now charged the full
`F × #pattern` (w8's pattern needle 25M at load, rejectable in a
frame; x3's fixture resized and stated). (2) The scaled y shapes are
the most matcher work a fitting charge can buy by construction
(~90–95% of budget); their measured ms/frame and loadMs above are
the residual-overshoot evidence, and zero quota errors means the
forced post-delegation clock read never tripped.

## FIX8 measured gate run (2026-12-29, same machine/toolchain: nobara-pc, emcc 7.0.5, node v25.4.0)

This round covers the FIX8 re-review HOLD — the literal term now charges the
EXPANDED per-attempt width `W = #pattern + Σ (bounded capture length)`
over every backreference item (the probe `(a^295)%1×147b` over `a`^80000
paid 47.4M of the 50M LOAD budget in pattern bytes while the matcher
memcmp-compared 295 bytes per `%1` at every start, **1124 ms at load** in the
re-review measurement) — plus the coordinator's audit fix found on this
diff: a position capture `()` pushed a frame in the width walk although the
parser consumes BOTH parens (no `)` item follows), so the stack desynced —
in `((a^295)())%1×147b` the final `)` popped the position frame instead of
capture1, capture1 never closed, every `%1` added 0, `W` stayed 596 and
`80,000×596` = 47,680,000 FIT the load budget (the HOLD shape escaped).
Fixed: `CAP_OPEN` with a position payload consumes its capture number but
pushes NO frame, contributes 0 and is never a backref target; the
`_LUAQ_CAP_FRAMES_MAX` comment was also corrected — a saturated `W` rejects
in the precharge with the QUOTA error (delegation never runs, so stock's
"too many captures" error does not surface on that path).

**Build**: `bash mgba-splitscreen/web/build.sh` exit 0. Artifact sizes vs
the FIX7 gate: wasm **1,212,552 B** (+815 B, +0.07% over 1,211,737), js
73,316 B (unchanged), `libmgba.a` 1,884,280 B, `liblua.a` 327,062 B. The
+815 B is the width walk (the parser's aux byte, the capture frames, the
backref records and the saturating adds) and the position-capture fix.

**Node quota proof** (`quota-proof-node.mjs`, scenarios a–z, 2 runs, both
exit 0; run 1 / run 2):

| Scenario | Measured |
| --- | --- |
| z1 | frame rotate find/match/gsub of `(a^295)%1×147b` over `a`^80000: **20/20 quota errors, frames advancing**, **0.57 / 0.58 ms per frame** (charge `F×W` = 3,516,560,000 vs the 5M frame budget) |
| z2 | frame scaled FITTING (the calibration pin), `(a^20)%1×20b` over `a`^10000: **20/20 exact nil/0, 0 quota errors, 0 errors**, **4.31 / 4.29 ms per frame** (charge 4,630,000 + analysis 8,064 of 5M) |
| z3 | load containment, original shape, find/match/gsub/gmatch-first: **`rc -4` quota each**, loadMs **1.22 / 1.30, 1.08 / 1.17, 1.30 / 1.17, 1.30 / 1.17 ms** (was **1124 ms** pre-FIX8, re-review measurement), lastErrorCode quota-instructions, MGS_QUOTA marker, good load right after `rc 0`; the gmatch shape as the model has it — creation fits, the FIRST iteration fails contained |
| z4 | load scaled FITTING, `(a^20)%1×25b` over `a`^80000: **rc 0, exact nil/0**, loadMs **find 42.7 / 36.9, match 39.2 / 36.7, gsub 40.7 / 36.7 ms** (charge 45,840,000 of 50M) |
| z5 | variants: can-empty prefix frame **20/20 quota, 0.75 / 0.68 ms per frame**; class-set load **`rc -4`, 1.22 / 1.14 ms**; nested discriminating frame **20/20 quota, 0.42 / 0.41 ms per frame** (naive capture1=25 would charge 2.99M and fit); multiple-captures discriminating frame **20/20 quota, 0.42 / 0.42 ms per frame** (only-%1 would charge 4.05M and fit); variable capture load **`rc -4`, 1.05 / 1.12 ms** (W adds 0 by design; the segment term contains it); anchored load **`rc 0` exact nil, 1.05 / 1.13 ms**; **position capture `((a^295)())%1×147b` load `rc -4`, 1.05 / 1.30 ms** — the audit escape contained (the desynced walk would charge 47,680,000 and fit the 50M load budget, running the full HOLD) |
| z6 | legitimate backref fidelity, frame callback: **12/12 checks, 0 failed, 0 quota errors, 0 errors** (both runs) — incl. both position-capture fixtures: `()(a^10)%2` numbering and `((a^10)())%1` (the `()` inside a bounded capture, capture1 length 10, `%1` repeats it, exact find 1..20) |
| x1 | FIX6 literal+quantifier frame rotate: **20/20 quota errors**, **3.55 / 2.85 ms per frame** |
| y1 | FIX7 scaled frame rotate: **20/20 exact nil/0, 0 quota errors, 0 errors**, **28.65 / 27.00 ms per frame** |
| y2 | FIX7 scaled loads: **rc 0, exact nil/0**, loadMs **find 309.4 / 261.8, match 277.1 / 263.3, gsub 321.2 / 272.0 ms** |
| s, v6, w8 | **94/94**, **9/9**, **11/11** — 0 failed, 0 errors of any kind (both runs; no-backref patterns keep `W = #pattern`, so every FIX7 charge is unchanged) |
| rest a–z | full suite asserted `all scenarios a-z passed` in both runs, exit 0 both |

**Socket proof** (`socket-node.mjs`, NOT modified): PASS, exit 0 —
`{"sandbox_ok":1,"surface_ok":1,"gc_skipped":0,"host_live":0}`.

**Wave-2 regression** (`proof-node.mjs`, NOT modified): counter 0→**601** /
600 frames, `sandboxOk=1`, `libsOk=1`, two runs both exit 0 — baseline
234.5 / 240.3 ms, callback phase 0.383 / 0.386 ms per frame.

**Socket E2E** (arcade, `FORK_WEB_DIR` = this worktree, dist copies the
1,212,552 B wasm / 73,316 B js measured above): PASS exit 0, 2 runs —
pingMs 796.0 / 796.1 (rttAvg 15.92 / 15.92 ms), bwMs 148.0 / 140.3
(1.69 / 1.78 MiB/s), counters hostSent 478, hostRecv 275912, guestSent
275912, guestRecv 478, hostEof 2, errors 0, reconnect 16/15/15/16 exact in
both runs.

**Honest scope notes**: (1) no a–y scenario broke — the FIX8 charge only
widens patterns that contain a backreference, and no existing fixture has
one in its charged path (s/v6/w8/w7/x/y all exact as before). (2) The
position-capture fix is discriminated both ways: `((a^295)())%1×147b` is
now contained at load (z5) while `((a^10)())%1` still matches exactly
(z6). (3) The conservative worst case statement from FIX7 carries over
with `W` in place of `#pattern`: a bounded-capture needle-shaped pattern
repeated by backreferences can be rejected while a real match would
compare cleanly; z2/z4 pin the fitting side.

## FIX9 measured gate run (2026-12-29, same machine/toolchain: nobara-pc, emcc 7.0.5, node v25.4.0)

This round covers the FIX9 re-review HOLD — three composition escapes:
a variable capture's backreferences now charge its mandatory MINIMUM
length in `W` (`(b*a^295)%1×147b` over `a`^80000 fit the load budget
at `F × #pattern` = 47,520,000 and burned **1128 ms at load**), and
the dangerous-segment partitions term is multiplied by the attempt
width, `term = max(segmentTerm × W, F × W)` (`^a*a*a^500b` sized to
fit the partition term burned **1025 ms/frame and 19.9 s at load**;
the frontier-closer variant `^a*a*a^500%f[%z]b` **568 ms**). The
linear `R/16` candidate term is not multiplied and there is no
suffix-position tracking — the full `W` multiplies even when the
suffix precedes the segment or sits behind a frontier that fails
first (documented conservative bound, one dimension, no new cap).

**Build**: `source ~/emsdk/emsdk_env.sh && bash
mgba-splitscreen/web/build.sh` exit 0; wasm **1,213,144 B** (+592 B
over the FIX8 1,212,552), js 73,316 B (unchanged).

**Node quota proof** (`quota-proof-node.mjs`, scenarios a–aa, 2 runs,
both exit 0; run 1 / run 2):

| Scenario | Measured |
| --- | --- |
| aa1 | frame `(b*a^295)%1×147b`/`a`^80000 rotate: **20/20 quota, 0.68 / 0.69 ms/frame**; load find/match/gsub/gmatch-first: **`rc -4` each, 1.20–1.28 / 1.19–1.25 ms** (was 1128), good load after `rc 0` |
| aa2 | frame scaled FITTING `(b*a^20)%1×20b`/`a`^10000 (charge 4,650,000 of 5M): **20/20 exact, 0 quota errors, 4.28 / 4.54 ms/frame**; load scaled `(b*a^20)%1×25b`/`a`^80000 (46,000,000 of 50M): **`rc 0` exact, 36.6–37.0 / 37.9–39.2 ms** |
| aa3 | frame `^a*a*a^500b`/`a`^2000 rotate: **20/20 quota, 0.62 / 0.62 ms/frame** (was 1025); load over `a`^9000: **`rc -4` each, 0.66–0.67 / 0.67–0.70 ms** (was 19.9 s) |
| aa4 | frame scaled FITTING `^a*a*a^40b`/`a`^450 (product 4,586,670 of 5M): **20/20 exact, 0 quota errors, 23.65 / 23.63 ms/frame**; load scaled `^a*a*a^25b`/`a`^1800 (48,681,030 of 50M): **`rc 0` exact, 258.5–258.9 / 255.5–263.2 ms** |
| aa5 | frame `^a*a*a^500%f[%z]b`/`a`^2000: **20/20 quota, 0.63 / 0.64 ms/frame** (was 568); load `a`^9000 **`rc -4`, 0.67–0.68 ms**; scaled FITTING `^a*a*a^34%f[%z]b`/`a`^450: **20/20 exact, 0 quota, 21.69 / 21.60 ms/frame** |
| aa6 | load variants `(a^295b+)`/`(b-a^295)`/`([b]*a^295)`/`((b*a^295))` **`rc -4`, 1.17–1.32 ms**; inner-backref discriminating frame **20/20 quota, 0.44 / 0.43 ms/frame**; unanchored product **20/20 quota, 0.63 / 0.65**; gmatch first iteration **`rc -4`, 0.63 / 0.62 ms**; frontier-before-suffix **20/20 quota, 0.62 / 0.64** |
| aa7 | fidelity **8/8 exact, 0 errors** (variable-capture backref, `%b` in capture, segment+literal, frontier, date) |
| s, v6, w8, x7, z6 | **94/94**, **9/9**, **11/11**, **21/21**, **12/12** — 0 failed, 0 errors (both runs; no a–z scenario broke) |
| y1, z2 | re-measured fitting pins: y1 **20/20 exact, 0 quota, 27.05 / 27.27 ms/frame**; z2 **20/20 exact, 0 quota, 4.21 / 4.30 ms/frame** |
| rest a–aa | full suite asserted `all scenarios a-aa passed` in both runs, exit 0 both |

**Socket node** (`socket-node.mjs`, unmodified): exit 0,
`sandbox_ok 1, surface_ok 1`. **Wave-2 counter** (`proof-node.mjs`):
exit 0, counter **0→601/600**.

**Socket E2E** (arcade, `FORK_WEB_DIR` = this worktree, dist copies
the 1,213,144 B wasm / 73,316 B js measured above): PASS exit 0, 2
runs — pingMs 796.0 / 795.9 (rttAvg 15.92 / 15.92 ms), bwMs 148.1 /
176.3 (1.69 / 1.42 MiB/s), counters hostSent 478, hostRecv 275912,
guestSent 275912, guestRecv 478, hostEof 2, errors 0, reconnect
16/15/15/16 exact in both runs.

**Honest scope notes**: (1) no a–z scenario broke — the product only
multiplies the dangerous-partitions term, and the calibrated shapes
are literal-dominated (y/x3) or tiny-segment (v6/x7); the aa4/aa5
scaled pins show a fitting product charge buys ~24 ms/frame and
~259 ms at load, inside both deadlines. (2) The first aa6 draft
pinned `(b+a^295)%1×147b` as containment and the proof correctly
rejected the fixture: a leading `b+` is the gate item (`F` = 0 over
an all-`a` subject, the matcher dies on the first byte — genuinely
cheap, load `rc 0` in 2.6 ms); the variant now uses `(a^295b+)`
(gate `a`, min 296, same arithmetic). (3) Conservative widening is
documented, not hidden: small patterns pay `W`× more segment charge
(`a*a*c` ×5, frame reject threshold `R` ~3162 → ~1413), and the
frontier-before-suffix shape is charged for a suffix walk that
never happens (aa6). (4) Executor: opencode (glm-5.3) hit its weekly
usage limit before starting this round, so the coordinator
implemented FIX9 directly from the preserved prompt
(`fix9-opencode-prompt.md` in the coordinator workspace) and ran
every gate; no executor diff was audited because none was produced.
(5) Two extra verification runs under heavy machine contention
(load average ~8–19 from parallel fronts) flaked on the
timing-sensitive x4 find-loop (`loops: 0` — the 9×1 MiB estimator
scans tripped the 50 ms frame deadline before the first find
returned); the FIX9 charge on that shape is +63 units (segment floor
1 × `W` 64) and the suite passed a–aa on the two gate runs above
and again on a fifth run under load average ~19.

## FIX10 measured gate run (2026-12-29, same machine/toolchain: nobara-pc, emcc 7.0.5, node v25.4.0)

This round covers the FIX10 re-review HOLD — segment × balance-scan
composition: the FIX9 product priced a `%b` item at its 4 pattern
bytes while matchbalance walks the balanced content, invisible to
the balance term's open/close runs (`^a*a*%b()z` over `a`^450
`(` `c`^400000 `)` fit the frame budget at 3,669,336 and ran
**119 ms/frame**; count-3 segment **484 ms**; load-scaled
`a`^1400 `(` `c`^900000 **823 ms**; gmatch first iteration
**492 ms** — all measured pre-FIX10 on this machine). The product's
attempt width is now `max(W, B)`, `B` the exact subject-derived
balance-scan width (≤ 8 distinct pairs scanned and charged, more
pairs fall back to `nEff − firstOpenPos`); the literal term stays
`F × W`, a `B/16` floor applies after the product, and the gmatch
per-iteration term carries the same factor with a `max(Rb, B)/16`
balance floor. Capture-`%b` + backreference audited: the compare
is bounded by `B` beyond the capture's mandatory minimum.

**Build**: `source ~/emsdk/emsdk_env.sh && bash
mgba-splitscreen/web/build.sh` exit 0; wasm **1,214,117 B** (+973 B
over the FIX9 1,213,144), js 73,316 B (unchanged).

**Node quota proof** (`quota-proof-node.mjs`, scenarios a–ab, 2 runs,
both exit 0; run 1 / run 2):

| Scenario | Measured |
| --- | --- |
| ab1 | frame `^a*a*%b()z`/`a`^450`(c^400000)` rotate: **20/20 quota, 1.83 / 1.93 ms/frame** (was 119 ms at a fitting charge) |
| ab2 | load HOLD shape: **`rc -4` each, 4.43–4.64 ms**; load-scaled `a`^1400`(c^900000` unclosed: **`rc -4` each, 9.47–9.77 ms** (was 823 ms), good load after `rc 0` |
| ab3 | count-3 frame: **20/20 quota, 1.88 / 1.83 ms/frame** (was 484 ms); load **`rc -4` each, 4.47–6.03 ms** |
| ab4 | scaled FITTING frame `^a*a*%b()z`/`a`^450`(c^10)` (charge 4,892,448 of 5M): **20/20 exact, 0 quota errors, 1.34 / 1.39 ms/frame**; load `a`^1400 (47,140,848 of 50M): **`rc 0` exact, 9.33–9.96 ms** |
| ab5 | gmatch frame first-iteration: **20/20 quota, 1.80 / 1.89 ms/frame** (was 492 ms); load find/match/gsub/gmatch-first **`rc -4` each, 4.42–4.84 ms**; scaled FITTING iterator 8 × `a`^10`(c^40)`: **8/8 exact (416 bytes), 0 quota, 0.44 / 0.39 ms** in one frame |
| ab6 | backref frame `^a*a*(%b())%1z`/`a`^60`(c^450000)(c^450000)` rotate: **20/20 quota, 3.90 / 3.63 ms/frame** (old charge 4,447,632 fit); load **`rc -4` each, 9.52–10.02 ms**; capture-first `(%b())a*a*%1z` load **`rc -4` each, 9.13–9.84 ms** |
| ab7 | fidelity **12/12 exact, 0 errors** (trailing-subject span, capture-`%b` backrefs, gmatch `%b()`, `%b[]`, nested, no-open, depth-100, open==close, multiple and 9 pairs) |
| s, v6, w8, x7, z6, aa7 | **94/94**, **9/9**, **11/11**, **21/21**, **12/12**, **8/8** — 0 failed, 0 errors (both runs; no a–aa scenario broke) |
| y1, z2 | re-measured fitting pins: y1 **20/20 exact, 0 quota, 27.55 / 27.42 ms/frame**; z2 **20/20 exact, 0 quota, 4.35 / 4.33 ms/frame** |
| rest a–ab | full suite asserted `all scenarios a-ab passed` in both runs, exit 0 both |

**Socket node** (`socket-node.mjs`, unmodified): exit 0,
`sandbox_ok 1, surface_ok 1`. **Wave-2 counter** (`proof-node.mjs`):
exit 0, counter **0→601/600**.

**Socket E2E** (arcade, `FORK_WEB_DIR` = this worktree, dist copies
the 1,214,117 B wasm / 73,316 B js measured above; `npm ci` in
`tests/socket-e2e` first — playwright was not installed): PASS
exit 0, 2 runs — pingMs 796.1 / 795.9 (rttAvg 15.92 / 15.92 ms),
bwMs 144.1 / 140.1 (1.73 / 1.78 MiB/s), counters hostSent 478,
hostRecv 275912, guestSent 275912, guestRecv 478, hostEof 2,
errors 0, reconnect 16/15/15/16 exact in both runs.

**Honest scope notes**: (1) no a–aa scenario broke — patterns
without `%b` charge exactly what FIX9 charged (`B` = 0 there), and
the `%b` fidelity shapes (s, aa7) stay exact. (2) `B` is exact,
not `nEff`: ab7's trailing-subject shape and ab5-fit's repeated
blocks pass where an `nEff`-conservative width would reject them;
the conservative side is documented, not hidden — a segment whose
partitions rarely reach the `%b` item still pays partitions × `B`
(ab6 capture-first), and more than 8 distinct `%b` pairs fall back
to `nEff − firstOpenPos` (ab7 pins the small-subject passing
side). (3) The estimator now runs up to 8 extra charged subject
scans on many-pair `%b` patterns (one per pair, counted in the
scan pre-check); containment frames above measure 1.8–3.9
ms/frame including those scans over 400–900 KB subjects, inside
the 50 ms deadline. (4) Executor: opencode's weekly usage limit
was already known to be exhausted, so the coordinator implemented
FIX10 directly (redistributed without an executor round, as
instructed) and ran every gate; no executor diff was audited
because none was produced.

## FIX11 measured gate run (2026-12-29, same machine/toolchain: nobara-pc, emcc 7.0.5, node v25.4.0)

This round covers the FIX11 re-review HOLD — starts × `B` with no
segment: FIX10 claimed the balance run term prices the
candidate-start dimension, but with the gate byte breaking the
open runs, `a%b()z` over (`a(` ×1400) `c`^900000 (`)` ×1400)
charged 1,947,910 total fitting both budgets while 1400 starts
each rescanned a ~904,199-byte span (**813 ms/frame, 818 ms at
load, 812 ms gmatch first iteration**, measured pre-FIX11 on
this machine, probe before the fix). A starts floor `F × B/16`
now applies after the segment product and the literal max
whenever every start is tried and a `%b` item is reachable from
a candidate start (`F` = gate count, or `nEff` with a
blocker/no gate; anchored keeps `B/16` only; gmatch pays it in
c1, c2 keeping its one-scan floor since later iterations scan a
suffix of the priced starts). Probe floor 79,117,412, rejected
in the precharge at both budgets.

**Build**: `source ~/emsdk/emsdk_env.sh && bash
mgba-splitscreen/web/build.sh` exit 0; wasm **1,214,229 B** (+112 B
over the FIX10 1,214,117), js 73,316 B (unchanged).

**Node quota proof** (`quota-proof-node.mjs`, scenarios a–ac, 2
clean runs, both exit 0; run 1 / run 2 — machine under committee
load, load average ~15–25 during the gate; see scope note 3):

| Scenario | Measured |
| --- | --- |
| ac1 | frame `a%b()z`/(`a(` ×1400)`c`^900000(`)` ×1400) rotate: **20/20 quota, 3.18 / 4.23 ms/frame** (was 813 ms at a fitting 1,947,910 charge) |
| ac2 | load find/match/gsub/gmatch-first: **`rc -4` each, 9.25–9.79 / 9.68–14.93 ms** (was 818 ms), good load after `rc 0` |
| ac3 | gmatch frame first-iteration: **20/20 quota, 3.17 / 4.54 ms/frame** (was 812 ms); blocker-gate `%b()z` load find/match/gsub/gmatch-first **`rc -4` each, 8.40–8.67 / 9.30–12.82 ms** |
| ac4 | scaled FITTING frame (`a(` ×75)`c`^450000(`)` ×75) (total 2,589,761 of 5M): **20/20 exact, 0 quota errors, 27.68 / 42.26 ms/frame** (run 2 under load average ~20); load (`a(` ×550)`c`^750000(`)` ×550) (26,637,459 of 50M): **`rc 0` exact, 274.88–287.36 / 383.27–404.36 ms** |
| ac5 | gmatch small blocks: 5000 × `a(c^40)z` **5000/5000 exact (220,000 bytes), 0 quota, 4.75 / 5.56 ms** in one frame; 5000 × `(c^40)` pure `%b()` **5000/5000 exact (210,000 bytes), 0 quota, 4.74 / 5.08 ms** |
| ac6 | fidelity **12/12 exact, 0 errors** (anchored + single-start huge span, repeated small blocks, capture-`%b` backref, open==close, no-open, nested, multiple pairs, frontier+gate) |
| s, v6, w8, x7, z6, aa7, ab7 | **94/94**, **9/9**, **11/11**, **21/21**, **12/12**, **8/8**, **12/12** — 0 failed, 0 errors (both runs; no a–ab scenario broke) |
| y1, z2 | re-measured fitting pins: y1 **20/20 exact, 0 quota, 27.24 / 36.61 ms/frame**; z2 **20/20 exact, 0 quota, 4.32 / 6.33 ms/frame** |
| rest a–ac | full suite asserted `all scenarios a-ac passed` in both clean runs, exit 0 both |

**Socket node** (`socket-node.mjs`, unmodified): exit 0,
`sandbox_ok 1, surface_ok 1`. **Wave-2 counter** (`proof-node.mjs`):
exit 0, counter **0→601/600**.

**Socket E2E** (arcade, `FORK_WEB_DIR` = this worktree, dist copies
the 1,214,229 B wasm / 73,316 B js measured above): PASS
exit 0, 2 runs — pingMs 812.0 / 893.5 (rttAvg 16.24 / 17.87 ms),
bwMs 204.4 / 194.5 (1.22 / 1.29 MiB/s), counters hostSent 478,
hostRecv 275912, guestSent 275912, guestRecv 478, hostEof 2,
errors 0, reconnect 16/15/15/16 exact in both runs.

**Honest scope notes**: (1) patterns without `%b` charge exactly
what FIX10 charged (`B` = 0, floor inert), anchored `%b` keeps
the `B/16` floor only, and the `%b` fidelity shapes (s, aa7,
ab5-fit, ab7) stay exact. (2) The floor is conservative in the
documented direction: `F` counts candidate starts, not starts
that actually reach the `%b` item (no reachability tracking
beyond the gate), so many gate bytes plus one huge span can
reject a fast search; ac5/ac6 pin the passing side (repeated
small blocks at scale, anchored/single-start huge span). The
scaled fitting pin ac4 is sized ~52% of each budget — its
matcher work is real per-start rescans, and an earlier ~66%
sizing measured 35–40 ms/frame and tripped the 50 ms deadline
once under load average ~25, so the pin keeps deadline margin
instead of sitting at the budget edge. (3) Gate timing flakes,
recorded not hidden: intermediate quota-proof attempts under
load average ~15–25 failed pre-existing timing-sensitive
scenarios x4 (find-loop `loops: 0`, estimator scans over 1 MiB
tripping the frame deadline — no `%b`, charge unchanged by
FIX11) and u5 (byte-wise verify incomplete), and the earlier
ac4 sizing above; the two clean a–ac runs in the table are the
final proof. (4) Executor: opencode's weekly usage limit was
already known to be exhausted, so the coordinator implemented
FIX11 directly (redistributed without an executor round, as
instructed) and ran every gate; no executor diff was audited
because none was produced.

## FIX12 measured gate run (2026-12-29, same machine/toolchain: nobara-pc, emcc 7.0.5, node v25.4.0)

This round covers the FIX12 re-review HOLD — starts × Σ spans of
sequential `%b` items: FIX11's audit claimed disjoint sequential
spans make one `B` per start the right dimension, but
disjointness bounds their sum by the subject, not by `B`.
`"a" .. ("%b()a" ×500) .. "z"` over (`a(c^1045)`) ×1000 charged
3,935,913 total (literal `F × W` = 2,502,000; FIX11 floor
`F × B/16` = 65,437 at `B` = 1047; base 65,657 + analysis
320,256 + scan 1,048,000) fitting the frame budget while each
start walked up to 500 sequential blocks (**271 ms/frame,
267 ms gmatch first iteration**, measured pre-FIX12 on this
machine, probe before the fix); load-scaled (128-byte blocks
×8000, 1000 items) charged 41,744,569 fitting the load budget
and burned **734 ms at load**. Every `%b` width dimension now
uses the sequential width `S = min(nEff, Σ Bi)` over `%b` items
(`Bi` the exact span of the item's pair, occurrences summed,
distinct pairs scanned once — no new subject scans, scan charge
unchanged): starts floor `F × S/16`, segment product
`wf = max(W, S)` in firstTerm AND itTerm, bare/anchored floor
`S/16`, per-iteration balance floor `max(Rb, S)/16`. Probe
`S` = 523,500, floor 32,718,750, total 34,152,663, rejected at
the frame budget (the same shape fits load at that total,
~279 ms inside the 500 ms deadline); load shape `S` = 127,000,
floor 63,500,000, total 65,228,569, rejected at load.

**Build**: `source ~/emsdk/emsdk_env.sh && bash
mgba-splitscreen/web/build.sh` exit 0; wasm **1,214,337 B** (+108 B
over the FIX11 1,214,229), js 73,316 B (unchanged).

**Node quota proof** (`quota-proof-node.mjs`, scenarios a–ad, 2
clean runs, both exit 0; run 1 / run 2 — load average ~4–8
during the gate):

| Scenario | Measured |
| --- | --- |
| ad1 | frame HOLD shape rotate find/match/gsub: **20/20 quota, 4.29 / 4.13 ms/frame** (was 271 ms at a fitting 3,935,913 charge) |
| ad2 | load-scaled find/match/gsub/gmatch-first: **`rc -4` each, 4.63–4.90 / 4.70–5.29 ms** (was 734 ms), good load after `rc 0` |
| ad3 | gmatch frame first-iteration: **20/20 quota, 4.21 / 4.17 ms/frame** (was 267 ms); segment variant load find/match/gsub/gmatch-first **`rc -4` each, 4.93–5.25 / 4.77–5.06 ms** |
| ad4 | scaled FITTING frame (total 2,318,594 of 5M): **20/20 exact, 0 quota errors, 19.89 / 19.71 ms/frame**; load (26,341,959 of 50M): **`rc 0` exact, 277.07–295.99 / 269.08–272.27 ms** |
| ad5 | multi-`%b` fidelity **10/10 exact, 0 errors** (sequential match/fail, multiple pairs, nested, capture backref, open==close sequential, segment+sequential, `min(nEff, Σ Bi)` cap, gmatch ×200 blocks, 9 pairs) |
| ac5/ac6 | fixtures unchanged: 5000 × `a(c^40)z` **5000/5000 exact, 4.84 / 4.41 ms**, 5000 × `(c^40)` pure `%b()` **5000/5000 exact, 4.17 / 4.02 ms**; ac6 fidelity **12/12 exact, 0 errors** |
| s, v6, w8, x7, z6, aa7, ab7 | **94/94**, **9/9**, **11/11**, **21/21**, **12/12**, **8/8**, **12/12** — 0 failed, 0 errors (both runs; no a–ac scenario broke) |
| rest a–ad | full suite asserted `all scenarios a-ad passed` in both clean runs, exit 0 both |

**Socket node** (`socket-node.mjs`, unmodified): exit 0,
`sandbox_ok 1, surface_ok 1`. **Wave-2 counter** (`proof-node.mjs`):
exit 0, counter **0→601/600**.

**Socket E2E** (arcade, `FORK_WEB_DIR` = this worktree, dist copies
the 1,214,337 B wasm / 73,316 B js measured above): PASS
exit 0, 2 runs — pingMs 796.1 / 795.9 (rttAvg 15.92 / 15.92 ms),
bwMs 147.9 / 160.3 (1.69 / 1.56 MiB/s), counters hostSent 478,
hostRecv 275912, guestSent 275912, guestRecv 478, hostEof 2,
errors 0, reconnect 16/15/15/16 exact in both runs.

**Honest scope notes**: (1) patterns without `%b` charge exactly
what FIX11 charged (`S` = 0, floors inert), and a single `%b`
item has `S = B`, so every FIX10/FIX11 single-item charge —
including ac1–ac6 — is unchanged; occurrences reuse the
per-pair width scans, so the estimator runs no new subject
scans and the scan charge is unchanged. (2) `S` is conservative
in the documented direction: it counts every `%b` item whether
or not an attempt reaches it and `Bi` is the pair's longest
span, so short actual spans still pay the pair maximum; the
`min(nEff, …)` cap is the disjointness bound itself (one
attempt's successful spans are disjoint, a failing scan walks
at most to the end — an uncapped `Σ Bi` in `wf` would reject
legitimate many-item patterns over small subjects, ad5's cap
check), and ad5/ac5/ac6 pin the passing side. The scaled
fitting pin ad4 is sized ~46%/~53% of each budget, like ac4,
so the real sequential-walk work keeps deadline margin under
machine load. (3) Executor: opencode's weekly usage limit was
already known to be exhausted, so the coordinator implemented
FIX12 directly (redistributed without an executor round, as
instructed) and ran every gate; no executor diff was audited
because none was produced.

## FIX13 measured gate run (2026-12-29, same machine/toolchain: nobara-pc, emcc 7.0.5, node v25.4.0)

This round covers the FIX13 re-review HOLD — repeated
backreference × capture-`%b` compare: the FIX10–FIX12 audit
priced ONE compare per reaching split/start, but a repeated
backreference compares per OCCURRENCE and `W` added only the
capture's mandatory minimum per occurrence.
`"(a%b())" .. ("%1" ×600) .. "z"` over (`a(c^664)`) ×1200
charged 4,614,725 total (literal `F × W` = 3,609,600 with
`W` = 1208 + 600×3; base 50,101 + analysis 154,624 + scan
800,400; starts floor `F × S/16` = 49,950 at `S` = 666)
fitting the frame budget while each start captured a
667-byte block and compared it up to 600 times (**152.7
ms/frame and gmatch first iteration**, measured pre-FIX13 on
this machine, probe before the fix; sequential k = 2 capture
96.1 ms at a fitting 3,465,750, nested `%2` 159.6 ms at
4,617,381, load-scaled 46,615,493 fitting the load budget
and burning **640 ms at load**). `W` now charges each
backreference to a capture containing `%b` (directly, nested,
or through an inner backreference) at the capture's
subject-bounded length `min(nEff, fixed parts + Σ Bi over
the %b items inside the capture)` per occurrence, not the
minimum (`Bi` exact per distinct pair, occurrences summed,
no new subject scans; >8 pairs / alloc failure price every
item at the fallback bound). Probe capture length 1 + 666 =
667, `W` = 401,408, literal 481,689,600, total 482,694,725,
rejected pre-delegation at both budgets.

**Build**: `source ~/emsdk/emsdk_env.sh && bash
mgba-splitscreen/web/build.sh` exit 0; wasm **1,215,131 B**
(+794 B over the FIX12 1,214,337), js 73,316 B (unchanged).

**Node quota proof** (`quota-proof-node.mjs`, scenarios a–ae,
2 clean runs, both exit 0; run 1 / run 2):

| Scenario | Measured |
| --- | --- |
| ae1 | frame HOLD shape rotate find/match/gsub: **20/20 quota, 2.41 / 2.49 ms/frame** (was 152.7 ms at a fitting 4,614,725 charge) |
| ae2 | load-scaled find/match/gsub/gmatch-first: **`rc -4` each, 3.46–3.54 / 3.66–4.33 ms** (was 640 ms), good load after `rc 0` |
| ae3 | gmatch frame first-iteration: **20/20 quota, 2.36 / 2.62 ms/frame** (was 152.7 ms); sequential k = 2 frame: **20/20 quota, 2.31 / 2.98 ms/frame** (was 96.1 ms); nested `%2` frame: **20/20 quota, 2.39 / 2.84 ms/frame** (was 159.6 ms) |
| ae4 | scaled FITTING frame (total 2,503,111 of 5M): **20/20 exact, 0 quota errors, 2.90 / 3.42 ms/frame**; load (24,952,734 of 50M): **`rc 0` exact, 25.15–27.51 / 26.24–29.32 ms** |
| ae5 | small-block fidelity **12/12 exact, 0 errors** (capture backref, gmatch ×200 blocks, sequential k = 2, nested `%2`, inner-backref propagation, multiple pairs, open==close, 9 pairs fallback + cap, fixed suffix, no-open, anchored huge span, gsub) |
| ac5/ac6/ad5 | fixtures unchanged: 5000 × `a(c^40)z` **5000/5000 exact, 4.60 / 9.89 ms**, 5000 × `(c^40)` pure `%b()` **5000/5000 exact, 4.07 / 6.07 ms**; ac6 **12/12**, ad5 **10/10** — 0 failed, 0 errors |
| s, v6, w8, x7, z6, aa7, ab7 | **94/94**, **9/9**, **11/11**, **21/21**, **12/12**, **8/8**, **12/12** — 0 failed, 0 errors (both runs; no a–ad scenario broke) |
| rest a–ae | full suite asserted `all scenarios a-ae passed` in both clean runs, exit 0 both |

**Socket node** (`socket-node.mjs`, unmodified): exit 0,
`sandbox_ok 1, surface_ok 1`. **Wave-2 counter**
(`proof-node.mjs`): exit 0, counter **0→601/600**.

**Socket E2E** (arcade, `FORK_WEB_DIR` = this worktree, dist
copies the 1,215,131 B wasm / 73,316 B js measured above):
PASS exit 0, 2 runs — pingMs 795.9 / 796.0 (rttAvg
15.92 / 15.92 ms), bwMs 144.2 / 144.0 (1.73 / 1.74 MiB/s),
counters hostSent 478, hostRecv 275912, guestSent 275912,
guestRecv 478, hostEof 2, errors 0, reconnect 16/15/15/16
exact in both runs.

**Honest scope notes**: (1) captures without `%b` charge
exactly what FIX12 charged (bounded maximum / variable
minimum), and patterns without a backreference keep
`W = plenEff`; occurrences reuse the per-pair width scans,
so the estimator runs no new subject scans and the scan
charge is unchanged. (2) The subject-bounded capture length
is conservative in the documented direction: `Bi` is the
pair's longest span in the subject, so a capture whose
actual span is shorter still pays the pair maximum per
backreference occurrence, and a quantified CHAR inside the
capture contributes only its minimum to the bound (its run
excess is priced by the segment partitions); the
`min(nEff, …)` cap is the capture-in-subject bound itself,
and ae5/ac5/ac6/ad5 pin the passing side (small repeated
blocks, anchored huge span, many-`%b` capture over a small
subject). Compare bytes are charged at the `W` item-step
rate /1, so the ae4 scaled fitting shapes run far inside
both deadlines — the pin is exactness (`Bi`, not `nEff`,
per occurrence), not calibration tightness. (3) Executor:
opencode's weekly usage limit was already known to be
exhausted, so the coordinator implemented FIX13 directly
(redistributed without an executor round, as instructed)
and ran every gate; no executor diff was audited because
none was produced.

## Third-party attribution (MIT)


The `coroutine.wrap` machinery in `src/script/engines/lua.c`
(`_luaQuotaAuxresume`, `_luaQuotaAuxwrap`, `_luaQuotaCoWrap`) is adapted from
Lua 5.4's `lcorolib.c` (`luaB_auxresume`, `luaB_auxwrap`, `cowrap`):

> Copyright (C) 1994-2024 Lua.org, PUC-Rio.
>
> Permission is hereby granted, free of charge, to any person obtaining a
> copy of this software and associated documentation files (the "Software"),
> to deal in the Software without restriction, including without limitation
> the rights to use, copy, modify, merge, publish, distribute, sublicense,
> and/or sell copies of the Software, and to permit persons to whom the
> Software is furnished to do so, subject to the following conditions: The
> above copyright notice and this permission notice shall be included in all
> copies or substantial portions of the Software.
>
> THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
> IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
> FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL
> THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
> LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
> FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
> IN THE SOFTWARE.

The full notice text ships in `build-lua/prefix/include/lua.h` and in the
source comment at the adapted functions.

## Residual limits (honest list)

- **CPU inside a single C function that neither allocates nor hits a
  checkpoint is still not interruptible mid-call.** The deadline is checked
  only at checkpoints — the count hook, allocator operations ≥ 64 KiB,
  heavy-C wrapper entry/exit, and invocation/batch entry. The known heavy-C
  entry points are now pre-charged, so the pathological pattern shapes the
  estimator recognizes are rejected **before** the matcher runs. But a
  single C call that neither allocates nor hits a checkpoint — a
  long-string `==` comparison in the VM, `emu` C methods, C metamethods, or
  a pattern shape the estimator underestimates — is not cut mid-call and
  can overshoot the deadline and the frame (for the pattern wrappers the
  overshoot ends at the delegated call's own exit: FIX4 forces the
  post-delegation clock read, so the trip and error surface there). After
  it returns, the sticky
  trip plus the batch aggregate fail-fast every subsequent callback of that
  frame. The batch deadline therefore does **not** bound a whole frame
  hard; it bounds the *sequence* of checkpointed operations.
- **The pattern charge is a conservative worst-case estimate**: legitimate
  calls whose actual match would be fast can be rejected (e.g. an
  unanchored quantifier pattern with a failing suffix over a long
  homogeneous run, a `string.format` width Lua would itself reject as a
  >2-digit conversion, or a plain find whose needle start byte is
  ubiquitous). Since FIX5 the worst case is wider in two places: the
  literal/plain charge scales with the FULL needle width
  (`F × #needle/16`), so a long needle that would actually match over a
  subject with many first-byte candidates can be rejected (the proof's
  w8 pins the passing side: a 5000-byte needle over a 5000-byte subject
  passes at 1.56M < 5M), and a `%f` frontier now charges the full
  partition term of the segment it closes even when the frontier's own
  set would succeed at many endpoints. **Since FIX6 the worst case is
  wider in four more places**: a long literal run behind a can-empty
  quantifier prefix is charged `F × W` (divisor 1 since FIX7,
  expanded width `W = #pattern +` the bounded (maximum) or mandatory
  (minimum, variable capture) capture length of every backreference
  item since FIX8/FIX9 — a repeated backreference widens each attempt
  beyond the pattern bytes; since FIX9 the dangerous-segment
  partitions term is also multiplied by `W`, so a segment pattern
  with a long suffix — or a suffix behind a frontier that fails
  before it is walked — can be rejected while the real match would
  be fast, the proof's aa4/aa5/aa7 pinning the fitting side)
  even when the one true
  match would compare cleanly; **since FIX10** a segment pattern
  whose `%b` span `B` is large is charged partitions × `max(W, B)`
  even when few partitions actually reach the `%b` item (no
  suffix-position tracking, as with `W`), and a pattern with more
  than 8 distinct `%b` pairs prices `B` at the conservative
  `nEff − firstOpenPos` bound instead of the exact span (the
  proof's ab5-fit/ab7 pin the exact-`B` passing side: small span
  with a long trailing subject, repeated gmatch blocks, 9 pairs
  over a small subject); **since FIX11** an unanchored `%b`
  pattern is charged the starts floor `F × B/16` even when few
  candidate starts actually reach the `%b` item (no
  reachability tracking beyond the gate count — many gate bytes
  plus one huge balanced span can reject a fast search; the
  proof's ac5/ac6 pin the passing side: repeated small blocks,
  anchored and single-start huge spans); **since FIX12** a
  many-`%b`-item pattern is charged the sequential width
  `S = min(nEff, Σ Bi)` in the starts floor, the segment
  product (both terms) and the balance floors even when an
  attempt reaches only some items or their actual spans are
  shorter than the pair maximum `Bi` (no reachability tracking,
  like `W`; the proof's ad5/ac5/ac6 pin the passing side:
  repeated small blocks, the `min(nEff, …)` cap over a small
  subject, anchored/single-start huge spans); **since FIX13**
  a repeated backreference to a `%b`-containing capture is
  charged the capture's subject-bounded length
  `min(nEff, fixed + Σ Bi inside the capture)` per occurrence
  in `W` even when few starts actually reach the backrefs or
  the captured span is shorter than the pair maximum `Bi`
  (no reachability tracking, like `W`; the proof's ae5 pins
  the passing side: small repeated blocks, the
  `min(nEff, …)` cap over a small subject, anchored huge
  span) (the proof's x7 pins the small/anchored
  passing sides; w8's 5000-byte PATTERN needle passes a load at
  `5000×5000` = 25M but the same call is now legitimately
  rejectable in a 5M frame); a pattern find/match/gsub/gmatch over a
  subject larger than 1 MiB is rejected outright (a documented Family
  Mode cap, like the 16384-byte pattern cap — plain find is exempt);
  a one-match-per-frame gmatch over a candidate-rich subject re-pays
  the full first-iteration charge (literal term included) in every
  invocation; and a pattern at the 16384-byte cap pays a 2,097,152-unit
  analysis charge, cutting loops of such calls at ~2 per frame.
  Plain find, anchored patterns
  and short runs are the cheap paths; scripts hitting a false rejection
  should restructure the pattern (anchor it, narrow the first item's
  class) or raise the quota. The
  estimator also analyzes at most 8 distinct dangerous-segment
  `(bitmap, count)` shapes per pattern (the shape cache; the 9th
  saturates — contrived patterns are rejected), caps the instance list
  at 1024 closings (beyond saturates), and prices sequential segments
  by the base-run-sum × per-instance partition-factor formula — a
  deliberate middle ground that keeps repeated-segment patterns cheap
  on short runs while multiplying genuinely dangerous ones.
- **The deadline is wall-clock approximate and device-dependent** (Emscripten
  `clock_gettime` over `performance.now`), and one C unit of work can
  overshoot it before the next checkpoint: the default-quota heavy-C probe
  measures 52–60 ms per contained frame against the 50 ms clamp, and a
  contained abusive load overshoots its 500 ms clamp the same way (one
  checkpoint unit, once per load). Since FIX3b the wrapper checkpoint
  reads the clock throttled, adding one bounded term to that overshoot:
  between two real reads at most **255 light wrapper calls or < 4096
  charged units** can pass an already-tripped deadline (e.g. a tight loop
  of uncharged wrapper calls past the deadline adds at most ~255 calls
  before the next read trips) — the count hook (10k instructions) and
  allocator (≥ 64 KiB) checkpoints are unchanged, so a loop that also
  executes VM work or allocates meets an unthrottled checkpoint as
  before. Since FIX4 this residual does NOT apply to the pattern
  wrappers' post-delegation checkpoint (find/match/gmatch/gsub and the
  gmatch iterator always read the clock there): an underestimated
  pattern call is caught at its own exit, so the worst residual for a
  delegated matcher is the call's own runtime past the deadline, not
  the throttle window.
- **Heavy one-shot init in a `"start"` handler is bounded like a frame
  callback** (the 5–50 ms deadline and the callback-batch aggregate): the
  load budget covers only the load's own chunk run, by design — `start`
  fires per attach epoch and joins a batch with the frame-recurrence
  budget. Scripts needing heavy one-shot init should do it in the load's
  top level, which is the path the load budget exists for (the residual:
  a script that insists on heavy `start` init will be cut there and must
  raise the quota or restructure).
- **C-runtime allocations are outside the memory cap.** `struct mScriptValue`,
  `mScriptString`, adapter tables and the like are malloc'd by the C runtime,
  not the Lua allocator; the cap covers Lua-side memory only (that is what
  stats 3/4/5 measure).
- **Instruction counting is approximate** (10k per hook firing plus
  bytes/16 work charges; `instr_last`/aggregate granularity is the hook
  interval, and the count can be a few units over the limit at trip time).
- **`string.rep` is charged twice** (result-size estimate in the wrapper +
  actual allocation in the allocator). Deliberate: the estimate covers the
  memset work and trips before the work starts; the allocator covers the
  allocation itself. Conservative in the safe direction.
- **The batch aggregate cuts legitimate many-callback frames.** 50 light
  callbacks are free (measured aggregate 0), but 50 *heavy* callbacks share
  one budget by design; hosts that need more per frame must raise the quota.
  Once the aggregate is spent, remaining callbacks of that frame are skipped
  (fail-fast quota error each) — dispatch is bucket order, not registration
  order, so a light callback can be starved by spinning siblings in the same
  frame; the core itself keeps advancing and the next frame starts fresh.
- **Quota errors re-raised through `xpcall` message handlers** propagate the
  *handler's* message (the marker may be transformed away); classification
  still uses the sticky flag, and `last_error_code` stays correct.
- **Wrapper argument-error messages name the function `'?'`** instead of
  `'rep'`/`'collectgarbage'`/`'find'`/`'match'`/`'gsub'`/`'format'`/`'sort'`/
  … (the original is called from a C wrapper); the error text and type are
  otherwise identical, and error messages that are plain literals (not
  `bad argument #n to …` forms, e.g. `"wrong number of arguments to
  'insert'"` or the malformed-pattern errors) keep their exact stock text.
- **`emu:runFrame()` recursion from a frame callback** fast-forwards the core
  (upstream `emu` API) and is now also bounded by the **batch aggregate and
  deadline** (the recursion joins the running batch): the wave-3 residual
  "bounded only by Lua's C-stack limit (~201 deep)" no longer applies to
  quota accounting — a recursion storm trips the aggregate like any other
  CPU hog. It is not a memory-isolation boundary; hosts that care should
  treat `emu` run/step methods as trusted-script surface.
- **Desktop builds with the `debug` library**: the original `pcall`/
  `coroutine` functions remain reachable from the registry via
  `debug.getregistry`, so the anti-bypass wrappers are a Family Mode
  guarantee (web bridge, where `debug` is nil'd), not a desktop security
  boundary.
- Not proven here: Safari/WebKit, a real ROM session, multiplayer/socket
  compat (future DataChannel-backed `socket`), and long-run GC behavior under
  sustained memory-quota pressure (the proof's 20-frame window shows the peak
  stays within the cap).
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
