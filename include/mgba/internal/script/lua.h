/* Copyright (c) 2013-2022 Jeffrey Pfau
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#ifndef M_SCRIPT_LUA_H
#define M_SCRIPT_LUA_H
#include <mgba/script/context.h>

CXX_GUARD_START

extern struct mScriptEngine2* const mSCRIPT_ENGINE_LUA;

/* Family Mode script quota.
 *
 * This fork (mgba-splitscreen) bounds every Lua engine context:
 *
 *  - Memory: a custom allocator is installed via lua_newstate(), so every
 *    Lua-side allocation (strings, tables, stacks, userdata; including the
 *    luaL_openlibs() baseline) is tracked. A configurable byte cap denies
 *    growth beyond it while keeping the old block valid (realloc contract).
 *    Allocations made by the C runtime outside the Lua allocator
 *    (struct mScriptValue, mScriptString, adapter tables) are NOT counted.
 *
 *  - CPU (VM): a LUA_MASKCOUNT hook (mSCRIPT_LUA_HOOK_INTERVAL instructions)
 *    approximates executed VM instructions. The budget is reset at every
 *    external (host-initiated) invocation and shared by nested invocations.
 *    When the budget is exhausted a sticky flag is set and a unique-marker
 *    error "MGS_QUOTA: instruction limit exceeded" is raised. The engine
 *    replaces pcall/xpcall/coroutine.resume/coroutine.wrap with C wrappers
 *    that re-raise a quota error instead of letting script code catch it
 *    and loop, and installs the same count hook on every new coroutine
 *    thread.
 *
 *  - CPU (C work): the count hook only fires between VM instructions, so a
 *    Lua loop driving heavy C library functions would never trip it. The
 *    allocator therefore charges ceil(bytes/16) "instructions" for every
 *    allocation/growth made inside an external invocation (invokeDepth>0)
 *    and denies the allocation (returning NULL; the realloc contract keeps
 *    the old block valid) when the charge exhausts the instruction budget.
 *    Denials surface as LUA_ERRMEM, which the engine re-labels as a
 *    quota-instructions error. Frees are never charged and never denied.
 *    Wrappers around the known heavy-C entry points additionally charge
 *    their work BEFORE delegating and check the wall-clock deadline:
 *    collectgarbage (live-heap-bytes/16 for 'collect'/'step'), string.rep
 *    (estimated result size/16), string.find/match/gmatch/gsub (a pattern
 *    charge model: base subject/16 + pattern/16, plus a backtracking term
 *    computed by parsing the pattern into items. Every time a run of
 *    quantified items that can all consume a byte is CLOSED by a failing
 *    suffix (a mandatory item or '+' that cannot consume it, %b, a
 *    backreference, a %f frontier — FIX5: the zero-width assertion fails
 *    at almost every partition endpoint, so a segment closed only by a
 *    frontier is dangerous exactly like one closed by a failing literal;
 *    a leading frontier like %f[%a]%a+ keeps its trailing segment
 *    linear — '$', or the end-of-pattern flush with a mandatory
 *    item still following), that closing registers one dangerous-segment
 *    INSTANCE — snapshots of one segment seen from several bytes dedup
 *    into one instance, sequential closings do NOT (a repeated (a*a*c)
 *    registers one instance per repetition). The term is the largest
 *    instance's run-sum — sum over every matching subject run R of
 *    binomial(R+E, E), E = the quantified-item count + 1 when every
 *    start is tried (unanchored find/match/gsub, always gmatch) + 1
 *    again for a backreference — multiplied by
 *    binomial(maxRun+count, count) for every other instance, so
 *    identical sequential segments multiply instead of deduplicating
 *    into one candidate; since FIX9 that partitions term is multiplied
 *    by the expanded attempt width W (partitions x width, not
 *    max(partitions, literal) — every partition walks up to W suffix
 *    item steps before failing: ^a*a*..a^500..b sized to fit the
 *    partition term burned 1025 ms/frame and 19.9 s at load, the
 *    frontier-closer variant 568 ms; the linear R/16 candidate term
 *    is not multiplied); since FIX10 the attempt width of that
 *    product is max(W, B), B the subject-derived balance-scan width
 *    — the longest span a %b matchbalance scan can walk in this
 *    subject, computed exactly per distinct %b pair (at most 8
 *    pairs scanned, charged like the other subject scans; more
 *    pairs fall back to the conservative subject-minus-first-open
 *    bound). W priced a %b item at its 4 pattern bytes while the
 *    scan walks the balanced content, invisible to the balance
 *    term's open/close runs: ^a*a*%b()z over a^450 '(' c^400000 ')'
 *    fit the frame budget and ran 119 ms/frame (count-3 segment
 *    484 ms, load-scaled 823 ms, gmatch first iteration 492 ms).
 *    The literal term stays F * W and a B/16 linear floor prices
 *    one bare balance scan after the product; the gmatch
 *    per-iteration term carries the same max(W, B) factor with a
 *    max(Rb, B)/16 balance floor. Since FIX11 a starts floor
 *    F * B/16 also applies whenever every start is tried and a %b
 *    item is reachable from a candidate start: FIX10 claimed the
 *    balance run term prices the start dimension, but with no
 *    segment and the gate byte breaking the open runs, a%b()z over
 *    ("a(" x1400) c^900000 (")" x1400) charged 1,947,910 total
 *    fitting both budgets while 1400 starts each rescanned a
 *    ~904,199-byte span (813 ms/frame, 818 ms at load, 812 ms
 *    gmatch first iteration, measured pre-FIX11); the floor charges
 *    1400 x 904,199/16 = 79,117,412 and rejects pre-delegation.
 *    Anchored patterns keep B/16 only; gmatch pays the floor in
 *    c1 (later iterations scan a suffix of the priced starts, so
 *    c2 keeps its one-scan floor); repeated small balanced blocks
 *    keep B at the block span and pass exactly. Since FIX12 every
 *    %b width dimension uses the SEQUENTIAL width
 *    S = min(subject, sum of Bi over %b items), Bi the exact span
 *    of the item's pair: FIX11's audit claimed disjoint sequential
 *    spans make one B per start the right dimension, but
 *    disjointness bounds their sum by the subject, not by B —
 *    "a" .. ("%b()a" x500) .. "z" over ("a(c^1045)") x1000 charged
 *    3,935,913 fitting the frame budget while each start walked
 *    up to 500 blocks (271 ms/frame, 267 ms gmatch first iteration
 *    pre-FIX12; load-scaled 41,744,569 fitting load, 734 ms). The
 *    starts floor is F * S/16, the segment product's attempt width
 *    max(W, S) in both the first and the gmatch per-iteration term,
 *    the bare floor S/16 and the per-iteration balance floor
 *    max(Rb, S)/16; S >= B with equality for one %b item, so
 *    single-item charges are unchanged, and occurrences reuse the
 *    per-pair scans (no new subject scans). Since FIX13 a
 *    backreference to a capture containing %b charges the
 *    capture's subject-bounded length min(subject, fixed parts +
 *    sum of Bi over the %b items inside the capture) per
 *    backreference occurrence in W, not its mandatory minimum:
 *    "(a%b())" .. ("%1" x600) .. "z" over ("a(c^664)") x1200
 *    charged 4,614,725 fitting the frame budget (W added the
 *    minimum 3 per %1; the starts floor priced one span) while
 *    each start compared a captured 667-byte block up to 600
 *    times, 152.7 ms/frame measured pre-FIX13; W = 1208 +
 *    600 x 667 = 401,408 now rejects pre-delegation. Nested
 *    captures and inner backreferences propagate the bound;
 *    captures without %b keep the FIX8/FIX9 charge. Subject
 *    scans are cached per distinct
 *    (bitmap, count) shape (at most 8; the 9th saturates) and the
 *    instance list is capped (1024; beyond saturates) — a conservative
 *    worst case, so some fast
 *    legitimate calls are rejected too. FIX5: every analysis path also
 *    charges #pattern*128 (FIX6 raised it from 64) for the estimator's
 *    own CPU (parse plus the O(items x 256) segment scan), pre-checked
 *    BEFORE the analysis runs
 *    so a budget that cannot pay for the estimator never burns it:
 *    the find/match/gsub pre-charge, gmatch creation (charged there,
 *    not deferred to the first iteration — creating iterators in a
 *    loop must pay), and the lazy first-armed-iteration of iterators
 *    created while no limit was armed; the segment scan's bitmap work
 *    is generation-tracked (an all-ones charset item performs no AND,
 *    an unchanged intersection performs no snapshot copy) with
 *    unchanged semantics, 64-bit-word-wise with a superset skip and
 *    per-parse %class bitset caching since FIX6. FIX6 adds four more
 *    pieces: (1) the literal-scan term applies to EVERY unanchored
 *    pattern, not just quantifier-free ones — a can-empty quantifier
 *    prefix (b*) plus a long literal run escaped the old qmax==0 gate
 *    while every start recursively compared the literal items (2.85 s
 *    per frame measured); the charge is F * W (FIX6 charged
 *    /4, which a shape scaled to the budget escaped at 120-177 ms
 *    per frame / 1469 ms at load; FIX7 charges /1 — ~1 recursive
 *    item step per unit, so a fitting charge buys ~28 ms in a frame
 *    and ~285 ms at load, inside both deadlines; FIX8 widens the
 *    width to W = #pattern + the bounded (maximum) capture length of
 *    every backreference item — a repeated backreference re-matches
 *    its whole capture at every start, expanding the per-attempt
 *    compare width beyond the pattern bytes, which the probe
 *    "("..a^295..")"..("%1"):rep(147).."b" over a^80000 exploited at
 *    1124 ms at load; FIX9 charges a VARIABLE capture's mandatory
 *    MINIMUM length instead of 0 ("(b*"..a^295..")".."(%1)":rep(147)
 *    .."b" fit the load budget at F*#pattern while every %1 compared
 *    the mandatory 295 bytes, 1128 ms at load; FIX13 above
 *    for a %b-containing capture); plain find keeps
 *    F*#needle/16, lmemfind being genuinely faster per compare)
 *    where F counts the subject bytes of the GATE
 *    item — the first mandatory CHAR item (quant 0 or '+') after
 *    skipping leading captures, %f frontiers and can-empty quantified
 *    CHAR items, which match empty and cannot gate candidate starts;
 *    a leading blocker (%b/backref/'$') or no gate item leaves F = the
 *    whole subject; anchored patterns keep the W/16 floor;
 *    (2) the effective subject of a pattern call is capped at 1 MiB
 *    — over the cap find/match/gsub, gmatch creation and a lazy gmatch
 *    iteration are rejected with the quota work error BEFORE any
 *    analysis/scan (plain find is exempt; an init offset that brings
 *    the subject under the cap passes); (3) every subject scan the
 *    analysis runs is charged extraScans * #subject / 2 (the scans
 *    beyond the one the base subject/16 charge covers), PRE-CHECKED
 *    inside the analyzer so a budget that cannot pay for the scans
 *    runs none at all, and paid where the analysis ran (find/match/
 *    gsub in their term, gmatch at creation, the lazy path at its
 *    first armed iteration); (4) gmatch's full first-iteration charge
 *    (dangerous term, literal term and — for lazily analyzed
 *    iterators — the scan charge) applies to the first iteration of
 *    EVERY external invocation: the iterator state table remembers
 *    the invocation serial in which it was last paid and a new
 *    external entry means a fresh budget, so a one-match-per-frame
 *    gmatch over a candidate-rich subject pays the full scan estimate
 *    every frame (conservative); later iterations of the same
 *    invocation pay the per-start term (iterators created while no
 *    limit is armed are analyzed lazily at their first iteration
 *    under an armed limit);
 *    patterns over 16384 bytes and subjects over 1 MiB are rejected
 *    while a limit is armed), string.format (format + string arguments +
 *    widest parsed width/precision, /16 — string args at /2 when the
 *    format has a valid %q conversion, FIX6: the per-byte escape walk),
 *    string.byte (range/4),
 *    string.pack/unpack/packsize (format + string arguments /16),
 *    table.sort (n*ceil(log2(n+1)) comparisons plus the memcmp prefix
 *    term from the max string element length over ALL elements — FIX6;
 *    userdata-with-__len tables keep no length term),
 *    table.move/insert/remove/unpack/concat
 *    (element/shift counts), utf8.len/codepoint/offset (subject/16),
 *    tonumber (string length/16) and rawequal (min string length/16).
 *    Charges are capped at ~2x the limit; with limit 0 they only count.
 *    Host-side setup (luaL_openlibs, the socket prelude, compile in
 *    lua_load, coerce of host values, lua_close) runs at invokeDepth 0
 *    and is never charged or denied.
 *
 *  - CPU (wall-clock deadline): every external invocation and every
 *    callback batch gets a deadline derived from the instruction limit:
 *    clamp(instructionLimit/100000, 5, 50) milliseconds (200k -> 5 ms,
 *    5M -> 50 ms; limit 0 disables the deadline) — EXCEPT a load's chunk
 *    run, which gets the one-shot load budget below. It is checked at the
 *    entry of every external invocation, in the count hook, in the heavy-C
 *    wrappers, and in the allocator on sizable operations (>= 64 KiB
 *    growth and big frees). A deadline trip sets the same sticky
 *    quota-exceeded flag as the instruction budget.
 *
 *    The heavy-C wrapper checkpoint reads the clock THROTTLED: between
 *    two real reads it only counts, and it reads when >= 256 wrapper
 *    checkpoints have accumulated since the last read OR >= 4096 charged
 *    units have advanced since it (a heavy pre-charged call crosses the
 *    instruction arm in its own post-check). The counters are pre-armed
 *    at every external invocation entry, so the first checkpoint of each
 *    invocation always reads. Residual overshoot: between two real reads
 *    at most 255 light wrapper calls or < 4096 charged units can pass an
 *    already-tripped deadline before the next read catches it — the count
 *    hook (10k instructions) and allocator (>= 64 KiB) checkpoints are
 *    unchanged and unthrottled — EXCEPT the pattern wrappers since
 *    FIX4: their POST-delegation checkpoint forces a real clock read
 *    (and restarts the window), because a single underestimated
 *    matcher call is exactly the shape the throttle cannot see (few
 *    calls, few charged units, so neither arm ever crosses) while the
 *    delegated call can burn hundreds of milliseconds inside one C
 *    call no other checkpoint reaches; pattern calls are rare and
 *    heavy enough that one read each is noise, and the u5 byte-verify
 *    loop never calls them. Measured rationale (wasm build, where
 *    clock_gettime crosses into JS/performance.now): the socket E2E's
 *    byte-wise verify loop — data:byte(i) twice per byte over 64 KiB,
 *    131k wrapper calls / 262k clock reads per frame, ~0.7M charged
 *    instructions — measured 52-55 ms per frame against the 50 ms
 *    deadline (32 ms with the quota disabled: ~20 ms of pure clock-read
 *    platform cost eating the user's budget), so a legitimate adapter
 *    frame timed out. No budget number changes: frame 5M/50 ms, load
 *    50M/500 ms, batch aggregate and memory are all intact; only the
 *    frequency of this one checkpoint's clock read is throttled.
 *
 *  - CPU (load chunk-run budget): the chunk run of a load (the engine's
 *    run() of the just-compiled chunk, mScriptContextLoadVF's second half)
 *    is a one-shot, host-initiated external invocation — not a recurring
 *    60 Hz frame callback — so it gets its own finite budget derived from
 *    the configured limit: an effective instruction limit of 10x the
 *    configured limit (saturating; the configured limit can be up to
 *    INT_MAX via the bridge while the engine counts in uint64_t) and a
 *    deadline of clamp(instructionLimit/10000, 50, 500) ms (default 5M ->
 *    50M instructions / 500 ms; 200k -> 50 ms; configured 0 = unlimited,
 *    both). Every charging mechanism (count hook, allocator charge,
 *    heavy-C wrappers and the pattern estimator's ~2x cap and remaining
 *    budget) enforces this EFFECTIVE limit for the per-invocation checks;
 *    batch-aggregate checks keep using the configured limit. Measured
 *    justification: a legitimate adapter-shaped script does heavy init in
 *    top-level code (tables, socket-shim setup with per-object closures —
 *    the socket proof's top level runs 4x2000 socket operations in ~71 ms
 *    / ~1.3M instructions, 26% of the 5M instruction budget but past the
 *    50 ms frame deadline). The load budget stays finite: an abusive
 *    top-level loop is still cut, once, at <= 500 ms (plus one C unit of
 *    overshoot) — not per frame. A load entered while another invocation
 *    is already running (invokeDepth > 0, e.g. a nested host-initiated
 *    load) gets NO new budget: it shares the outer invocation's, and a
 *    load inside an open callback batch is additionally bounded by the
 *    batch aggregate/deadline. Memory limits are unchanged in loads. The
 *    "start" handler stays callback-class (bounded like a frame callback,
 *    batch aggregate included): heavy one-shot init belongs in the load's
 *    top level, which is the path the load budget exists for. The derived
 *    load budget is observable via mScriptLuaStats (loadInstructionLimit /
 *    loadDeadlineMs; 0 = unlimited).
 *
 *  - Callback batch aggregate: all callbacks fired by one outermost
 *    mScriptContextTriggerCallback (a "frame", "start", "keysRead", ...
 *    event) share ONE aggregate instruction budget with the same total
 *    ceiling as the per-invocation limit, plus one deadline anchored at
 *    the start of the batch. The context layer marks batch boundaries
 *    with mScriptEngineLuaBeginCallbackBatch/EndCallbackBatch. Once the
 *    aggregate (or batch deadline) is exhausted, remaining callbacks of
 *    that batch fail fast without executing and record one quota error
 *    each; the next batch starts fresh. A nested trigger (e.g.
 *    emu:runFrame() inside a frame callback) joins the running batch.
 *    Invocations outside any batch (a load's chunk run) are bounded only
 *    by their own per-invocation budget (the load budget above); a load
 *    run with a batch open is bounded by the aggregate as well, which
 *    always uses the configured limit.
 *
 *  - Hook always installed: the count hook is armed on the main thread and
 *    on every coroutine thread regardless of the current limit, and
 *    mScriptEngineLuaSetQuota() never removes it — with limit 0 the hook
 *    and the allocator only count, they never trip. This closes the
 *    SetQuota(0) -> create coroutine -> re-enable bypass (coroutines born
 *    while the quota was disabled would otherwise run unhooked forever).
 *
 * Both limits are per engine context; 0 disables a limit. Defaults are
 * finite and generous (see the two macros below) so unmodified hosts get
 * containment; hosts can raise, lower, or remove them via
 * mScriptEngineLuaSetQuota().
 */

/* Approximate instructions counted per count-hook firing. The quota is
 * enforced with this granularity. */
#define mSCRIPT_LUA_HOOK_INTERVAL 10000

/* Engine defaults: finite and generous. 5M VM instructions per external
 * invocation is far beyond any reasonable per-frame script; 32 MiB of
 * Lua heap is orders of magnitude above the openlibs() baseline. */
#define mSCRIPT_LUA_DEFAULT_INSTRUCTION_LIMIT 5000000ULL
#define mSCRIPT_LUA_DEFAULT_MEMORY_LIMIT (32u * 1024u * 1024u)

/* Classification of the most recent error surfaced at an invocation or
 * load boundary. Quota errors carry the unique marker "MGS_QUOTA:". */
enum mScriptLuaError {
	mSCRIPT_LUA_ERROR_NONE = 0,
	mSCRIPT_LUA_ERROR_QUOTA_INSTRUCTIONS = 1,
	mSCRIPT_LUA_ERROR_QUOTA_MEMORY = 2,
	mSCRIPT_LUA_ERROR_MEMORY = 3,
	mSCRIPT_LUA_ERROR_RUNTIME = 4,
	mSCRIPT_LUA_ERROR_SYNTAX = 5,
	mSCRIPT_LUA_ERROR_OTHER = 6
};

struct mScriptLuaStats {
	uint64_t instructionLimit; /* 0 = unlimited */
	uint64_t instructionLast;  /* approx. instructions in the last completed external invocation */
	uint64_t aggregateInstructionLast; /* approx. instructions charged to the last completed callback batch */
	uint64_t loadInstructionLimit; /* derived chunk-run budget: 10x instructionLimit, saturating (0 = unlimited) */
	uint64_t loadDeadlineMs;       /* derived chunk-run deadline: clamp(instructionLimit/10000, 50, 500) ms (0 = unlimited) */
	size_t memoryLimit;        /* 0 = unlimited */
	size_t memoryUsed;         /* bytes currently held by Lua-side allocations */
	size_t memoryPeak;         /* high-water mark of memoryUsed */
	size_t memoryDenied;       /* allocations rejected by the memory limit */
	uint64_t errorCount;       /* errors surfaced at load/invocation boundaries */
	uint64_t quotaErrorCount;  /* external invocations/loads that ended in a quota error */
	uint64_t suppressedLogs;   /* consecutive identical error logs suppressed */
	int lastErrorCode;         /* enum mScriptLuaError of the last recorded error */
};

/* Configure the quota of a Lua engine context. Takes the mScriptEngineContext
 * obtained from the context's engine table (key "lua"); does not expose
 * lua_State. instructionLimit/memoryLimit 0 = unlimited. The count hook stays
 * installed either way (with limit 0 it only counts); already-running
 * coroutine threads keep their hook (the limit value is re-read every firing). */
void mScriptEngineLuaSetQuota(struct mScriptEngineContext* context, uint64_t instructionLimit, size_t memoryLimit);

/* Snapshot of quota and error statistics. */
void mScriptEngineLuaGetStats(struct mScriptEngineContext* context, struct mScriptLuaStats* stats);

/* Callback-batch accounting (the aggregate CPU cap). The context layer calls
 * Begin at the outermost mScriptContextTriggerCallback and End when it
 * completes; nested triggers join the running batch instead of starting a
 * new one. No-op for non-Lua engine contexts. */
void mScriptEngineLuaBeginCallbackBatch(struct mScriptEngineContext* context);
void mScriptEngineLuaEndCallbackBatch(struct mScriptEngineContext* context);

CXX_GUARD_END

#endif
