// Family Mode Lua quota + lifecycle proof. Runs against the wasm module and
// asserts every scenario of issue #27 (wave 3) plus the FIX2 re-review
// coverage: quota regression, instruction containment (incl. pcall/coroutine
// bypass attempts), memory containment, runtime-error survival, deferred-init
// lifecycle, restart semantics, pcall/coroutine pass-through fidelity, and
// the heavy-C containment + fidelity of the pre-charging wrapper family
// (pattern backtracking q, plain find r, wrapper fidelity s, other heavy C t),
// plus the FIX3 load chunk-run budget (u: a big legitimate one-shot load
// fits the load budget, an abusive top-level loop stays contained, and the
// per-frame budget is intact afterwards) and the FIX3b throttled wrapper
// clock checkpoint (u5: the socket E2E's byte-wise verify_bytes frame
// completes under the default quota instead of timing out on clock-read
// platform cost), plus the FIX4 repeated-segment instance model with the
// forced post-delegation pattern clock check (v: repeated sequential
// dangerous segments are charged per closing instance — the re-review probe
// ^(a*a*c)^5a*a*d over (a^12c)^5a^12b ran 544 ms/call uncharged because six
// identical segments deduplicated into one ~546-attempt term — at DEFAULT
// quota in frames, at load, through gmatch, across R/k variants, with
// legitimate repeated-segment patterns still passing), plus the FIX5
// re-review coverage (w: the %f frontier is a failing-suffix segment
// BLOCKER — ^a*a*%f[%z] over a^4000 b ran 155-194 ms/frame, unanchored
// 801 ms/call, load-time 1494 ms, all uncharged because the frontier was
// transparent to the estimator — contained in frames, at load, through
// gmatch incl. the lazy quota-0-created iterator, and across
// lazy/plus/class/set quantifier variants, while legitimate
// leading-frontier word patterns (%f[%a]%a+) stay linear and pass exactly;
// the literal/plain charge scales with the FULL needle width (F*plen/16,
// no min(plen,64) cap — a 10001-byte needle over a homogeneous 100000-byte
// subject ran 344-372 ms/call at zero charge), with long matching needles
// and long failing needles over few candidates still passing exactly; every
// analysis path pays a pre-checked plen*64 analysis charge so the
// estimator's own CPU (the rep(".*",8192) cap pattern cost ~31 ms/frame
// while being charged ~plen/16) cannot burn a budget it cannot pay for;
// and the estimator's bitmap scan is generation-tracked — all-ones
// charset items skip the 32-byte AND, unchanged intersections skip the
// peak-snapshot memcpy — same terms for every pattern), plus the FIX6
// re-review coverage (x: the literal scan is charged independently of
// the quantifier shape — a long literal run behind a can-empty
// quantifier prefix ("b*"..a^5000.."b" over a^100000) recursively
// compared ~5000 items at every start and ran 2.85 s/frame, 11.4 s at
// load, while the old qmax==0 literal gate never fired; the pattern
// literal term is F*W counted over the GATE
// item — the first mandatory CHAR item after skipping leading
// captures/frontiers/can-empty quantifiers, with a blocker or no gate
// meaning every start is a candidate (FIX8: W = plen + the bounded
// capture length of every backreference item, so a repeated
// backreference's expanded width is charged, not just the pattern
// bytes); gmatch amortizes the full
// first-iteration charge per INVOCATION through a serial in the
// context, so the match-then-failing-tail iterator shape trips up
// front in every later frame; the pattern subject is hard-capped at
// 1 MiB (plain find exempt), the estimator's subject scans are
// charged extraScans*nEff/2 and PRE-CHECKED inside the analyzer — a
// budget that cannot pay for them runs none at all, and gmatch
// creation pays them per creation; the analysis charge is plen*128
// with a 64-bit-word AND + superset skip and a per-parse %class
// bitset cache (the 16384-byte charset cap patterns measured the
// estimator at 67/60 ms per call at plen*64); table.sort charges the
// max string length over ALL elements (the 3-element sample was
// evadable with short strings at exactly the sampled indices); and
// string.format charges string arguments at /2 when the format has a
// valid %q conversion), plus the FIX7 calibration (y: FIX6 charged the
// literal term at F*plen/4, which contained the x1 probe but not a
// shape scaled TO the budget — F*plen just under 4x the budget charged
// just under the budget and burned F*plen recursive item steps,
// 120-177 ms per frame / 1469 ms at load against 50/500 ms deadlines;
// the divisor is now 1, ~1 item step per charged unit, so the most
// work a fitting charge can buy is ~28 ms in a frame and ~285 ms at
// load — scenario y pins exactly that scaled shape, b?/b-/(b*)
// variants, frame and load, find/match/gsub, with zero quota errors
// as the deadline proof; plain find keeps /16), plus the FIX8
// expanded-width charge (z: the literal term charges the EXPANDED
// per-attempt width W = plen + the bounded (maximum) capture length
// of every backreference item — the pattern bytes understated the
// per-attempt compare width, so (a^295)%1x147b over a^80000 charged
// F*plen = 47.4M, fitting the 50M load budget, while the matcher
// memcmp-compared up to 295 bytes per %1 at every start: 1124 ms at
// load against the 500 ms deadline; W = 592 + 147*295 = 43,957
// charges F*W = 3,516,560,000, contained in frames and at load
// across can-empty-prefix / class-set / nested / multiple-capture /
// variable / anchored variants — the nested and multiple-capture
// fixtures are DISCRIMINATING (a naive walk that prices a capture at
// its literal content, or counts only %1, would fit the budget) —
// with the scaled-to-budget fitting shapes pinned exact (frame
// 4,630,000 of 5M, load 45,840,000 of 50M, zero quota errors as the
// deadline proof) and legitimate backref patterns — nested captures,
// position-capture numbering, gmatch backrefs, stock's own
// invalid-capture-index error through the delegation — passing
// exactly in a frame callback), plus the FIX9 composition charges
// (aa: a VARIABLE capture's backreferences charge its mandatory
// MINIMUM length — (b*a^295)%1x147b over a^80000 fit the load budget
// at F*plen = 47.52M while every %1 compared the mandatory 295 bytes,
// 1128 ms at load — and the dangerous-segment partitions term is
// MULTIPLIED by the attempt width W, term = max(segmentTerm * W,
// F * W), instead of max'd with the literal term: ^a*a*a^500b sized
// so partitions fit the budget burned partitions x suffix steps,
// 1025 ms/frame and 19.9 s at load, the frontier-closer variant
// ^a*a*a^500%f[%z]b 568 ms; contained in frames and at load across
// quantifier/class/nested/inner-backref/unanchored/gmatch/frontier
// variants, scaled fitting shapes pinned exact on both charges, and
// legitimate variable-capture/segment/frontier shapes passing
// exactly), plus the FIX10 balance-scan width (ab: the FIX9 product
// priced a %b item at its 4 pattern bytes while matchbalance walks
// the balanced CONTENT, invisible to the balance term's open/close
// runs — ^a*a*%b()z over a^450 '(' c^400000 ')' fit the frame
// budget at 3,669,336 and ran 119 ms/frame, count-3 segment
// 484 ms, load-scaled 823 ms, gmatch first iteration 492 ms; the
// product's attempt width is now max(W, balanceScanWidth), B the
// subject-derived longest %b scan span, exact per distinct pair
// (<= 8 pairs, charged scans; more pairs fall back to
// nEff - firstOpenPos), the literal term staying F * W and a B/16
// linear floor applying after the product; the gmatch
// per-iteration term carries the same factor with a max(Rb, B)/16
// balance floor, and a capture-%b backreference's compare is
// bounded by B beyond its mandatory minimum; contained in frames
// and at load across count-3/gmatch/backref variants, scaled
// fitting shapes pinned exact on both budgets, and legitimate
// segment+%b shapes — small span with long trailing subject,
// repeated gmatch blocks, capture-%b backrefs, open==close,
// multiple and >8 pairs — passing exactly), plus the FIX11 starts x
// balance-scan floor (ac: FIX10 claimed the balance run term prices
// the candidate-start dimension, but with NO segment and the gate
// byte breaking the open runs, a%b()z over ("a(" x1400) c^900000
// (")" x1400) charged 1,947,910 total fitting both budgets while
// 1400 starts each rescanned a ~904,199-byte span — 813 ms/frame,
// 818 ms at load, 812 ms gmatch first iteration; whenever every
// start is tried and a %b item is reachable from a candidate start
// a floor F * B/16 now applies after the product/literal max, F
// the literal term's candidate-start count (gate count, or nEff
// with a blocker/no gate), anchored patterns keeping B/16 only,
// gmatch paying the floor in c1 with c2's one-scan floor unchanged
// (later iterations scan a suffix of the priced starts); contained
// in frames and at load across find/match/gsub/gmatch and the
// blocker-gate variant, scaled fitting shapes pinned exact on both
// budgets, and small-block/anchored/single-start fidelity exact),
// plus the FIX12 sequential-%b width (ad: FIX11's audit claimed
// disjoint sequential spans make one B per start the right
// dimension, but disjointness bounds their SUM by the subject, not
// by B — "a" .. ("%b()a" x500) .. "z" over ("a(c^1045)") x1000
// charged 3,935,913 fitting the frame budget while each start
// walked up to 500 sequential blocks, 271 ms/frame and 267 ms
// gmatch first iteration; load-scaled 128-byte blocks x8000 with
// 1000 items charged 41,744,569 fitting load, 734 ms. Every %b
// width dimension now uses S = min(nEff, sum of Bi over %b items),
// Bi the exact span of the item's pair, occurrences summed with
// distinct pairs scanned once: starts floor F * S/16, segment
// product wf = max(W, S) in firstTerm AND itTerm, bare floor S/16,
// per-iteration balance floor max(Rb, S)/16; contained in frames,
// at load and through gmatch incl. a segment variant, scaled
// fitting shapes pinned exact on both budgets, and multi-%b
// fidelity exact incl. the min(nEff, ...) cap passing side),
// plus the FIX13 repeated-backref capture-%b width (ae: the
// FIX10-FIX12 audit priced ONE compare per reaching split/start,
// but a repeated backreference compares per OCCURRENCE and W
// added only the capture minimum per occurrence —
// "(a%b())" .. ("%1" x600) .. "z" over ("a(c^664)") x1200
// charged 4,614,725 fitting the frame budget and burned
// 152.7 ms/frame, gmatch first iteration the same, sequential
// k = 2 capture 96.1 ms, load-scaled 46,615,493 fitting load
// and 640 ms; W now charges each backreference to a capture
// containing %b — directly, nested, or through an inner
// backreference — at the capture's subject-bounded length
// min(nEff, fixed parts + sum of Bi over the %b items inside
// the capture) per occurrence, Bi exact per distinct pair with
// no new scans; contained in frames, at load and through
// gmatch incl. sequential/nested variants, scaled fitting
// shapes pinned exact on both budgets, and small-block
// fidelity exact incl. the min(nEff, ...) cap passing side).
// Synthetic scripts only, no ROM.
//
// Any failed assertion throws; the runner reports the error and exits nonzero.

const INT_MIN = -2147483648;

// Mirrors the MGS_STAT_* selectors in mgba_splitscreen_web.c.
const STAT = {
  INSTR_LIMIT: 0,
  INSTR_LAST: 1,
  MEM_LIMIT: 2,
  MEM_USED: 3,
  MEM_PEAK: 4,
  MEM_DENIED: 5,
  ERROR_COUNT: 6,
  QUOTA_ERROR_COUNT: 7,
  LAST_ERROR_CODE: 8,
  SUPPRESSED_LOGS: 9,
  AGGREGATE_INSTR_LAST: 10,
  LOAD_INSTR_LIMIT: 11,
  LOAD_DEADLINE_MS: 12,
};

// Mirrors enum mScriptLuaError (include/mgba/internal/script/lua.h).
const ERR = {
  NONE: 0,
  QUOTA_INSTR: 1,
  QUOTA_MEM: 2,
  MEM: 3,
  RUNTIME: 4,
  SYNTAX: 5,
};

const FAMILY = { INSTR: 5000000, MEM: 16 * 1024 * 1024 };
const SPIN_INSTR = 200000; // small per-invocation budget for containment scenarios
const MEM_CAP = 1024 * 1024; // 1 MiB Lua memory cap for the allocation scenario

function expect(condition, message, details) {
  if (!condition) {
    throw new Error(`assertion failed: ${message}` + (details ? ` (${JSON.stringify(details)})` : ''));
  }
}

export async function runQuotaProof(Module, syntheticSource) {
  if (typeof syntheticSource !== 'string' || !syntheticSource.length) {
    throw new Error('Synthetic Lua source is required');
  }
  const call = (name, returnType, argTypes = [], args = []) =>
    Module.ccall(name, returnType, argTypes, args);
  const loadBuffer = (name, text) => {
    const bytes = new TextEncoder().encode(text);
    const ptr = Module._malloc(bytes.length);
    if (!ptr) throw new Error(`malloc failed for ${name}`);
    try {
      Module.HEAPU8.set(bytes, ptr);
      return call(name, 'number', ['number', 'number'], [ptr, bytes.length]);
    } finally {
      Module._free(ptr);
    }
  };
  const load = (text) => loadBuffer('mgs_script_load', text);
  const restart = (text) => loadBuffer('mgs_script_restart', text);
  const readGlobal = (name) => {
    const bytes = new TextEncoder().encode(name);
    const ptr = Module._malloc(bytes.length);
    if (!ptr) throw new Error('malloc failed for global name');
    try {
      Module.HEAPU8.set(bytes, ptr);
      return call('mgs_script_get_global_int', 'number',
        ['number', 'number'], [ptr, bytes.length]);
    } finally {
      Module._free(ptr);
    }
  };
  const setQuota = (instr, mem) =>
    call('mgs_script_set_quota', 'number', ['number', 'number'], [instr, mem]);
  const stat = (which) => call('mgs_script_quota_stat', 'number', ['number'], [which]);
  const copyLastError = () => {
    const cap = 512;
    const ptr = Module._malloc(cap);
    if (!ptr) throw new Error('malloc failed for error buffer');
    try {
      const bytes = call('mgs_script_copy_last_error', 'number', ['number', 'number'], [ptr, cap]);
      let end = ptr;
      while (end < ptr + cap && Module.HEAPU8[end] !== 0) ++end;
      const text = new TextDecoder().decode(Module.HEAPU8.subarray(ptr, end));
      return { bytes, text };
    } finally {
      Module._free(ptr);
    }
  };
  const detach = () => call('mgs_script_detach_core', 'number');
  const attach = () => call('mgs_script_attach_core', 'number');
  const fireStart = () => call('mgs_script_fire_start', 'number');
  const runFrames = (n) => {
    const start = performance.now();
    for (let i = 0; i < n; i++) call('mgs_run_frame', null);
    return performance.now() - start;
  };
  // Restart to a fresh context (drops old callbacks/globals) and then tighten
  // the quota. mgs_script_restart re-applies Family Mode defaults, so the
  // small budgets must be set after it returns.
  const restartWith = (text, quota) => {
    const rc = restart(text);
    expect(rc === 0, 'restart should load the script', { rc });
    if (quota) {
      expect(setQuota(quota.instr, quota.mem) === 0, 'set_quota should succeed');
    }
  };

  // Watchdog: containment failures would hang the frame loop forever.
  let watchdog;
  if (typeof process !== 'undefined' && process.exit) {
    watchdog = setTimeout(() => {
      console.error('WATCHDOG: quota proof did not finish in 120 s');
      process.exit(3);
    }, 120000);
    watchdog.unref?.();
  }

  call('mgs_init', null, ['number'], [1]);
  const result = {
    method: 'headless wasm module driven via ccall; wall times via performance.now(); '
      + 'instruction counts are count-hook approximations (10k instr per firing); '
      + 'memory stats count Lua-allocator bytes only',
    defaults: {},
    scenarios: {},
  };
  try {
    // ---- defaults + baseline (fresh context, nothing loaded yet) ----
    const init = call('mgs_script_init', 'number');
    expect(init === 0, 'mgs_script_init should succeed', { init });
    result.defaults = {
      instrLimit: stat(STAT.INSTR_LIMIT),
      memLimit: stat(STAT.MEM_LIMIT),
      baselineMemUsed: stat(STAT.MEM_USED),
    };
    expect(result.defaults.instrLimit === FAMILY.INSTR,
      'Family Mode instruction default should be 5M', result.defaults);
    expect(result.defaults.memLimit === FAMILY.MEM,
      'Family Mode memory default should be 16 MiB', result.defaults);

    // ---- a. regression: synthetic counter under default quota ----
    {
      const loadRc = load(syntheticSource);
      expect(loadRc === 0, 'scenario a: synthetic.lua should load', { loadRc });
      const sandboxOk = readGlobal('sandbox_ok');
      const libsOk = readGlobal('libs_ok');
      const initial = readGlobal('frame_counter');
      expect(sandboxOk === 1 && libsOk === 1 && initial === 0,
        'scenario a: sandbox/libs checks should pass',
        { sandboxOk, libsOk, initial });
      const ms = runFrames(600);
      const counter = readGlobal('frame_counter');
      expect(counter - initial >= 600,
        'scenario a: counter should advance at least 600/600 frames',
        { initial, counter });
      const errors = stat(STAT.ERROR_COUNT);
      expect(errors === 0, 'scenario a: no errors should be recorded under default quota', { errors });
      result.scenarios.a_regression = {
        sandboxOk, libsOk, initialCounter: initial, finalCounter: counter,
        framesRun: 600, ms, msPerFrame: ms / 600, errorCount: errors,
      };
    }

    // ---- b. infinite loop in a frame callback, small instruction quota ----
    {
      // Phase 1: only the spinning callback exists, so instructionLast is
      // deterministic (the last completed external invocation is the spin).
      restartWith([
        'callbacks:add("frame", function()',
        '  local i = 0',
        '  while true do i = i + 1 end',
        'end)',
      ].join('\n'), { instr: SPIN_INSTR, mem: FAMILY.MEM });
      const ms3 = runFrames(3);
      const instrLast = stat(STAT.INSTR_LAST);
      expect(instrLast >= SPIN_INSTR && instrLast <= SPIN_INSTR + 20000,
        'scenario b: spin should be cut at the instruction quota (± one hook interval)',
        { instrLast, limit: SPIN_INSTR });
      const code = stat(STAT.LAST_ERROR_CODE);
      expect(code === ERR.QUOTA_INSTR, 'scenario b: error code should be quota-instructions', { code });
      const msg = copyLastError();
      expect(msg.text.includes('MGS_QUOTA') && msg.text.includes('instruction'),
        'scenario b: message should carry the MGS_QUOTA instruction marker', msg);

      // Phase 2: fresh context with a host frame counter registered FIRST,
      // then the spin. New aggregate semantics (LUA_BRIDGE.md): the callbacks
      // of one frame share a single instruction budget, and callbacks that
      // come after it is exhausted are skipped for that frame — so the host
      // witness must run before the budget is spent. With two handlers the
      // dispatch order is the registration order.
      restartWith([
        'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
        'callbacks:add("frame", function()',
        '  local i = 0',
        '  while true do i = i + 1 end',
        'end)',
      ].join('\n'), { instr: SPIN_INSTR, mem: FAMILY.MEM });
      const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
      const ms30 = runFrames(30);
      const hostFrames = readGlobal('host_frames');
      const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore;
      expect(hostFrames >= 30, 'scenario b: frames should keep advancing after the quota error',
        { hostFrames });
      expect(quotaErrors >= 30, 'scenario b: every frame should record a quota error',
        { quotaErrors });
      expect(ms30 < 5000, 'scenario b: 30 contained spins should take seconds, not minutes', { ms30 });
      result.scenarios.b_instr_quota = {
        spinLimit: SPIN_INSTR, instrLast, quotaErrors, hostFrames,
        ms3, ms30, lastErrorCode: code, lastErrorMsg: msg.text,
      };
    }

    // ---- c. pcall bypass: while true do pcall(spin) end ----
    {
      // Load-time variant: the chunk body itself is the bypass loop. The
      // load/run must fail fast instead of hanging.
      const t0 = performance.now();
      const rc = restart('while true do pcall(function() while true do end end) end');
      const loadMs = performance.now() - t0;
      expect(rc === -4, 'scenario c: pcall-bypass chunk should fail to load (contained)', { rc });
      expect(loadMs < 5000, 'scenario c: contained load-time loop should return quickly', { loadMs });
      const code = stat(STAT.LAST_ERROR_CODE);
      expect(code === ERR.QUOTA_INSTR, 'scenario c: load failure should be quota-instructions', { code });
      const msg = copyLastError();
      expect(msg.text.includes('MGS_QUOTA'), 'scenario c: message should carry the marker', msg);

      // Frame-callback variant: pcall keeps "catching" the quota error; the
      // wrappers must re-raise it so the loop dies each frame.
      restartWith([
        'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
        'callbacks:add("frame", function()',
        '  while true do pcall(function() while true do end end) end',
        'end)',
      ].join('\n'), { instr: SPIN_INSTR, mem: FAMILY.MEM });
      const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
      const ms20 = runFrames(20);
      const hostFrames = readGlobal('host_frames');
      const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore;
      expect(hostFrames >= 20, 'scenario c: frames should keep advancing', { hostFrames });
      expect(quotaErrors >= 20, 'scenario c: each frame should end in a quota error', { quotaErrors });
      expect(ms20 < 5000, 'scenario c: 20 contained bypass frames should be fast', { ms20 });
      result.scenarios.c_pcall_bypass = {
        loadTimeRc: rc, loadMs, frameHostFrames: hostFrames,
        frameQuotaErrors: quotaErrors, frameMs: ms20, lastErrorMsg: msg.text,
      };
    }

    // ---- d. coroutine bypass: loop inside resume/wrap ----
    {
      restartWith([
        'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
        'callbacks:add("frame", function()',
        '  local co = coroutine.create(function() local i = 0 while true do i = i + 1 end end)',
        '  while true do coroutine.resume(co) end',
        'end)',
        'callbacks:add("frame", function()',
        '  local gen = coroutine.wrap(function() local i = 0 while true do i = i + 1 end end)',
        '  while true do pcall(gen) end',
        'end)',
      ].join('\n'), { instr: SPIN_INSTR, mem: FAMILY.MEM });
      const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
      const ms20 = runFrames(20);
      const hostFrames = readGlobal('host_frames');
      const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore;
      expect(hostFrames >= 20, 'scenario d: frames should keep advancing', { hostFrames });
      expect(quotaErrors >= 40,
        'scenario d: both the resume-loop and wrap-loop callbacks should be cut each frame',
        { quotaErrors });
      expect(ms20 < 5000, 'scenario d: contained coroutine loops should be fast', { ms20 });
      const code = stat(STAT.LAST_ERROR_CODE);
      expect(code === ERR.QUOTA_INSTR, 'scenario d: last error should be quota-instructions', { code });
      result.scenarios.d_coroutine_bypass = {
        hostFrames, quotaErrors, ms20, lastErrorCode: code,
      };
    }

    // ---- e. excessive allocation under a small memory cap ----
    {
      restartWith([
        'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
        'callbacks:add("frame", function()',
        '  local t = {}',
        '  local i = 0',
        '  while true do',
        '    i = i + 1',
        '    t[i] = string.rep("x", 64)',
        '  end',
        'end)',
      ].join('\n'), { instr: FAMILY.INSTR, mem: MEM_CAP });
      const memUsedBefore = stat(STAT.MEM_USED);
      expect(memUsedBefore < MEM_CAP,
        'scenario e: baseline Lua memory must be below the 1 MiB cap (see defaults.baselineMemUsed)',
        { memUsedBefore, MEM_CAP });
      const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
      const ms20 = runFrames(20);
      const hostFrames = readGlobal('host_frames');
      const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore;
      const memPeak = stat(STAT.MEM_PEAK);
      const memDenied = stat(STAT.MEM_DENIED);
      const code = stat(STAT.LAST_ERROR_CODE);
      const msg = copyLastError();
      expect(hostFrames >= 20, 'scenario e: frames should keep advancing', { hostFrames });
      expect(quotaErrors >= 20, 'scenario e: each frame should end in a memory-quota error', { quotaErrors });
      expect(code === ERR.QUOTA_MEM, 'scenario e: error code should be quota-memory', { code });
      expect(msg.text.includes('MGS_QUOTA') && msg.text.includes('memory'),
        'scenario e: message should carry the MGS_QUOTA memory marker', msg);
      expect(memPeak <= MEM_CAP, 'scenario e: Lua memory peak must stay within the cap', { memPeak, MEM_CAP });
      expect(memDenied > 0, 'scenario e: allocations should have been denied', { memDenied });
      expect(ms20 < 5000, 'scenario e: contained allocation loops should be fast', { ms20 });
      result.scenarios.e_mem_quota = {
        cap: MEM_CAP, memUsedBefore, memPeak, memDenied, quotaErrors,
        hostFrames, ms20, lastErrorCode: code, lastErrorMsg: msg.text,
      };
    }

    // ---- f. runtime error in a callback: no crash, counting, dedup log ----
    {
      restartWith([
        'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
        'callbacks:add("frame", function() error("boom") end)',
      ].join('\n'));
      const errorBefore = stat(STAT.ERROR_COUNT);
      const ms20 = runFrames(20);
      const hostFrames = readGlobal('host_frames');
      const errorCount = stat(STAT.ERROR_COUNT) - errorBefore;
      const suppressed = stat(STAT.SUPPRESSED_LOGS);
      const code = stat(STAT.LAST_ERROR_CODE);
      const msg = copyLastError();
      expect(hostFrames >= 20, 'scenario f: frames should keep advancing', { hostFrames });
      expect(errorCount >= 20,
        'scenario f: every failing callback should be counted (suppression is log-only)', { errorCount });
      expect(suppressed >= 19,
        'scenario f: 20 identical consecutive errors should leave >=19 suppressed logs', { suppressed });
      expect(code === ERR.RUNTIME, 'scenario f: error code should be runtime', { code });
      expect(msg.text.includes('boom'), 'scenario f: message should contain the script error', msg);
      result.scenarios.f_runtime_error = {
        hostFrames, errorCount, suppressedLogs: suppressed, ms20,
        lastErrorCode: code, lastErrorMsg: msg.text,
      };
    }

    // ---- g. deferred-init: detach -> load -> attach fires "start" ----
    {
      const restartRc = restart('placeholder = 1');
      expect(restartRc === 0, 'scenario g: restart with placeholder should succeed', { restartRc });
      expect(detach() === 0, 'scenario g: detach should succeed');
      const loadRc = load([
        'started = 0',
        'frame_count = 0',
        'emu_seen = (emu ~= nil) and 1 or 0',
        'if emu then',
        '  started = 1',
        'else',
        '  callbacks:add("start", function() started = 1 end)',
        'end',
        'callbacks:add("frame", function() frame_count = frame_count + 1 end)',
      ].join('\n'));
      expect(loadRc === 0, 'scenario g: deferred script should load while detached', { loadRc });
      const startedBefore = readGlobal('started');
      const emuSeen = readGlobal('emu_seen');
      expect(startedBefore === 0 && emuSeen === 0,
        'scenario g: while detached the script should see emu=nil and not start',
        { startedBefore, emuSeen });
      const msDetached = runFrames(30);
      const frameCountBefore = readGlobal('frame_count');
      expect(frameCountBefore === 0,
        'scenario g: no frame callbacks should fire while detached', { frameCountBefore });
      expect(readGlobal('started') === 0, 'scenario g: start should not have fired yet');
      expect(attach() === 0, 'scenario g: attach should succeed');
      const startedAfter = readGlobal('started');
      expect(startedAfter === 1, 'scenario g: attach should fire start exactly once', { startedAfter });
      const msAttached = runFrames(30);
      const frameCountAfter = readGlobal('frame_count');
      expect(frameCountAfter >= 30,
        'scenario g: frame callbacks should fire after attach', { frameCountAfter });
      result.scenarios.g_deferred_init = {
        startedBefore, emuSeenWhileDetached: emuSeen, frameCountBefore,
        startedAfter, frameCountAfter, msDetached, msAttached,
      };
    }

    // ---- h. restart: fresh context, invalid script, recovery ----
    {
      expect(load('old_marker = 4242') === 0, 'scenario h: marker script should load');
      expect(readGlobal('old_marker') === 4242, 'scenario h: marker should be readable');
      const counterScript = [
        'frame_counter = 0',
        'callbacks:add("frame", function() frame_counter = frame_counter + 1 end)',
      ].join('\n');
      const rc1 = restart(counterScript);
      expect(rc1 === 0, 'scenario h: restart with counter script should succeed', { rc1 });
      expect(readGlobal('old_marker') === INT_MIN,
        'scenario h: old globals must be gone after restart');
      expect(readGlobal('frame_counter') === 0,
        'scenario h: counter should restart from zero');
      runFrames(10);
      const counter1 = readGlobal('frame_counter');
      expect(counter1 >= 10, 'scenario h: restarted counter should count frames', { counter1 });

      const rc2 = restart('this is !!! not ( valid lua');
      expect(rc2 === -4, 'scenario h: restart with invalid script should fail the load', { rc2 });
      expect(readGlobal('frame_counter') === INT_MIN,
        'scenario h: failed restart must leave a clean context (no old callbacks/globals)');
      expect(readGlobal('old_marker') === INT_MIN, 'scenario h: marker still gone');
      const code = stat(STAT.LAST_ERROR_CODE);
      const msg = copyLastError();
      expect(code === ERR.SYNTAX, 'scenario h: invalid script should record a syntax error', { code });
      expect(msg.text.length > 0, 'scenario h: syntax error message should be available', msg);
      runFrames(10);
      expect(readGlobal('frame_counter') === INT_MIN,
        'scenario h: no callbacks should survive a failed restart');

      const rc3 = restart(counterScript);
      expect(rc3 === 0, 'scenario h: a valid restart after a failed one should succeed', { rc3 });
      runFrames(10);
      const counter3 = readGlobal('frame_counter');
      expect(counter3 >= 10, 'scenario h: recovered context should count frames again', { counter3 });
      result.scenarios.h_restart = {
        markerGone: true, counterAfterFirstRestart: counter1,
        invalidRestartRc: rc2, lastErrorCodeAfterInvalid: code,
        lastErrorMsgAfterInvalid: msg.text,
        cleanAfterInvalid: true, validRestartRc: rc3, counterAfterRecovery: counter3,
      };
    }

    // ---- i. pcall/coroutine semantics preserved (pass-through fidelity) ----
    {
      const rc = restart([
        'pcall_ok = 0',
        'co_ok = 0',
        'local ok1, r1 = pcall(function(a, b) return a + b end, 1, 2)',
        'if ok1 and r1 == 3 then pcall_ok = pcall_ok + 1 end',
        'local ok2, e2 = pcall(function() error("x") end)',
        'if not ok2 and string.find(tostring(e2), "x", 1, true) then pcall_ok = pcall_ok + 1 end',
        'local ok3, r3 = xpcall(function() return "v" end, function(m) return "h:" .. m end)',
        'if ok3 and r3 == "v" then pcall_ok = pcall_ok + 1 end',
        'local ok4, r4 = xpcall(function() error("e2") end, function(m) return "h" end)',
        'if not ok4 and r4 == "h" then pcall_ok = pcall_ok + 1 end',
        'local co = coroutine.create(function(a) coroutine.yield(a + 1) return "done" end)',
        'local ok5, v1 = coroutine.resume(co, 5)',
        'if ok5 and v1 == 6 then co_ok = co_ok + 1 end',
        'local ok6, v2 = coroutine.resume(co)',
        'if ok6 and v2 == "done" then co_ok = co_ok + 1 end',
        'local ok7, e7 = coroutine.resume(co)',
        'if not ok7 and type(e7) == "string" then co_ok = co_ok + 1 end',
        'local gen = coroutine.wrap(function() coroutine.yield(1) coroutine.yield(2) return 3 end)',
        'wrap_ok = (gen() == 1 and gen() == 2 and gen() == 3) and 1 or 0',
        'local ok8, e8 = pcall(coroutine.wrap(function() error("wboom") end))',
        'if not ok8 and string.find(tostring(e8), "wboom", 1, true) then co_ok = co_ok + 1 end',
        'local co2 = coroutine.create(function() coroutine.yield() end)',
        'coroutine.resume(co2)',
        'local co3 = coroutine.create(function() end)',
        'status_ok = (coroutine.status(co2) == "suspended" and coroutine.status(co) == "dead" and coroutine.status(co3) == "suspended") and 1 or 0',
        'semantics_ok = (pcall_ok == 4 and co_ok == 4 and wrap_ok == 1 and status_ok == 1) and 1 or 0',
      ].join('\n'));
      expect(rc === 0, 'scenario i: semantics script should load', { rc });
      const pcallOk = readGlobal('pcall_ok');
      const coOk = readGlobal('co_ok');
      const wrapOk = readGlobal('wrap_ok');
      const statusOk = readGlobal('status_ok');
      const semanticsOk = readGlobal('semantics_ok');
      expect(semanticsOk === 1,
        'scenario i: pcall/xpcall/coroutine semantics must be preserved',
        { pcallOk, coOk, wrapOk, statusOk });
      const errors = stat(STAT.ERROR_COUNT);
      const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT);
      const code = stat(STAT.LAST_ERROR_CODE);
      expect(errors === 0 && quotaErrors === 0 && code === ERR.NONE,
        'scenario i: a healthy script must not trip any quota or error',
        { errors, quotaErrors, code });
      // Load while attached fires "start" once (the handler registered by
      // that same load's chunk run receives it); the explicit fire adds
      // exactly one more run.
      expect(load('callbacks:add("start", function() fired = (fired or 0) + 1 end)') === 0,
        'scenario i: start-handler script should load');
      const firedAfterLoad = readGlobal('fired');
      expect(firedAfterLoad === 1,
        'scenario i: load while attached should fire start exactly once', { firedAfterLoad });
      expect(fireStart() === 0, 'scenario i: fire_start should succeed');
      const firedAfterExplicit = readGlobal('fired');
      expect(firedAfterExplicit === 2,
        'scenario i: explicit fire_start should run the handler once more', { firedAfterExplicit });
      result.scenarios.i_semantics = {
        pcallOk, coOk, wrapOk, statusOk, semanticsOk,
        errorCount: errors, quotaErrorCount: quotaErrors,
        loadFireCount: firedAfterLoad, explicitFireStartCount: firedAfterExplicit,
      };
    }

    // ---- j. heavy C loop (review probe): string.rep 4 MiB + collectgarbage × 300, default quota ----
    {
      // The exact finding-1 probe: 300 iterations of a 4 MiB string.rep plus a
      // full collect, per frame. Before the fix this ran ~7.7 s per frame with
      // quotaErrors=0 and instrLast=0 (the 10k count hook never fired — a Lua
      // loop driving heavy C). Now the allocator/wrapper work charge contains
      // it under the DEFAULT quota (5M instructions / 16 MiB).
      restartWith([
        'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
        'callbacks:add("frame", function()',
        "  for i = 1, 300 do",
        "    s = string.rep('x', 4 * 1024 * 1024)",
        "    s = nil",
        "    collectgarbage('collect')",
        "  end",
        'end)',
      ].join('\n'));
      const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
      const ms20 = runFrames(20);
      const hostFrames = readGlobal('host_frames');
      const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore;
      const code = stat(STAT.LAST_ERROR_CODE);
      const instrLast = stat(STAT.INSTR_LAST);
      const msg = copyLastError();
      expect(hostFrames >= 20, 'scenario j: frames should keep advancing under the default quota', { hostFrames });
      expect(quotaErrors >= 20, 'scenario j: every frame should end in a quota error', { quotaErrors });
      expect(code === ERR.QUOTA_INSTR, 'scenario j: error code should be quota-instructions (C work charge)', { code });
      expect(instrLast > 1000000,
        'scenario j: the C work must be charged to the instruction budget (instrLast was 0 in the bypass)', { instrLast });
      expect(msg.text.includes('MGS_QUOTA') && msg.text.includes('instruction'),
        'scenario j: message should carry the MGS_QUOTA instruction marker', msg);
      expect(ms20 < 5000, 'scenario j: contained (was ~7.7 s per frame uncontained)', { ms20 });
      result.scenarios.j_heavy_c_default = {
        probe: 'for 1..300: string.rep(x, 4 MiB); collectgarbage(collect)',
        quotaErrors, hostFrames, instrLast, ms20, msPerFrame: ms20 / 20,
        lastErrorCode: code, lastErrorMsg: msg.text,
      };
    }

    // ---- k. heavy C loop with a small budget + pcall escape attempt ----
    {
      // Phase 1: same probe under a 200k budget. The string.rep estimate
      // (4 MiB/16 = 262144 >= 200000) must trip before any of the 4 MiB work
      // happens, so a contained frame is nearly free.
      restartWith([
        'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
        'callbacks:add("frame", function()',
        "  for i = 1, 300 do",
        "    s = string.rep('x', 4 * 1024 * 1024)",
        "    s = nil",
        "    collectgarbage('collect')",
        "  end",
        'end)',
      ].join('\n'), { instr: SPIN_INSTR, mem: FAMILY.MEM });
      const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
      const ms20 = runFrames(20);
      const hostFrames = readGlobal('host_frames');
      const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore;
      const instrLast = stat(STAT.INSTR_LAST);
      expect(hostFrames >= 20, 'scenario k: frames should keep advancing', { hostFrames });
      expect(quotaErrors >= 20, 'scenario k: every frame should end in a quota error', { quotaErrors });
      expect(instrLast >= SPIN_INSTR && instrLast <= SPIN_INSTR + 100000,
        'scenario k: the estimate charge should be visible in instrLast (~262k)', { instrLast });
      expect(stat(STAT.LAST_ERROR_CODE) === ERR.QUOTA_INSTR,
        'scenario k: error code should be quota-instructions');
      expect(ms20 < 2000, 'scenario k: estimate-first containment should be very fast', { ms20 });
      result.scenarios.k_heavy_c_budget = {
        budget: SPIN_INSTR, quotaErrors, hostFrames, instrLast, ms20, msPerFrame: ms20 / 20,
      };

      // Phase 2: pcall around the heavy loop must not escape (the wrapper
      // re-raises the sticky quota error out of pcall).
      restartWith([
        'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
        'callbacks:add("frame", function()',
        "  pcall(function()",
        "    for i = 1, 300 do",
        "      s = string.rep('x', 4 * 1024 * 1024)",
        "      s = nil",
        "      collectgarbage('collect')",
        "    end",
        "  end)",
        'end)',
      ].join('\n'), { instr: SPIN_INSTR, mem: FAMILY.MEM });
      const quotaBefore2 = stat(STAT.QUOTA_ERROR_COUNT);
      const ms20b = runFrames(20);
      const hostFrames2 = readGlobal('host_frames');
      const quotaErrors2 = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore2;
      const code2 = stat(STAT.LAST_ERROR_CODE);
      expect(hostFrames2 >= 20, 'scenario k (pcall): frames should keep advancing', { hostFrames2 });
      expect(quotaErrors2 >= 20, 'scenario k (pcall): every frame should still end in a quota error', { quotaErrors2 });
      expect(code2 === ERR.QUOTA_INSTR, 'scenario k (pcall): error code should stay quota-instructions', { code2 });
      expect(ms20b < 2000, 'scenario k (pcall): contained', { ms20b });
      result.scenarios.k_heavy_c_pcall = {
        quotaErrors: quotaErrors2, hostFrames: hostFrames2, ms20: ms20b, lastErrorCode: code2,
      };
    }

    // ---- l. aggregate cap: 50 spinning frame callbacks under a 200k budget ----
    {
      // Finding 2: without the aggregate, 50 spinning callbacks at 200k each
      // cost 60 ms per frame (50 separate budgets). With the batch aggregate
      // one callback consumes the shared budget and the other 49 fail fast.
      // Host advancement is witnessed per frame by the core's own stepping
      // stats (mgs_get_stats cycles > 0 for every mgs_run_frame): the frame
      // callback table dispatches in bucket order (id & (tableSize-1)), NOT
      // registration order, so a "host counter registered first" frame
      // callback would iterate after spins whose ids land in earlier buckets
      // and be skipped by design once the budget is spent.
      const spins = [];
      for (let i = 0; i < 50; ++i) {
        spins.push('callbacks:add("frame", function() local i = 0 while true do i = i + 1 end end)');
      }
      restartWith(spins.join('\n'), { instr: SPIN_INSTR, mem: FAMILY.MEM });
      const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
      const statsPtr = Module._malloc(16);
      if (!statsPtr) throw new Error('malloc failed for stats buffer');
      let advancedFrames = 0;
      let cyclesTotal = 0;
      const t0 = performance.now();
      try {
        for (let i = 0; i < 10; ++i) {
          call('mgs_run_frame', null);
          call('mgs_get_stats', null, ['number'], [statsPtr]);
          const cycles = Module.HEAP32[(statsPtr >> 2) + 3];
          cyclesTotal += cycles > 0 ? cycles : 0;
          if (cycles > 0) {
            ++advancedFrames;
          }
        }
      } finally {
        Module._free(statsPtr);
      }
      const ms10 = performance.now() - t0;
      const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore;
      const aggregateLast = stat(STAT.AGGREGATE_INSTR_LAST);
      expect(advancedFrames === 10,
        'scenario l: the emulator must do real work on every frame (per-frame cycles > 0)', { advancedFrames });
      expect(quotaErrors >= 500,
        'scenario l: all 50 callbacks of every frame end in quota errors (1 trip + 49 fail-fast)', { quotaErrors });
      expect(aggregateLast >= SPIN_INSTR && aggregateLast <= SPIN_INSTR + 20000,
        'scenario l: the batch aggregate must be bounded by the shared limit (+ one hook interval)',
        { aggregateLast, limit: SPIN_INSTR });
      expect(ms10 / 10 < 20,
        'scenario l: per-frame time must stay in the milliseconds (60 ms/frame before the aggregate)', { ms10 });
      result.scenarios.l_aggregate_cap = {
        spinCallbacks: 50, budget: SPIN_INSTR, advancedFrames, cyclesTotal,
        quotaErrors, aggregateInstructionLast: aggregateLast, ms10, msPerFrame: ms10 / 10,
      };
    }

    // ---- m. aggregate is invisible to legitimate light callback sets ----
    {
      const cbs = [];
      for (let i = 0; i < 50; ++i) {
        cbs.push('callbacks:add("frame", function() light_total = (light_total or 0) + 1 end)');
      }
      restartWith(cbs.join('\n'), { instr: SPIN_INSTR, mem: FAMILY.MEM });
      const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
      const ms10 = runFrames(10);
      const lightTotal = readGlobal('light_total');
      const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore;
      const aggregateLast = stat(STAT.AGGREGATE_INSTR_LAST);
      expect(lightTotal === 500,
        'scenario m: all 50 light callbacks must run on every frame (50 x 10)', { lightTotal });
      expect(quotaErrors === 0, 'scenario m: a legitimate light set must not trip the aggregate', { quotaErrors });
      expect(aggregateLast < SPIN_INSTR, 'scenario m: the aggregate stays far below the budget', { aggregateLast });
      result.scenarios.m_aggregate_legit = {
        lightCallbacks: 50, framesRun: 10, lightTotal, quotaErrors,
        aggregateInstructionLast: aggregateLast, ms10,
      };
    }

    // ---- n. "start" exactly once per handler per attach epoch ----
    {
      // Finding 3a: a second load used to re-fire the first load's "start"
      // handlers (duplicated init/socket setup). Now handlers are born
      // pending, natural fires (load/attach) deliver only pending ones, and
      // detach re-arms everything for the next epoch.
      expect(restart('callbacks:add("start", function() a_fired = (a_fired or 0) + 1 end)') === 0,
        'scenario n: load1 (handler A) should succeed');
      const a1 = readGlobal('a_fired');
      expect(a1 === 1, 'scenario n: load1 fire delivers A exactly once', { a1 });
      expect(load('callbacks:add("start", function() b_fired = (b_fired or 0) + 1 end)') === 0,
        'scenario n: load2 (handler B) should succeed');
      const a2 = readGlobal('a_fired');
      const b2 = readGlobal('b_fired');
      expect(a2 === 1 && b2 === 1,
        'scenario n: load2 fires only pending B; delivered A must not re-fire', { a2, b2 });
      expect(load('plain_marker = 1') === 0,
        'scenario n: load3 (no new handler) should succeed');
      const a3 = readGlobal('a_fired');
      const b3 = readGlobal('b_fired');
      expect(a3 === 1 && b3 === 1,
        'scenario n: a load registering no handlers fires nothing', { a3, b3 });
      expect(detach() === 0, 'scenario n: detach should succeed');
      expect(attach() === 0, 'scenario n: attach should succeed');
      const a4 = readGlobal('a_fired');
      const b4 = readGlobal('b_fired');
      expect(a4 === 2 && b4 === 2,
        'scenario n: detach+attach starts a new epoch and re-delivers each handler once', { a4, b4 });
      expect(fireStart() === 0, 'scenario n: explicit fire_start should succeed');
      const a5 = readGlobal('a_fired');
      const b5 = readGlobal('b_fired');
      expect(a5 === 3 && b5 === 3,
        'scenario n: explicit fire_start runs ALL handlers once more', { a5, b5 });
      result.scenarios.n_start_exactly_once = {
        afterLoad1: a1, afterLoad2: { a: a2, b: b2 }, afterLoad3: { a: a3, b: b3 },
        afterDetachAttach: { a: a4, b: b4 }, afterExplicitFire: { a: a5, b: b5 },
      };
    }

    // ---- o. SetQuota(0) coroutine bypass: hook stays armed, reactivation contains ----
    {
      // Finding 3b: a coroutine created while the quota was disabled used to
      // run without any hook, so re-enabling the quota left it uncontained.
      // Now the hook is always installed (limit 0 only disables tripping),
      // so after reactivation the resume is cut and the host keeps stepping.
      // FIX6 note: the ordering below is the deliberate lazy-creation
      // mechanics — the restart loads ONLY the host_frames placeholder (at
      // the defaults restart re-applies), setQuota(0) runs BEFORE the
      // coroutine-creating script loads (so `co` is truly born under
      // quota 0), and the quota is re-enabled afterwards. The w4 lazy
      // gmatch variant (pre-FIX6 it loaded its whole script at the
      // default quota inside restartWith, never exercising the lazy path)
      // now uses exactly this shape for its iterator.
      restartWith(['callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)'],
        { instr: 0, mem: FAMILY.MEM });
      expect(load([
        'co = coroutine.create(function()',
        '  while true do',
        '    local i = 0',
        '    while i < 400000 do i = i + 1 end',
        '    coroutine.yield()',
        '  end',
        'end)',
        'callbacks:add("frame", function()',
        '  if coroutine.status(co) == "suspended" then coroutine.resume(co) end',
        'end)',
        'spin_after = false',
        'callbacks:add("frame", function()',
        '  if spin_after then local i = 0 while true do i = i + 1 end end',
        'end)',
      ].join('\n')) === 0, 'scenario o: coroutine script should load while the quota is disabled');
      const quotaBefore0 = stat(STAT.QUOTA_ERROR_COUNT);
      const ms0 = runFrames(3);
      const hostAfter0 = readGlobal('host_frames');
      expect(hostAfter0 >= 3, 'scenario o: the host advances while the quota is disabled', { hostAfter0 });
      expect(stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore0 === 0,
        'scenario o: quota 0 must not trip (bounded spin, no limit)');
      // Reactivate with a 200k budget: the coroutine born under quota 0 must
      // now be contained (first frame trips inside resume; the coroutine dies
      // and later frames skip it).
      expect(setQuota(SPIN_INSTR, FAMILY.MEM) === 0,
        'scenario o: reactivating the quota should succeed');
      const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
      const ms20 = runFrames(20);
      const hostFrames20 = readGlobal('host_frames') - hostAfter0;
      const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore;
      expect(quotaErrors >= 1,
        'scenario o: the coroutine spin must be contained after reactivation', { quotaErrors });
      expect(hostFrames20 >= 20, 'scenario o: the host keeps advancing after reactivation', { hostFrames20 });
      // Main-thread spin after reactivation: contained every frame.
      expect(load('spin_after = true') === 0,
        'scenario o: spin activation script should load');
      const quotaBefore2 = stat(STAT.QUOTA_ERROR_COUNT);
      const ms10 = runFrames(10);
      const quotaErrors2 = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore2;
      const hostFrames10 = readGlobal('host_frames') - hostAfter0 - hostFrames20;
      expect(quotaErrors2 >= 10,
        'scenario o: main-thread spin after reactivation is contained each frame', { quotaErrors2 });
      expect(hostFrames10 >= 10,
        'scenario o: the host keeps advancing during contained spins', { hostFrames10 });
      expect(stat(STAT.LAST_ERROR_CODE) === ERR.QUOTA_INSTR,
        'scenario o: error code should be quota-instructions');
      result.scenarios.o_quota0_reactivation = {
        msUnderQuota0: ms0, hostFramesUnderQuota0: hostAfter0,
        reactivatedBudget: SPIN_INSTR, coroutineQuotaErrors: quotaErrors,
        hostFramesAfterReactivate: hostFrames20, ms20,
        mainThreadQuotaErrors: quotaErrors2, hostFramesDuringSpin: hostFrames10, ms10,
      };
    }

    // ---- p. wrapped-function fidelity: pass-through behavior is identical ----
    {
      // Number arguments coerce exactly as stock string.rep does; genuine
      // argument errors keep their text (the function name in the message
      // becomes '?' because the original is called from a C wrapper — same
      // class of divergence already documented for coroutine.wrap).
      const rc = restart([
        'rep_ok = (string.rep("ab", 3, "-") == "ab-ab-ab"',
        '  and string.rep("x", 0) == "" and string.rep("x", -2) == ""',
        '  and #string.rep("z", 100) == 100',
        '  and string.rep("x", 10, "ab") == "xabxabxabxabxabxabxabxabxabx"',
        '  and string.rep(123, 2) == "123123") and 1 or 0',
        'cg_ok = (type(collectgarbage("count")) == "number" and collectgarbage("count") > 0) and 1 or 0',
        'concat_ok = (table.concat({1, 2, 3}, "-") == "1-2-3" and table.concat({"a", "b"}) == "ab") and 1 or 0',
        'local okr, err = pcall(string.rep, "x")',
        'rep_err_ok = (not okr and string.find(tostring(err), "number expected, got no value", 1, true) ~= nil) and 1 or 0',
        'local okr2, err2 = pcall(string.rep)',
        'rep_err2_ok = (not okr2 and string.find(tostring(err2), "string expected, got no value", 1, true) ~= nil) and 1 or 0',
        'local okc, errc = pcall(collectgarbage, "bogus")',
        'cg_err_ok = (not okc and string.find(tostring(errc), "invalid option", 1, true) ~= nil) and 1 or 0',
        'fidelity_ok = (rep_ok == 1 and cg_ok == 1 and concat_ok == 1 and rep_err_ok == 1 and rep_err2_ok == 1 and cg_err_ok == 1) and 1 or 0',
      ].join('\n'));
      expect(rc === 0, 'scenario p: fidelity script should load', { rc });
      const repOk = readGlobal('rep_ok');
      const cgOk = readGlobal('cg_ok');
      const concatOk = readGlobal('concat_ok');
      const repErrOk = readGlobal('rep_err_ok');
      const repErr2Ok = readGlobal('rep_err2_ok');
      const cgErrOk = readGlobal('cg_err_ok');
      const fidelityOk = readGlobal('fidelity_ok');
      expect(fidelityOk === 1,
        'scenario p: collectgarbage/string.rep/table.concat must behave identically through the wrappers',
        { repOk, cgOk, concatOk, repErrOk, repErr2Ok, cgErrOk });
      const errorCount = stat(STAT.ERROR_COUNT);
      const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT);
      expect(errorCount === 0 && quotaErrors === 0,
        'scenario p: the fidelity checks themselves must not trip anything', { errorCount, quotaErrors });
      result.scenarios.p_wrapper_fidelity = {
        repOk, cgOk, concatOk, repErrOk, repErr2Ok, cgErrOk, errorCount, quotaErrors,
      };
    }

    // ---- q. pattern backtracking containment at DEFAULT quota ----
    {
      // The exact re-review probe and its siblings: an anchored 12-star
      // pattern over 'a'*48..'b' backtracks for >15 s per call while the
      // quota never fires (non-allocating C work the count hook cannot
      // see). The pre-charge estimate must reject every variant BEFORE
      // the matcher runs — each frame, with the host still advancing.
      // Frame callbacks rotate: method-syntax find (the exact probe),
      // string.match, string.gsub, a gmatch iterator's first call, and a
      // pcall-wrapped variant (the quota error must not be escapable).
      const pat = `^${'a*'.repeat(12)}c$`;
      restartWith([
        'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
        's = string.rep("a", 48) .. "b"',
        `pat = ${JSON.stringify(pat)}`,
        'callbacks:add("frame", function()',
        '  local v = (frame_n or 0) + 1',
        '  frame_n = v',
        '  if v % 5 == 1 then',
        '    return s:find(pat)          -- method syntax, anchored 12-star (the exact probe)',
        '  elseif v % 5 == 2 then',
        '    return string.match(s, pat)',
        '  elseif v % 5 == 3 then',
        '    return string.gsub(s, pat, "x")',
        '  elseif v % 5 == 4 then',
        '    local it = s:gmatch(pat)',
        '    return it()                 -- first iteration charges the full term',
        '  else',
        '    return pcall(function() return s:find(pat) end)  -- must not escape',
        '  end',
        'end)',
      ].join('\n'));
      const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
      const ms20 = runFrames(20);
      const hostFrames = readGlobal('host_frames');
      const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore;
      const code = stat(STAT.LAST_ERROR_CODE);
      const msg = copyLastError();
      expect(hostFrames >= 20, 'scenario q: frames must keep advancing', { hostFrames });
      expect(quotaErrors >= 20, 'scenario q: every frame must end in a quota error', { quotaErrors });
      expect(code === ERR.QUOTA_INSTR, 'scenario q: error code should be quota-instructions', { code });
      expect(msg.text.includes('MGS_QUOTA') && msg.text.includes('instruction'),
        'scenario q: message should carry the MGS_QUOTA instruction marker', msg);
      expect(ms20 < 2000, 'scenario q: contained ~instant (one uncontained call was >15 s)', { ms20 });
      result.scenarios.q_pattern_backtracking = {
        probe: `s:find('${pat}') on 48x'a'+'b' + match/gsub/gmatch/pcall variants`,
        quotaErrors, hostFrames, ms20, msPerFrame: ms20 / 20, lastErrorCode: code,
      };
    }

    // ---- r. plain-find loops on a 4 MiB string at DEFAULT quota ----
    {
      // Reviewer probe 2: a loop of plain find over a 4 MiB subject ran
      // 871 ms per frame with the quota never firing. The n_eff/16 base
      // charge alone contains it (~19 calls per 5M budget).
      restartWith([
        'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
        'big = string.rep("a", 4 * 1024 * 1024)',
        'callbacks:add("frame", function()',
        '  for i = 1, 100000 do',
        '    big:find("b", 1, true)',
        '  end',
        'end)',
      ].join('\n'));
      const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
      const ms20 = runFrames(20);
      const hostFrames = readGlobal('host_frames');
      const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore;
      const code = stat(STAT.LAST_ERROR_CODE);
      expect(hostFrames >= 20, 'scenario r (loop): frames must keep advancing', { hostFrames });
      expect(quotaErrors >= 20, 'scenario r (loop): every frame must end in a quota error', { quotaErrors });
      expect(code === ERR.QUOTA_INSTR, 'scenario r (loop): error code should be quota-instructions', { code });
      expect(ms20 < 2000, 'scenario r (loop): contained (was 871 ms per frame)', { ms20 });
      result.scenarios.r_plain_find_loop = {
        probe: '100000x big:find("b", 1, true) on a 4 MiB subject',
        quotaErrors, hostFrames, ms20, msPerFrame: ms20 / 20, lastErrorCode: code,
      };

      // Long-needle phase: a single plain find per frame with a 100001
      // byte needle over a homogeneous 4 MiB subject — the F-term
      // (candidate starts x needle-prefix compare) must reject it up
      // front, every frame, fast.
      restartWith([
        'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
        'big = string.rep("a", 4 * 1024 * 1024)',
        'needle = string.rep("a", 100000) .. "b"',
        'callbacks:add("frame", function()',
        '  return big:find(needle, 1, true)',
        'end)',
      ].join('\n'));
      const quotaBefore2 = stat(STAT.QUOTA_ERROR_COUNT);
      const ms20b = runFrames(20);
      const hostFrames2 = readGlobal('host_frames');
      const quotaErrors2 = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore2;
      const code2 = stat(STAT.LAST_ERROR_CODE);
      expect(hostFrames2 >= 20, 'scenario r (needle): frames must keep advancing', { hostFrames2 });
      expect(quotaErrors2 >= 20, 'scenario r (needle): every frame must end in a quota error', { quotaErrors2 });
      expect(code2 === ERR.QUOTA_INSTR, 'scenario r (needle): error code should be quota-instructions', { code2 });
      expect(ms20b < 2000, 'scenario r (needle): contained by the F-term', { ms20b });
      result.scenarios.r_plain_find_needle = {
        probe: 'big:find(a^100000 b, 1, true) on a 4 MiB homogeneous subject',
        quotaErrors: quotaErrors2, hostFrames: hostFrames2, ms20: ms20b,
        msPerFrame: ms20b / 20, lastErrorCode: code2,
      };
    }

    // ---- s. legitimate fidelity through the new wrappers: 0 errors ----
    {
      // Every wrapped function must behave exactly like stock on
      // legitimate inputs (captures, dates, anchors, init offsets incl.
      // negative, classes/sets/%b/%f/backrefs, gmatch iteration incl.
      // the 5.4 init argument, every gsub replacement form, format
      // widths, sorts incl. comparator, table ops, utf8, tonumber,
      // rawequal, byte/pack family, method syntax == string.* — the
      // string metatable's __index IS the wrapped table — stock error
      // texts through pcall, and larger legitimate uses) while the
      // default quota records zero errors.
      //
      // Split across three loads: each load's chunk run is ONE external
      // invocation with its own 50 ms deadline, and the larger-uses
      // fixtures below (a ~256 KiB scan, a ~64 KiB gsub/gmatch walk, a
      // 4 MiB plain find) each fit comfortably alone but not together.
      const smallScript = [
        's_checks = 0',
        's_failed = 0',
        'local function chk(cond)',
        '  if cond then s_checks = s_checks + 1 else s_failed = s_failed + 1 end',
        'end',
        // find/match captures (match returns the captures, not the whole match)
        'chk(string.find("hello world", "o%s+") == 5)',
        'local a, b, c = string.find("hello world", "(o%s+)")',
        'chk(a == 5 and b == 6 and c == "o ")',
        'chk(string.match("hello world", "(o%s+)") == "o ")',
        'local y, m, d = string.match("2026-12-29", "(%d+)-(%d+)-(%d+)")',
        'chk(y == "2026" and m == "12" and d == "29")',
        // anchored
        'chk(string.find("hello", "^hell") == 1)',
        'chk(string.find("hello", "^ell") == nil)',
        'chk(string.match("hello", "^h.") == "he")',
        // init offsets incl. negative
        'chk(string.find("hello world", "o", 6) == 8)',
        'chk(string.find("hello world", "o", -5) == 8)',
        'chk(string.find("hello world", "world", -5) == 7)',
        'chk(string.find("hello world", "hello", -11) == 1)',
        'chk(string.match("hello world", "%s", 5) == " ")',
        // plain find
        'chk(string.find("a.b", ".", 1, true) == 2)',
        'chk(string.find("a.b", "xyz", 1, true) == nil)',
        'chk(("abc"):find("b", 1, true) == 2)',
        // classes / sets / %b / %f / backreference
        'chk(string.match("  word  ", "%s%a+") == " word")',
        'chk(string.match("foo123bar", "[%d]+") == "123")',
        'chk(string.match("x=(y)", "%b()") == "(y)")',
        'chk(string.match("[[x]]", "%f[%w]%w+") == "x")',
        'chk(string.match("hellohello", "(%a+)%1") == "hello")',
        // gmatch word iteration (+ the 5.4 init argument)
        'do',
        '  local n = 0',
        '  for w in string.gmatch("the quick brown fox", "%a+") do n = n + 1 end',
        '  chk(n == 4)',
        '  local words = {}',
        '  for w in string.gmatch("one two  three", "%a+") do words[#words + 1] = w end',
        '  chk(#words == 3 and words[1] == "one" and words[3] == "three")',
        '  local mids = {}',
        '  for w in string.gmatch("a b c d", "%a+", 3) do mids[#mids + 1] = w end',
        '  chk(#mids == 3 and mids[1] == "b" and mids[3] == "d")',
        'end',
        // gsub: string / function / table / %1 replacement, limit n
        'do',
        '  local gs1, gn1 = string.gsub("hello world", "o", "0")',
        '  chk(gs1 == "hell0 w0rld" and gn1 == 2)',
        '  chk(string.gsub("hello", "l", function(x) return x:upper() end) == "heLLo")',
        '  chk(string.gsub("$x is $y", "%$(%w)", {x = "X", y = "Y"}) == "X is Y")',
        '  chk(string.gsub("abc", "(b)", "[%1]") == "a[b]c")',
        '  local gs3, gn3 = string.gsub("aaaa", "a", "b", 2)',
        '  chk(gs3 == "bbaa" and gn3 == 2)',
        '  chk(select(2, string.gsub("hello", "z", "x")) == 0)',
        'end',
        // format incl. width
        'chk(string.format("%5d|", 42) == "   42|")',
        'chk(string.format("%-5d|", 42) == "42   |")',
        'chk(string.format("%05.1f", 3.14159) == "003.1")',
        'chk(string.format("%x %X %o", 255, 255, 8) == "ff FF 10")',
        'chk(string.format("%q", "hi") == \'"hi"\')',
        'chk(string.format("%s=%d", "a", 1) == "a=1")',
        'chk(string.format("%d%%", 50) == "50%")',
        // sort: numbers / comparator / strings
        'do',
        '  local t = {3, 1, 2}',
        '  table.sort(t)',
        '  chk(t[1] == 1 and t[2] == 2 and t[3] == 3)',
        '  table.sort(t, function(p, q) return p > q end)',
        '  chk(t[1] == 3 and t[2] == 2 and t[3] == 1)',
        '  local srt = {"b", "a", "c"}',
        '  table.sort(srt)',
        '  chk(srt[1] == "a" and srt[2] == "b" and srt[3] == "c")',
        'end',
        // move / insert / remove / concat / unpack
        'do',
        '  local t = {1, 2, 3, 4, 5}',
        '  local t2 = table.move(t, 2, 4, 1)',
        '  chk(t2 == t and t[1] == 2 and t[2] == 3 and t[3] == 4 and t[4] == 4 and t[5] == 5)',
        '  local dst = {}',
        '  table.move(t, 1, 3, 1, dst)',
        '  chk(dst[1] == 2 and dst[3] == 4 and #dst == 3)',
        '  local ti = {1, 2, 3}',
        '  table.insert(ti, 4)',
        '  chk(ti[4] == 4 and #ti == 4)',
        '  table.insert(ti, 1, 0)',
        '  chk(ti[1] == 0 and ti[2] == 1 and #ti == 5)',
        '  chk(table.remove(ti) == 4 and #ti == 4)',
        '  chk(table.remove(ti, 1) == 0 and ti[1] == 1)',
        '  chk(table.concat({1, 2, 3}, "-") == "1-2-3")',
        '  local u1, u2 = table.unpack({7, 8, 9})',
        '  chk(u1 == 7 and u2 == 8)',
        '  local v1, v2 = table.unpack({1, 2, 3, 4}, 2, 3)',
        '  chk(v1 == 2 and v2 == 3)',
        'end',
        // utf8 len / codepoint / offset
        'chk(utf8.len("héllo") == 5)',
        'chk(utf8.len("abc") == 3)',
        'chk(utf8.codepoint("é") == 233)',
        'chk(utf8.codepoint("héllo", 2) == 233)',
        'chk(utf8.codepoint("héllo", 1, -1) == 104)',
        'chk(utf8.offset("héllo", 5) == 6)',
        'chk(utf8.offset("héllo", -1) == 6)',
        // tonumber / rawequal
        'chk(tonumber("42") == 42)',
        'chk(tonumber("ff", 16) == 255)',
        'chk(tonumber("z", 36) == 35)',
        'chk(tonumber("2.5") == 2.5)',
        'chk(tonumber("10", 2) == 2)',
        'chk(rawequal("a", "a") == true)',
        'chk(rawequal("a", "b") == false)',
        'chk(rawequal(1, 1.0) == true)',
        'chk(rawequal({}, {}) == false)',
        // string.byte / pack / unpack / packsize
        'do',
        '  chk(string.byte("ABC") == 65)',
        '  chk(string.byte("ABC", 2) == 66)',
        '  local b1, b2 = string.byte("ABC", 2, 3)',
        '  chk(b1 == 66 and b2 == 67)',
        '  chk(string.byte("ABC", -1) == 67)',
        '  chk(string.packsize(">I4") == 4)',
        '  local pk = string.pack(">I2>b", 258, 7)',
        '  chk(#pk == 3 and pk == "\\1\\2\\7")',
        '  local v1, v2 = string.unpack(">I2>b", "\\1\\2\\7")',
        '  chk(v1 == 258 and v2 == 7)',
        '  local v3, pos = string.unpack(">I2", "\\0\\1\\2\\3")',
        '  chk(v3 == 1 and pos == 3)',
        'end',
        // method syntax equals string.* (the metatable's __index IS the
        // wrapped table); an untouched field resolves identically too
        'chk(("x").find == string.find)',
        'chk(("x").match == string.match)',
        'chk(("x").gmatch == string.gmatch)',
        'chk(("x").gsub == string.gsub)',
        'chk(("x").format == string.format)',
        'chk(("x").byte == string.byte)',
        'chk(("x").upper == string.upper)',
        // invalid pattern / argument errors keep the stock text (the
        // function name inside argument errors is '?', the documented
        // divergence for wrapped originals)
        'do',
        '  local ok, e = pcall(string.find, "abc", "[a")',
        '  chk(not ok and string.find(e, "malformed pattern", 1, true) ~= nil)',
        '  local ok2, e2 = pcall(string.find, "abc", "a%")',
        '  chk(not ok2 and string.find(e2, "malformed pattern", 1, true) ~= nil)',
        '  local ok3, e3 = pcall(string.match, 123)',
        '  chk(not ok3 and string.find(e3, "string expected, got no value", 1, true) ~= nil)',
        '  local ok4, e4 = pcall(string.format)',
        '  chk(not ok4 and string.find(e4, "string expected, got no value", 1, true) ~= nil)',
        '  local ok6, e6 = pcall(table.insert, {1, 2}, 1, 2, 3)',
        '  chk(not ok6 and string.find(e6, "wrong number of arguments to \'insert\'", 1, true) ~= nil)',
        '  local ok7, e7 = pcall(table.sort, {3, 1, 2}, "notafunc")',
        '  chk(not ok7 and string.find(e7, "function expected, got string", 1, true) ~= nil)',
        '  local ok8, e8 = pcall(string.gsub, "abc", "b")',
        '  chk(not ok8 and string.find(e8, "string/function/table expected, got no value", 1, true) ~= nil)',
        'end',
      ].join('\n');
      // Larger uses, load 2: ~256 KiB pattern scans + ~64 KiB gsub/gmatch.
      const mediumScript = [
        'local function chk(cond)',
        '  if cond then s_checks = s_checks + 1 else s_failed = s_failed + 1 end',
        'end',
        'do',
        '  local text = string.rep("abc123def456 ", 20165)',
        '  chk(#text == 262145)',
        '  chk(string.find(text, "%d+d") == 4)',
        '  chk(string.find(text, "%d+x") == nil)',
        '  local t2 = string.rep("ab cd ", 10923)',
        '  local g, cnt = string.gsub(t2, "%a+", "x")',
        '  chk(cnt == 21846 and g == string.rep("x x ", 10923))',
        '  local wn = 0',
        '  for w in string.gmatch(t2, "%a+") do wn = wn + 1 end',
        '  chk(wn == 21846)',
        'end',
      ].join('\n');
      // Larger uses, load 3: a 4 MiB plain find (built at load, single call).
      const bigScript = [
        'local function chk(cond)',
        '  if cond then s_checks = s_checks + 1 else s_failed = s_failed + 1 end',
        'end',
        'do',
        '  local big = string.rep("a", 4 * 1024 * 1024) .. "b"',
        '  chk(#big == 4194305)',
        '  chk(string.find(big, "b", 1, true) == 4194305)',
        '  chk(string.find(big, "a", 1, true) == 1)',
        'end',
        's_all_ok = (s_failed == 0) and 1 or 0',
      ].join('\n');
      const rc = restart(smallScript);
      expect(rc === 0, 'scenario s (small): fidelity script should load', { rc });
      expect(load(mediumScript) === 0, 'scenario s (medium): larger-uses script should load');
      expect(load(bigScript) === 0, 'scenario s (big): 4 MiB plain-find script should load');
      const checks = readGlobal('s_checks');
      const failed = readGlobal('s_failed');
      const allOk = readGlobal('s_all_ok');
      expect(allOk === 1 && failed === 0,
        'scenario s: every wrapped function must behave like stock on legitimate input',
        { checks, failed });
      expect(checks === 94, 'scenario s: all 94 checks must have run', { checks });
      const errors = stat(STAT.ERROR_COUNT);
      const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT);
      expect(errors === 0 && quotaErrors === 0,
        'scenario s: a healthy script must not trip any quota or error', { errors, quotaErrors });
      result.scenarios.s_wrapper_fidelity = {
        checks, failed, errorCount: errors, quotaErrorCount: quotaErrors,
      };
    }

    // ---- t. other heavy-C containment at DEFAULT quota ----
    {
      // Four loops the allocator/count-hook never see; each must end in
      // a quota error every frame with the host advancing, fast.
      // Phase 1: table.sort on a pre-built 50k-element table of 85-byte
      // strings (n log n comparisons x memcmp prefix work — the sampled
      // length term pushes the estimate over the 5M budget up front).
      // Fixture note: the reviewer's 200k reverse-sorted 7-char strings
      // cannot be BUILT at load (200k string.format calls exceed the
      // 50 ms per-invocation deadline of the load itself); 50k x 85
      // satisfies the same charge model (n*log2(n) + n*log2(n)*L/16 =
      // 800k + 4.25M > 5M) and builds in one cheap loop.
      restartWith([
        'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
        'local s = string.rep("x", 85)',
        'big = {}',
        'for i = 1, 50000 do big[i] = s end',
        'callbacks:add("frame", function()',
        '  while true do table.sort(big) end',
        'end)',
      ].join('\n'));
      const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
      const ms20 = runFrames(20);
      const hostFrames = readGlobal('host_frames');
      const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore;
      const code = stat(STAT.LAST_ERROR_CODE);
      expect(hostFrames >= 20, 'scenario t (sort): frames must keep advancing', { hostFrames });
      expect(quotaErrors >= 20, 'scenario t (sort): every frame must end in a quota error', { quotaErrors });
      expect(code === ERR.QUOTA_INSTR, 'scenario t (sort): error code should be quota-instructions', { code });
      expect(ms20 < 2000, 'scenario t (sort): contained', { ms20 });
      result.scenarios.t_sort_loop = {
        probe: 'while true do table.sort(50k-element table of 85-byte strings) end',
        fixtureNote: '200k reverse-sorted 7-char strings cannot be built within the 50 ms load deadline; 50k x 85B satisfies the same n*log2(n)*len charge model',
        quotaErrors, hostFrames, ms20, msPerFrame: ms20 / 20, lastErrorCode: code,
      };

      // Phase 2: utf8.len loop on a 4 MiB string (subject charge; the
      // deadline backs the charge up).
      restartWith([
        'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
        'big = string.rep("h", 4 * 1024 * 1024)',
        'callbacks:add("frame", function()',
        '  while true do utf8.len(big) end',
        'end)',
      ].join('\n'));
      const quotaBefore2 = stat(STAT.QUOTA_ERROR_COUNT);
      const ms20b = runFrames(20);
      const hostFrames2 = readGlobal('host_frames');
      const quotaErrors2 = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore2;
      const code2 = stat(STAT.LAST_ERROR_CODE);
      expect(hostFrames2 >= 20, 'scenario t (utf8): frames must keep advancing', { hostFrames2 });
      expect(quotaErrors2 >= 20, 'scenario t (utf8): every frame must end in a quota error', { quotaErrors2 });
      expect(code2 === ERR.QUOTA_INSTR, 'scenario t (utf8): error code should be quota-instructions', { code2 });
      expect(ms20b < 2000, 'scenario t (utf8): contained', { ms20b });
      result.scenarios.t_utf8_loop = {
        probe: 'while true do utf8.len(4 MiB string) end',
        quotaErrors: quotaErrors2, hostFrames: hostFrames2, ms20: ms20b,
        msPerFrame: ms20b / 20, lastErrorCode: code2,
      };

      // Phase 3: a single string.format with a huge width per frame.
      restartWith([
        'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
        'callbacks:add("frame", function()',
        '  return string.format("%100000000d", 1)',
        'end)',
      ].join('\n'));
      const quotaBefore3 = stat(STAT.QUOTA_ERROR_COUNT);
      const ms20c = runFrames(20);
      const hostFrames3 = readGlobal('host_frames');
      const quotaErrors3 = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore3;
      const code3 = stat(STAT.LAST_ERROR_CODE);
      expect(hostFrames3 >= 20, 'scenario t (format): frames must keep advancing', { hostFrames3 });
      expect(quotaErrors3 >= 20, 'scenario t (format): every frame must end in a quota error', { quotaErrors3 });
      expect(code3 === ERR.QUOTA_INSTR, 'scenario t (format): error code should be quota-instructions', { code3 });
      expect(ms20c < 2000, 'scenario t (format): contained by the width charge', { ms20c });
      result.scenarios.t_format_width = {
        probe: 'string.format("%100000000d", 1)',
        quotaErrors: quotaErrors3, hostFrames: hostFrames3, ms20: ms20c,
        msPerFrame: ms20c / 20, lastErrorCode: code3,
      };

      // Phase 4: table.move loop on a large pre-built table.
      restartWith([
        'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
        'big = {}',
        'for i = 1, 200000 do big[i] = i end',
        'callbacks:add("frame", function()',
        '  while true do table.move(big, 1, 200000, 2) end',
        'end)',
      ].join('\n'));
      const quotaBefore4 = stat(STAT.QUOTA_ERROR_COUNT);
      const ms20d = runFrames(20);
      const hostFrames4 = readGlobal('host_frames');
      const quotaErrors4 = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore4;
      const code4 = stat(STAT.LAST_ERROR_CODE);
      expect(hostFrames4 >= 20, 'scenario t (move): frames must keep advancing', { hostFrames4 });
      expect(quotaErrors4 >= 20, 'scenario t (move): every frame must end in a quota error', { quotaErrors4 });
      expect(code4 === ERR.QUOTA_INSTR, 'scenario t (move): error code should be quota-instructions', { code4 });
      expect(ms20d < 2000, 'scenario t (move): contained', { ms20d });
      result.scenarios.t_move_loop = {
        probe: 'while true do table.move(big, 1, 200000, 2) end',
        quotaErrors: quotaErrors4, hostFrames: hostFrames4, ms20: ms20d,
        msPerFrame: ms20d / 20, lastErrorCode: code4,
      };
    }

    // ---- u. load chunk-run budget (FIX3: one-shot load vs recurring frame) ----
    {
      // The chunk run of a load is a one-shot, host-initiated external
      // invocation — the adapter-shaped top-level init path — unlike the
      // recurring 60 Hz frame callbacks the clamp(limit/100000, 5, 50) ms
      // deadline was sized for. It now derives its own finite budget from
      // the configured limit: 10x the instructions (default 50M) and
      // clamp(limit/10000, 50, 500) ms (default 500 ms), so the socket
      // proof's legitimate top-level init (4x2000 socket operations,
      // ~71 ms / ~1.3M instructions — 26% of the 5M budget but past the
      // 50 ms frame deadline) loads again, while an abusive top-level
      // loop stays contained. Frames, callbacks, batch aggregates, start
      // handlers and the memory cap are unchanged.
      const LOAD_TABLE = 150000;   // entries built at top level (~2.4 MiB Lua
                                  // array part, well under the 16 MiB cap)
      const LOAD_ROUNDS = 40;      // read passes; calibrated on this build so
                                  // the chunk run lands with margin on BOTH
                                  // sides: ~18.9M instructions and ~128 ms —
                                  // > 5M and > 50 ms (frame budget exceeded),
                                  // < 50M and < 500 ms (load budget respected)
      const bigLoad = (extra) => [
        'local t = {}',
        `for i = 1, ${LOAD_TABLE} do t[i] = (i * 3) % 1000003 end`,
        'local s = 0',
        `for r = 1, ${LOAD_ROUNDS} do`,
        `  for i = 1, ${LOAD_TABLE} do s = s + t[i] end`,
        'end',
        'u_marker = s % 1000000007', // bounded so get_global_int can read it
        ...(extra || []),
      ].join('\n');

      // u1: a big legitimate top-level load passes under the DEFAULT quota.
      {
        expect(stat(STAT.INSTR_LIMIT) === FAMILY.INSTR,
          'scenario u1: stats must keep reporting the CONFIGURED limit',
          { instrLimit: stat(STAT.INSTR_LIMIT) });
        expect(stat(STAT.LOAD_INSTR_LIMIT) === 10 * FAMILY.INSTR
          && stat(STAT.LOAD_DEADLINE_MS) === 500,
          'scenario u1: selectors 11/12 must expose the derived load budget (50M/500)',
          { loadInstrLimit: stat(STAT.LOAD_INSTR_LIMIT), loadDeadlineMs: stat(STAT.LOAD_DEADLINE_MS) });
        const t0 = performance.now();
        const rc = restart(bigLoad());
        const loadMs = performance.now() - t0;
        expect(rc === 0, 'scenario u1: the big legitimate load should succeed', { rc, loadMs });
        const instrLast = stat(STAT.INSTR_LAST);
        expect(instrLast > FAMILY.INSTR,
          'scenario u1: the chunk run must exceed the FRAME instruction budget',
          { instrLast, frameBudget: FAMILY.INSTR });
        expect(instrLast < 10 * FAMILY.INSTR,
          'scenario u1: the chunk run must fit the LOAD instruction budget',
          { instrLast, loadBudget: 10 * FAMILY.INSTR });
        expect(loadMs > 50,
          'scenario u1: the chunk run must run past the old 50 ms frame deadline',
          { loadMs });
        expect(loadMs < 500,
          'scenario u1: the chunk run must fit the 500 ms load deadline',
          { loadMs });
        // The restart left a FRESH context: its counters start at zero, so
        // the healthy big load must show absolute zeros here.
        const errors = stat(STAT.ERROR_COUNT);
        const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT);
        expect(errors === 0 && quotaErrors === 0,
          'scenario u1: zero (quota) errors under the default quota', { errors, quotaErrors });
        const marker = readGlobal('u_marker');
        expect(marker !== INT_MIN,
          'scenario u1: the chunk must have run to completion (marker set and in int range)', { marker });
        result.scenarios.u1_load_budget = {
          tableEntries: LOAD_TABLE, readRounds: LOAD_ROUNDS,
          instrLast, loadMs, marker, errorCount: errors, quotaErrorCount: quotaErrors,
          loadInstrLimit: stat(STAT.LOAD_INSTR_LIMIT),
          loadDeadlineMs: stat(STAT.LOAD_DEADLINE_MS),
        };
      }

      // u2: an abusive top-level loop is contained by the load budget.
      {
        const t0 = performance.now();
        const rc = restart('while true do end');
        const loadMs = performance.now() - t0;
        expect(rc === -4, 'scenario u2: the top-level spin must fail the load (contained)', { rc, loadMs });
        expect(loadMs < 2000,
          'scenario u2: the contained load must stay near the load budget (<= ~500 ms + overshoot)',
          { loadMs });
        const code = stat(STAT.LAST_ERROR_CODE);
        expect(code === ERR.QUOTA_INSTR,
          'scenario u2: the load failure must classify as quota-instructions', { code });
        const msg = copyLastError();
        expect(msg.text.includes('MGS_QUOTA') && msg.text.includes('instruction'),
          'scenario u2: the message must carry the MGS_QUOTA instruction marker', msg);
        // The host is alive: a good load works right after the contained one.
        expect(load('u2_ok = 7') === 0,
          'scenario u2: a good load must succeed after the contained spin');
        expect(readGlobal('u2_ok') === 7,
          'scenario u2: the good load must have actually run', { u2ok: readGlobal('u2_ok') });
        result.scenarios.u2_load_spin_contained = {
          loadRc: rc, loadMs, lastErrorCode: code, lastErrorMsg: msg.text,
          goodLoadAfter: readGlobal('u2_ok'),
        };
      }

      // u3: budget=1 — the load entry stays allocation-free and the spin is
      // cut by the tiny derived budget (10 instructions, 50 ms), no abort.
      {
        expect(restart('u3_base = 1') === 0, 'scenario u3: fresh context should load');
        expect(setQuota(1, FAMILY.MEM) === 0, 'scenario u3: set_quota(1) should succeed');
        expect(stat(STAT.LOAD_INSTR_LIMIT) === 10 && stat(STAT.LOAD_DEADLINE_MS) === 50,
          'scenario u3: the derived load budget at limit 1 must be 10 instructions / 50 ms',
          { loadInstrLimit: stat(STAT.LOAD_INSTR_LIMIT), loadDeadlineMs: stat(STAT.LOAD_DEADLINE_MS) });
        const t0 = performance.now();
        const rc = load('while true do end');
        const loadMs = performance.now() - t0;
        expect(rc === -4, 'scenario u3: the spin load must fail contained', { rc, loadMs });
        expect(loadMs < 100,
          'scenario u3: the first count-hook firing (10k instructions) must trip immediately',
          { loadMs });
        expect(stat(STAT.LAST_ERROR_CODE) === ERR.QUOTA_INSTR,
          'scenario u3: error code should be quota-instructions');
        // Restore the Family Mode defaults; the host must still work.
        expect(setQuota(FAMILY.INSTR, FAMILY.MEM) === 0,
          'scenario u3: restoring the default quota should succeed');
        expect(load('u3_ok = 3') === 0,
          'scenario u3: a good load after the restore must succeed (no abort)');
        expect(readGlobal('u3_ok') === 3, 'scenario u3: the restored load must have run');
        result.scenarios.u3_load_budget_one = {
          loadRc: rc, loadMs, loadInstrLimit: 10, loadDeadlineMs: 50,
          restoredGoodLoad: readGlobal('u3_ok'),
        };
      }

      // u4: after a big load, the per-frame budget is intact — the load
      // budget does not leak into frame callbacks.
      {
        const script = bigLoad([
          'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
          'callbacks:add("frame", function() local i = 0 while true do i = i + 1 end end)',
        ]);
        const t0 = performance.now();
        const rc = restart(script);
        const loadMs = performance.now() - t0;
        expect(rc === 0, 'scenario u4: the big load + spin-callback script should load', { rc, loadMs });
        expect(readGlobal('u_marker') !== INT_MIN,
          'scenario u4: the big chunk must have completed before the frames run');
        const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
        const ms5 = runFrames(5);
        const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore;
        const hostFrames = readGlobal('host_frames');
        expect(hostFrames >= 5, 'scenario u4: host frames must keep advancing', { hostFrames });
        expect(quotaErrors >= 5,
          'scenario u4: the frame spin must be contained by the FRAME budget every frame',
          { quotaErrors });
        expect(ms5 / 5 < 200,
          'scenario u4: ms/frame must stay far below the 500 ms load deadline (frame containment intact)',
          { msPerFrame: ms5 / 5 });
        result.scenarios.u4_frame_intact_after_load = {
          loadMs, framesRun: 5, ms5, msPerFrame: ms5 / 5,
          quotaErrors, hostFrames,
        };
      }

      // u5 (FIX3b): a frame callback that verifies 64 KiB byte-wise with
      // data:byte(i) TWICE per byte — the socket E2E host's verify_bytes
      // shape — completes the frame under the DEFAULT quota. The wrapper
      // checkpoint used to read the clock twice per call (262k
      // clock_gettime -> performance.now crossings per frame); the
      // platform cost alone (~20 ms) pushed this ~0.75M-instruction frame
      // past the 50 ms deadline, killing the frame mid-verify with a quota
      // time error (E2E timeout). The throttled checkpoint keeps every
      // budget unchanged and cuts the reads to ~1k per frame.
      {
        const VERIFY_BYTES = 65536; // 64 KiB, the E2E host-side take per frame
        const U5_FRAMES = 5;
        // Sum of (j*31+7) mod 256 for j=0..65535: 31 is coprime with 256,
        // so every 256-byte block covers each residue once -> 256 blocks *
        // sum(0..255) = 256 * 32640.
        const U5_EXPECTED_SUM = 8355840;
        const script = [
          'local t = {}',
          `for i = 0, ${VERIFY_BYTES - 1} do t[#t + 1] = string.char((i * 31 + 7) % 256) end`,
          'local data = table.concat(t)',
          'u5_ok = 1',
          'callbacks:add("frame", function()',
          '  local sum = 0',
          '  for i = 1, #data do',
          '    local want = ((i - 1) * 31 + 7) % 256',
          '    if data:byte(i) ~= want then u5_ok = 0 end',
          '    sum = (sum + data:byte(i)) % 2147483648',
          '  end',
          '  u5_sum = sum',
          '  u5_done = (u5_done or 0) + 1',
          'end)',
        ].join('\n');
        const t0 = performance.now();
        const rc = restart(script);
        const loadMs = performance.now() - t0;
        expect(rc === 0, 'scenario u5: the verify-bytes script should load', { rc, loadMs });
        const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
        const errBefore = stat(STAT.ERROR_COUNT);
        const msF = runFrames(U5_FRAMES);
        const instrLast = stat(STAT.INSTR_LAST);
        const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore;
        const errors = stat(STAT.ERROR_COUNT) - errBefore;
        const done = readGlobal('u5_done');
        const ok = readGlobal('u5_ok');
        const sum = readGlobal('u5_sum');
        expect(done === U5_FRAMES,
          'scenario u5: every frame must COMPLETE the full 64 KiB byte-wise verify (was a mid-frame quota timeout before FIX3b)',
          { done, frames: U5_FRAMES });
        expect(quotaErrors === 0 && errors === 0,
          'scenario u5: zero (quota) errors under the DEFAULT quota',
          { quotaErrors, errors });
        expect(ok === 1, 'scenario u5: every byte must have verified', { ok });
        expect(sum === U5_EXPECTED_SUM,
          'scenario u5: the running checksum must match the pattern sum',
          { sum, expected: U5_EXPECTED_SUM });
        expect(instrLast < FAMILY.INSTR,
          'scenario u5: the verify frame must fit the FRAME instruction budget',
          { instrLast, frameBudget: FAMILY.INSTR });
        const msPerFrame = msF / U5_FRAMES;
        expect(msPerFrame < 45,
          'scenario u5: the verify frame must complete inside the 50 ms deadline with margin',
          { msPerFrame });
        result.scenarios.u5_verify_bytes_default = {
          probe: '64 KiB byte-wise verify, data:byte(i) 2x per byte (socket E2E verify_bytes shape), DEFAULT quota',
          bytes: VERIFY_BYTES, framesRun: U5_FRAMES, ms: msF, msPerFrame, loadMs,
          done, u5Ok: ok, u5Sum: sum, instrLast,
          quotaErrors, errorCount: errors,
        };
      }
    }

    // ---- v. FIX4: repeated sequential dangerous segments, per-instance charge ----
    {
      // The FIX4 re-review probe: s = rep(rep("a",12).."c",5) ..
      // rep("a",12).."b", pat = "^"..rep("a*a*c",5).."a*a*d" — six
      // sequential dangerous segments, all with the SAME intersection
      // {a} and count 2. The old estimator kept only a per-byte peak
      // and deduplicated candidates by bitmap, so the six collapsed
      // into ONE term (6 runs x binomial(14,2) = 546 attempts) while
      // the partition bound is ~binomial(14,2)^6 = 91^6 = 5.7e11:
      // 544 ms per anchored call, 4.1 s unanchored, 1443 ms for the
      // load-time R=14 variant — all with quotaErrors 0 (the FIX3b
      // throttle also never re-read the clock after delegation: few
      // calls, few charged units). FIX4 registers one INSTANCE per
      // closing (identical sequential segments multiply: term =
      // 546 x 91^5 = 3.4e12, early-exit once past the budget) and the
      // pattern wrappers force one real clock read after delegating.
      // Arithmetic per variant (anchored, count 2, E = 2):
      // term = k-runs x C(R+2,2) x C(R+2,2)^(k-1):
      //   R=12, k=6: 546 x 91^5  = 3.4e12
      //   R=14, k=6: 720 x 120^5 = 1.8e13   (load: 50M budget, still 350x over)
      //   R=8,  k=5: 225 x 45^4  = 9.2e8
      //   R=6,  k=6: 168 x 28^5  = 2.9e9
      //   R=20, k=3: 693 x 231^2 = 3.7e7    (7x over the 5M frame budget)
      //   distinct control: C(32,2)^3 = 496^3 = 1.2e8 (three DIFFERENT
      //   segments — was already contained pre-FIX4; regression guard)

      // v1: anchored repeated probe rotating find/match/gsub per frame.
      {
        restartWith([
          'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
          's = string.rep(string.rep("a", 12) .. "c", 5) .. string.rep("a", 12) .. "b"',
          'pat = "^" .. string.rep("a*a*c", 5) .. "a*a*d"',
          'callbacks:add("frame", function()',
          '  local v = (frame_n or 0) + 1',
          '  frame_n = v',
          '  if v % 3 == 1 then',
          '    return s:find(pat)          -- the exact re-review probe, anchored',
          '  elseif v % 3 == 2 then',
          '    return string.match(s, pat)',
          '  else',
          '    return string.gsub(s, pat, "x")',
          '  end',
          'end)',
        ].join('\n'));
        const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
        const ms20 = runFrames(20);
        const hostFrames = readGlobal('host_frames');
        const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore;
        const code = stat(STAT.LAST_ERROR_CODE);
        const msg = copyLastError();
        expect(hostFrames >= 20, 'scenario v1: frames must keep advancing', { hostFrames });
        expect(quotaErrors >= 20, 'scenario v1: every frame must end in a quota error', { quotaErrors });
        expect(code === ERR.QUOTA_INSTR, 'scenario v1: error code should be quota-instructions', { code });
        expect(msg.text.includes('MGS_QUOTA') && msg.text.includes('instruction'),
          'scenario v1: message should carry the MGS_QUOTA instruction marker', msg);
        expect(ms20 < 2000, 'scenario v1: contained (one uncontained call was 544 ms)', { ms20 });
        result.scenarios.v1_repeated_anchored = {
          probe: 'rotate s:find/string.match/string.gsub of ^(a*a*c)^5a*a*d over (a^12c)^5a^12b, DEFAULT quota',
          quotaErrors, hostFrames, ms20, msPerFrame: ms20 / 20, lastErrorCode: code,
        };
      }

      // v2: the same shape WITHOUT the '^' anchor (every start position
      // is a start of the partition tree: E = 3). One uncontained call
      // measured 4.1 s.
      {
        restartWith([
          'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
          's = string.rep(string.rep("a", 12) .. "c", 5) .. string.rep("a", 12) .. "b"',
          'pat = string.rep("a*a*c", 5) .. "a*a*d"',
          'callbacks:add("frame", function()',
          '  return s:find(pat)',
          'end)',
        ].join('\n'));
        const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
        const ms20 = runFrames(20);
        const hostFrames = readGlobal('host_frames');
        const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore;
        const code = stat(STAT.LAST_ERROR_CODE);
        expect(hostFrames >= 20, 'scenario v2: frames must keep advancing', { hostFrames });
        expect(quotaErrors >= 20, 'scenario v2: every frame must end in a quota error', { quotaErrors });
        expect(code === ERR.QUOTA_INSTR, 'scenario v2: error code should be quota-instructions', { code });
        expect(ms20 < 2000, 'scenario v2: contained (one uncontained call was 4.1 s)', { ms20 });
        result.scenarios.v2_repeated_unanchored = {
          probe: 's:find((a*a*c)^5a*a*d) unanchored, DEFAULT quota',
          quotaErrors, hostFrames, ms20, msPerFrame: ms20 / 20, lastErrorCode: code,
        };
      }

      // v3: the load-time variant (R=14, k=6): the top-level chunk
      // builds the fixture and calls find — the load (50M/500 ms
      // budget) must FAIL contained, fast, and the host must stay
      // alive (a good load right after). Was rc 0 after 1443 ms.
      {
        const t0 = performance.now();
        const rc = restart([
          'local s = string.rep(string.rep("a", 14) .. "c", 5) .. string.rep("a", 14) .. "b"',
          'local pat = "^" .. string.rep("a*a*c", 5) .. "a*a*d"',
          'return s:find(pat)',
        ].join('\n'));
        const loadMs = performance.now() - t0;
        expect(rc === -4, 'scenario v3: the repeated-segment load must fail contained', { rc, loadMs });
        expect(loadMs < 2000,
          'scenario v3: the contained load must be fast (the estimator rejects before the matcher runs)',
          { loadMs });
        const code = stat(STAT.LAST_ERROR_CODE);
        expect(code === ERR.QUOTA_INSTR,
          'scenario v3: the load failure must classify as quota-instructions', { code });
        const msg = copyLastError();
        expect(msg.text.includes('MGS_QUOTA') && msg.text.includes('instruction'),
          'scenario v3: the message must carry the MGS_QUOTA instruction marker', msg);
        expect(load('v3_ok = 5') === 0,
          'scenario v3: a good load must succeed right after (host alive)');
        expect(readGlobal('v3_ok') === 5,
          'scenario v3: the good load must have actually run', { v3ok: readGlobal('v3_ok') });
        result.scenarios.v3_load_repeated = {
          probe: 'top-level s:find(^(a*a*c)^5a*a*d) with R=14/k=6 (load budget 50M/500 ms)',
          loadRc: rc, loadMs, lastErrorCode: code, goodLoadAfter: readGlobal('v3_ok'),
        };
      }

      // v4: gmatch on the unanchored v2 shape — the iterator's FIRST
      // call carries the full term (every start position), so the
      // per-frame first-iteration call must be rejected every frame.
      {
        restartWith([
          'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
          's = string.rep(string.rep("a", 12) .. "c", 5) .. string.rep("a", 12) .. "b"',
          'pat = string.rep("a*a*c", 5) .. "a*a*d"',
          'callbacks:add("frame", function()',
          '  local it = s:gmatch(pat)',
          '  return it()                 -- first iteration charges the full term',
          'end)',
        ].join('\n'));
        const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
        const ms20 = runFrames(20);
        const hostFrames = readGlobal('host_frames');
        const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore;
        const code = stat(STAT.LAST_ERROR_CODE);
        expect(hostFrames >= 20, 'scenario v4: frames must keep advancing', { hostFrames });
        expect(quotaErrors >= 20, 'scenario v4: every frame must end in a quota error', { quotaErrors });
        expect(code === ERR.QUOTA_INSTR, 'scenario v4: error code should be quota-instructions', { code });
        expect(ms20 < 2000, 'scenario v4: contained, fast', { ms20 });
        result.scenarios.v4_gmatch_repeated = {
          probe: 'first iteration of s:gmatch((a*a*c)^5a*a*d) per frame, DEFAULT quota',
          quotaErrors, hostFrames, ms20, msPerFrame: ms20 / 20, lastErrorCode: code,
        };
      }

      // v5: R/k variants + a distinct-segments control, rotating per
      // frame (built at load; every call must be rejected, including
      // the control — three DISTINCT dangerous segments, which the old
      // candidate product already contained and the instance model
      // must keep containing: 496^3 = 1.2e8 > 5M).
      {
        restartWith([
          'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
          'local function mk(R, k)',
          '  return string.rep(string.rep("a", R) .. "c", k - 1) .. string.rep("a", R) .. "b",',
          '      "^" .. string.rep("a*a*c", k - 1) .. "a*a*d"',
          'end',
          's1, p1 = mk(8, 5)             -- 225 x 45^4  = 9.2e8 > 5M',
          's2, p2 = mk(6, 6)             -- 168 x 28^5  = 2.9e9 > 5M',
          's3, p3 = mk(20, 3)            -- 693 x 231^2 = 3.7e7 > 5M',
          's4 = string.rep("a", 30) .. "c" .. string.rep("b", 30) .. "d" .. string.rep("e", 30) .. "f"',
          'p4 = "^" .. "a*a*c" .. "b*b*d" .. "e*e*g"   -- distinct: 496^3 = 1.2e8 > 5M',
          'callbacks:add("frame", function()',
          '  local v = (frame_n or 0) + 1',
          '  frame_n = v',
          '  local m = v % 4',
          '  if m == 1 then return s1:find(p1)',
          '  elseif m == 2 then return s2:find(p2)',
          '  elseif m == 3 then return s3:find(p3)',
          '  else return s4:find(p4) end',
          'end)',
        ].join('\n'));
        const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
        const ms20 = runFrames(20);
        const hostFrames = readGlobal('host_frames');
        const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore;
        const code = stat(STAT.LAST_ERROR_CODE);
        const frameN = readGlobal('frame_n');
        expect(hostFrames >= 20, 'scenario v5: frames must keep advancing', { hostFrames });
        expect(frameN >= 20, 'scenario v5: the probe callback must have run every frame', { frameN });
        expect(quotaErrors >= 20, 'scenario v5: every variant call must be rejected (quota error per frame)', { quotaErrors });
        expect(code === ERR.QUOTA_INSTR, 'scenario v5: error code should be quota-instructions', { code });
        expect(ms20 < 2000, 'scenario v5: contained, fast', { ms20 });
        result.scenarios.v5_rk_variants = {
          probe: 'rotate (R=8,k=5) (R=6,k=6) (R=20,k=3) repeated + distinct-segments control, DEFAULT quota',
          quotaErrors, hostFrames, frameN, ms20, msPerFrame: ms20 / 20, lastErrorCode: code,
        };
      }

      // v6: legitimate repeated-segment patterns keep passing with
      // exact results (fresh context, zero errors of any kind). The
      // per-instance factors stay small on matching shapes: the
      // repeated-match probe costs 18 x 6^2 = 648, the distinct-match
      // probe 15^3 = 3375, the date pattern over 100 dates
      // 2700 x 5 = 13500 — all far under the 5M frame budget, let
      // alone the 50M load budget the checks run under.
      {
        const rc = restart([
          'v6_checks = 0',
          'v6_failed = 0',
          'local function chk(cond)',
          '  v6_checks = v6_checks + 1',
          '  if not cond then v6_failed = v6_failed + 1 end',
          'end',
          // repeated segments that MATCH, at exact start/end
          'local rs = string.rep("aac", 3)',
          'local rp = "^" .. string.rep("a*a*c", 3) .. "$"',
          'local f1, f2 = rs:find(rp)',
          'chk(f1 == 1 and f2 == 9)',
          'chk(rs:match(rp) == rs)',
          // distinct sequential segments that MATCH (the closer is the
          // subject\'s own last byte, unlike v5\'s failing-suffix control)
          'local ds = string.rep("a", 4) .. "c" .. string.rep("b", 4) .. "d" .. string.rep("e", 4) .. "f"',
          'local dp = "^a*a*cb*b*de*e*f$"',
          'local d1, d2 = ds:find(dp)',
          'chk(d1 == 1 and d2 == #ds)',
          'chk(ds:match(dp) == ds)',
          // a small gmatch over a repeated-segment pattern
          'do',
          '  local gn = 0',
          '  local last',
          '  for w in rs:gmatch("a*a*c") do gn = gn + 1 last = w end',
          '  chk(gn == 3 and last == "aac")',
          'end',
          // a date pattern (two closing %d+ segments + one trailing)
          // over a moderate multi-date text: find/match/gsub exact
          'do',
          '  local parts = {}',
          '  for i = 1, 100 do',
          '    parts[i] = "2026-12-" .. string.format("%02d", (i - 1) % 28 + 1)',
          '  end',
          '  local dtext = table.concat(parts, " ")',
          '  local p1, p2 = dtext:find("(%d+)-(%d+)-(%d+)")',
          '  chk(p1 == 1 and p2 == 10)',
          '  local y, m, d = dtext:match("(%d+)-(%d+)-(%d+)")',
          '  chk(y == "2026" and m == "12" and d == "01")',
          '  local gsubbed, gcnt = dtext:gsub("(%d+)-(%d+)-(%d+)", "Y-M-D")',
          '  chk(gcnt == 100)',
          '  chk(gsubbed == ("Y-M-D "):rep(99) .. "Y-M-D")',
          'end',
        ].join('\n'));
        expect(rc === 0, 'scenario v6: the fidelity script should load', { rc });
        const checks = readGlobal('v6_checks');
        const failed = readGlobal('v6_failed');
        expect(failed === 0 && checks === 9,
          'scenario v6: every legitimate repeated-segment check must pass exactly',
          { checks, failed });
        const errors = stat(STAT.ERROR_COUNT);
        const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT);
        expect(errors === 0 && quotaErrors === 0,
          'scenario v6: a legitimate repeated-segment script must record zero errors',
          { errors, quotaErrors });
        result.scenarios.v6_legit_fidelity = {
          checks, failed, errorCount: errors, quotaErrorCount: quotaErrors,
        };
      }
    }

    // ---- w. FIX5: %f frontier blocker, full-width literal charge, analysis charge ----
    {
      // The FIX5 re-review findings, all at the DEFAULT quota unless noted:
      //
      // 1. %f was TRANSPARENT in the estimator, so a dangerous segment
      //    closed only by a frontier was never registered. The frontier is
      //    a zero-width assertion that FAILS at almost every partition
      //    endpoint — the matcher enumerates every split of the preceding
      //    quantified segment before giving up, exactly like
      //    %b/backreference/'$'. Measured before FIX5 (this machine,
      //    FIX4 build): anchored ^a*a*%f[%z] over a^4000 b 159.6 ms/frame
      //    (coordinator: 155-194 ms), unanchored over a^600 b 724 ms/call
      //    (coordinator: 801 ms), load-time over a^12000 b contained only
      //    at the delegated call's own exit after 1415 ms (coordinator:
      //    rc 0 after 1494 ms). The term for the anchored shape is
      //    binomial(4002,2) = 8,006,001 > 5M; unanchored E=3,
      //    binomial(603,3) ~= 36M; load (E=2 over R=12000)
      //    binomial(12002,2) ~= 72M > the 50M load budget.
      // 2. The literal/plain charge capped the needle width at
      //    min(plen,64), but lmemfind/the literal matcher compare up to
      //    the WHOLE needle at every candidate start: rep("a",10000).."b"
      //    over a homogeneous rep("a",100000) ran 344-372 ms/call at zero
      //    charge. The honest charge is F*plen/16 (here
      //    100000*10001/16 = 62.5M); no width cap, conservative worst
      //    case (a long needle that would actually match with a modest F
      //    can be rejected — w8 proves the passing side of that line).
      // 3. A pattern at the 16384-byte cap (rep(".*",8192)) cost the
      //    ESTIMATOR itself ~31 ms/frame (8192 items x 256 bytes x
      //    (32-byte bitmap AND + peak-snapshot memcpy per byte per item))
      //    while being charged ~plen/16, and repeated gmatch creation
      //    repeated the analysis uncharged. FIX5 charges plen*64 for
      //    every analysis (pre-checked: a budget that cannot pay for the
      //    estimator never burns it) and generation-tracks the bitmap
      //    work: an all-ones charset skips the AND, an unchanged
      //    intersection skips the snapshot memcpy — same instances,
      //    peaks and terms for every pattern (the a-w rows — and, since
      //    FIX6, the x rows — are the
      //    regression net; w7(i) must still match exactly and w8 checks
      //    exact results both sides of every new charge).

      // w1: anchored frontier, rotating find/match/gsub per frame. The
      // estimator must reject every call BEFORE the matcher runs (was
      // 159.6 ms/frame on this machine, the error only surfacing at the
      // post-delegation clock read).
      {
        restartWith([
          'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
          's = string.rep("a", 4000) .. "b"',
          'pat = "^a*a*%f[%z]"',
          'callbacks:add("frame", function()',
          '  local v = (frame_n or 0) + 1',
          '  frame_n = v',
          '  if v % 3 == 1 then',
          '    return s:find(pat)          -- anchored, count 2, binomial(4002,2) = 8,006,001 > 5M',
          '  elseif v % 3 == 2 then',
          '    return string.match(s, pat)',
          '  else',
          '    return string.gsub(s, pat, "x")',
          '  end',
          'end)',
        ].join('\n'));
        const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
        const ms20 = runFrames(20);
        const hostFrames = readGlobal('host_frames');
        const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore;
        const code = stat(STAT.LAST_ERROR_CODE);
        const msg = copyLastError();
        expect(hostFrames >= 20, 'scenario w1: frames must keep advancing', { hostFrames });
        expect(quotaErrors >= 20, 'scenario w1: every frame must end in a quota error', { quotaErrors });
        expect(code === ERR.QUOTA_INSTR, 'scenario w1: error code should be quota-instructions', { code });
        expect(msg.text.includes('MGS_QUOTA') && msg.text.includes('instruction'),
          'scenario w1: message should carry the MGS_QUOTA instruction marker', msg);
        expect(ms20 < 2000, 'scenario w1: contained ~instant (was 155-194 ms/frame)', { ms20 });
        result.scenarios.w1_frontier_anchored = {
          probe: 'rotate s:find/string.match/string.gsub of ^a*a*%f[%z] over a^4000 b, DEFAULT quota',
          quotaErrors, hostFrames, ms20, msPerFrame: ms20 / 20, lastErrorCode: code,
        };
      }

      // w2: the same shape WITHOUT the '^' anchor — every start position
      // multiplies the partition tree (E=3, binomial(603,3) ~= 36M).
      // One uncontained call measured 724 ms on this machine (801 ms in
      // the coordinator's re-review).
      {
        restartWith([
          'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
          's = string.rep("a", 600) .. "b"',
          'pat = "a*a*%f[%z]"',
          'callbacks:add("frame", function()',
          '  local v = (frame_n or 0) + 1',
          '  frame_n = v',
          '  if v % 2 == 1 then',
          '    return s:find(pat)',
          '  else',
          '    return string.match(s, pat)',
          '  end',
          'end)',
        ].join('\n'));
        const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
        const ms20 = runFrames(20);
        const hostFrames = readGlobal('host_frames');
        const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore;
        const code = stat(STAT.LAST_ERROR_CODE);
        expect(hostFrames >= 20, 'scenario w2: frames must keep advancing', { hostFrames });
        expect(quotaErrors >= 20, 'scenario w2: every frame must end in a quota error', { quotaErrors });
        expect(code === ERR.QUOTA_INSTR, 'scenario w2: error code should be quota-instructions', { code });
        expect(ms20 < 2000, 'scenario w2: contained (one uncontained call was ~800 ms)', { ms20 });
        result.scenarios.w2_frontier_unanchored = {
          probe: 'rotate s:find/string.match of a*a*%f[%z] over a^600 b (E=3), DEFAULT quota',
          quotaErrors, hostFrames, ms20, msPerFrame: ms20 / 20, lastErrorCode: code,
        };
      }

      // w3: the load-time variant (R=12000): the top-level chunk builds
      // the fixture and calls find — the load budget (50M/500 ms) must
      // reject it BEFORE the matcher runs (was contained only at the
      // delegated call's own exit after 1415 ms on this machine; rc 0
      // after 1494 ms in the coordinator's re-review), and the host must
      // stay alive (a good load right after).
      {
        const t0 = performance.now();
        const rc = restart([
          'local s = string.rep("a", 12000) .. "b"',
          'return s:find("^a*a*%f[%z]")',
        ].join('\n'));
        const loadMs = performance.now() - t0;
        expect(rc === -4, 'scenario w3: the frontier load must fail contained', { rc, loadMs });
        expect(loadMs < 2000,
          'scenario w3: the contained load must be fast (the estimator rejects before the matcher runs)',
          { loadMs });
        const code = stat(STAT.LAST_ERROR_CODE);
        expect(code === ERR.QUOTA_INSTR,
          'scenario w3: the load failure must classify as quota-instructions', { code });
        const msg = copyLastError();
        expect(msg.text.includes('MGS_QUOTA') && msg.text.includes('instruction'),
          'scenario w3: the message must carry the MGS_QUOTA instruction marker', msg);
        expect(load('w3_ok = 5') === 0,
          'scenario w3: a good load must succeed right after (host alive)');
        expect(readGlobal('w3_ok') === 5,
          'scenario w3: the good load must have actually run', { w3ok: readGlobal('w3_ok') });
        result.scenarios.w3_frontier_load = {
          probe: 'top-level s:find(^a*a*%f[%z]) with R=12000 (load budget 50M/500 ms)',
          loadRc: rc, loadMs, lastErrorCode: code, goodLoadAfter: readGlobal('w3_ok'),
        };
      }

      // w4: gmatch — (i) the iterator's FIRST call per frame carries the
      // full term (every start position), on the w2 shape; (ii) the lazy
      // quota-0-created iterator (scenario o's mechanics: SetQuota(0),
      // create at load, re-enable the default) must be contained at its
      // first ARMED iteration: the lazy analysis path pre-charges the
      // analysis, analyzes, and the first-iteration term then rejects
      // before the matcher runs.
      {
        restartWith([
          'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
          's = string.rep("a", 600) .. "b"',
          'pat = "a*a*%f[%z]"',
          'callbacks:add("frame", function()',
          '  local it = s:gmatch(pat)',
          '  return it()                 -- first iteration charges the full term',
          'end)',
        ].join('\n'));
        const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
        const ms20 = runFrames(20);
        const hostFrames = readGlobal('host_frames');
        const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore;
        const code = stat(STAT.LAST_ERROR_CODE);
        expect(hostFrames >= 20, 'scenario w4 (gmatch): frames must keep advancing', { hostFrames });
        expect(quotaErrors >= 20, 'scenario w4 (gmatch): every frame must end in a quota error', { quotaErrors });
        expect(code === ERR.QUOTA_INSTR, 'scenario w4 (gmatch): error code should be quota-instructions', { code });
        expect(ms20 < 2000, 'scenario w4 (gmatch): contained, fast', { ms20 });
        result.scenarios.w4_gmatch_frontier = {
          probe: 'first iteration of s:gmatch(a*a*%f[%z]) over a^600 b per frame, DEFAULT quota',
          quotaErrors, hostFrames, ms20, msPerFrame: ms20 / 20, lastErrorCode: code,
        };

        // (ii) lazy: created while the quota is disabled (no analysis, no
        // analysis charge at creation), first armed iteration contained.
        // FIX6 mechanics fix: restartWith used to load this WHOLE script
        // FIRST at the DEFAULT quota (mgs_script_restart re-applies Family
        // Mode defaults) and only then setQuota(0) — so the iterator was
        // actually analyzed AT CREATION (z never set) and the lazy path
        // was never exercised. Now the restart loads only the host_frames
        // placeholder, the quota is disabled BEFORE the iterator-creating
        // script loads, and the default is re-enabled before any frame:
        // the iterator is truly z-armed (the same ordering scenario o
        // already uses for its coroutine).
        restartWith(['callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)'],
          { instr: 0, mem: FAMILY.MEM });
        expect(load([
          's = string.rep("a", 600) .. "b"',
          'pat = "a*a*%f[%z]"',
          'it = s:gmatch(pat)           -- created while no limit is armed (z stays set)',
          'callbacks:add("frame", function() return it() end)',
        ].join('\n')) === 0,
          'scenario w4 (lazy): the iterator script should load while the quota is disabled');
        // No frame runs while the quota is disabled (the iterator must not
        // run uncontained); re-enable the default and arm the first call.
        expect(setQuota(FAMILY.INSTR, FAMILY.MEM) === 0,
          'scenario w4 (lazy): re-enabling the default quota should succeed');
        const quotaBefore2 = stat(STAT.QUOTA_ERROR_COUNT);
        const ms20b = runFrames(20);
        const hostFrames2 = readGlobal('host_frames');
        const quotaErrors2 = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore2;
        const code2 = stat(STAT.LAST_ERROR_CODE);
        expect(hostFrames2 >= 20, 'scenario w4 (lazy): frames must keep advancing', { hostFrames2 });
        expect(quotaErrors2 >= 20,
          'scenario w4 (lazy): every armed first iteration must be contained', { quotaErrors2 });
        expect(code2 === ERR.QUOTA_INSTR, 'scenario w4 (lazy): error code should be quota-instructions', { code2 });
        expect(ms20b < 2000, 'scenario w4 (lazy): contained, fast', { ms20b });
        result.scenarios.w4_gmatch_lazy_frontier = {
          probe: 'quota-0-created s:gmatch(a*a*%f[%z]) iterator, first armed iteration per frame',
          quotaErrors: quotaErrors2, hostFrames: hostFrames2, ms20: ms20b,
          msPerFrame: ms20b / 20, lastErrorCode: code2,
        };
      }

      // w5: quantifier/class/set variants of the frontier closer,
      // rotating per frame over s = a^4000 b. Arithmetic (anchored,
      // count 2): lazy ^a-a-%f[%z], greedy ^a+a+%f[%z] and the set form
      // ^[a]*[a]*%f[%z] all close a count-2 segment on the 4000-run,
      // term binomial(4002,2) = 8,006,001 > 5M; the class form
      // ^%a*%a*%f[%d] intersects to %a, whose run includes the trailing
      // b (R=4001, binomial(4003,2) = 8,010,003).
      {
        restartWith([
          'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
          's = string.rep("a", 4000) .. "b"',
          'callbacks:add("frame", function()',
          '  local v = (frame_n or 0) + 1',
          '  frame_n = v',
          '  local m = v % 4',
          '  if m == 1 then return s:find("^a-a-%f[%z]")',
          '  elseif m == 2 then return s:find("^a+a+%f[%z]")',
          '  elseif m == 3 then return s:find("^%a*%a*%f[%d]")',
          '  else return s:find("^[a]*[a]*%f[%z]") end',
          'end)',
        ].join('\n'));
        const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
        const ms20 = runFrames(20);
        const hostFrames = readGlobal('host_frames');
        const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore;
        const code = stat(STAT.LAST_ERROR_CODE);
        const frameN = readGlobal('frame_n');
        expect(hostFrames >= 20, 'scenario w5: frames must keep advancing', { hostFrames });
        expect(frameN >= 20, 'scenario w5: the probe callback must have run every frame', { frameN });
        expect(quotaErrors >= 20, 'scenario w5: every variant call must be rejected', { quotaErrors });
        expect(code === ERR.QUOTA_INSTR, 'scenario w5: error code should be quota-instructions', { code });
        expect(ms20 < 2000, 'scenario w5: contained, fast', { ms20 });
        result.scenarios.w5_frontier_variants = {
          probe: 'rotate ^a-a-%f[%z] / ^a+a+%f[%z] / ^%a*%a*%f[%d] / ^[a]*[a]*%f[%z] over a^4000 b',
          quotaErrors, hostFrames, frameN, ms20, msPerFrame: ms20 / 20, lastErrorCode: code,
        };
      }

      // w6: the full-width literal charge. s = a^100000,
      // needle = a^10000 .. "b" built at load; the frame callbacks rotate
      // plain find, pattern find, match, gsub and the gmatch first
      // iteration. lmemfind and the literal matcher compare up to the
      // WHOLE needle at every candidate start (F = 100000 candidates),
      // so the honest charge is 100000*10001/16 = 62,506,250 > 5M for
      // plain find and 100000*10001 = 1,000,100,000 for the pattern
      // variants since FIX7 (divisor 1) — every
      // variant must be rejected up front (was 344-372 ms per plain call
      // at zero charge; the pattern/gsub/gmatch variants of the same
      // shape measured up to ~1 s per call on this machine).
      {
        restartWith([
          'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
          'big = string.rep("a", 100000)',
          'needle = string.rep("a", 10000) .. "b"',
          'callbacks:add("frame", function()',
          '  local v = (frame_n or 0) + 1',
          '  frame_n = v',
          '  local m = v % 5',
          '  if m == 1 then return big:find(needle, 1, true)',
          '  elseif m == 2 then return big:find(needle)',
          '  elseif m == 3 then return string.match(big, needle)',
          '  elseif m == 4 then return string.gsub(big, needle, "x")',
          '  else local it = big:gmatch(needle) return it() end',
          'end)',
        ].join('\n'));
        const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
        const ms20 = runFrames(20);
        const hostFrames = readGlobal('host_frames');
        const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore;
        const code = stat(STAT.LAST_ERROR_CODE);
        expect(hostFrames >= 20, 'scenario w6: frames must keep advancing', { hostFrames });
        expect(quotaErrors >= 20, 'scenario w6: every variant must be rejected every frame', { quotaErrors });
        expect(code === ERR.QUOTA_INSTR, 'scenario w6: error code should be quota-instructions', { code });
        expect(ms20 < 2000, 'scenario w6: contained (was 344-372 ms per plain call, uncharged)', { ms20 });
        result.scenarios.w6_literal_full_width = {
          probe: 'rotate plain find / pattern find / match / gsub / gmatch-first of a^10000 b over a^100000',
          charge: 'plain 100000*10001/16 = 62,506,250; pattern 100000*10001 = 1,000,100,000; both > 5M',
          quotaErrors, hostFrames, ms20, msPerFrame: ms20 / 20, lastErrorCode: code,
        };
      }

      // w7: the pattern-cap / estimator-cost shape. pat = rep(".*",8192)
      // (16384 bytes, at the documented cap), tiny subject "abc".
      // (i) One find per frame: the charge is base + the 2,097,152-unit
      // analysis charge (FIX6: plen*128, raised from plen*64) + the FIX6
      // no-gate literal term (all items can-empty: no gate item, so
      // F = nEff = 3 and the term is 3*16384 = 49,152 since FIX7) + a linear term
      // of 0 — every call must SUCCEED with the exact result and be FAST
      // (the estimator's bitmap scan is generation-tracked AND, since
      // FIX6, 64-bit-word-wise with a superset skip; it alone cost ~31
      // ms/frame before FIX5, measured 31.2 ms/frame on this machine's
      // FIX4 build).
      // (ii) Repeated calls in one frame: the analysis charge must
      // exhaust the 5M budget in ~2 calls, and the later calls must
      // trip BEFORE analyzing (the pre-check) — the loop below is cut
      // mid-way by the quota error every frame, with bounded time.
      const W7_PAT = '.*'.repeat(8192);
      {
        restartWith([
          'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
          `pat = ${JSON.stringify(W7_PAT)}`,
          's = "abc"',
          'callbacks:add("frame", function()',
          '  local f1, f2 = s:find(pat)',
          '  w7_ok = (f1 == 1 and f2 == 3) and 1 or 0',
          'end)',
        ].join('\n'));
        const errBefore = stat(STAT.ERROR_COUNT);
        const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
        const ms20 = runFrames(20);
        const hostFrames = readGlobal('host_frames');
        const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore;
        const errors = stat(STAT.ERROR_COUNT) - errBefore;
        expect(hostFrames >= 20, 'scenario w7 (single): frames must keep advancing', { hostFrames });
        expect(readGlobal('w7_ok') === 1,
          'scenario w7 (single): the cap pattern must still match exactly 1..3', { w7ok: readGlobal('w7_ok') });
        expect(quotaErrors === 0 && errors === 0,
          'scenario w7 (single): one find per frame must fit the budget (analysis 2,097,152 + base ~1025 + literal 49,152 + term 0)',
          { quotaErrors, errors });
        expect(ms20 < 300,
          'scenario w7 (single): 20 cap-pattern finds must be fast (measured ~6.5 ms/frame after FIX5; the estimator alone was ~31 ms/frame before)',
          { ms20 });
        result.scenarios.w7_cap_single = {
          probe: 'one s:find(rep(".*",8192)) per frame over "abc", DEFAULT quota',
          analysisChargePerCall: 16384 * 128, ms20, msPerFrame: ms20 / 20,
          quotaErrors, errors, exactMatchOk: readGlobal('w7_ok'), hostFrames,
        };
      }
      {
        restartWith([
          'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
          `pat = ${JSON.stringify(W7_PAT)}`,
          's = "abc"',
          'callbacks:add("frame", function()',
          '  w7_loops = 0',
          '  for i = 1, 8 do             -- capped: the analysis charge exhausts 5M in ~2 calls',
          '    s:find(pat)',
          '    w7_loops = w7_loops + 1',
          '  end',
          'end)',
        ].join('\n'));
        const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
        const ms20 = runFrames(20);
        const hostFrames = readGlobal('host_frames');
        const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore;
        const code = stat(STAT.LAST_ERROR_CODE);
        const loops = readGlobal('w7_loops');
        expect(hostFrames >= 20, 'scenario w7 (loop): frames must keep advancing', { hostFrames });
        expect(quotaErrors >= 20, 'scenario w7 (loop): every frame must end in a quota error', { quotaErrors });
        expect(code === ERR.QUOTA_INSTR, 'scenario w7 (loop): error code should be quota-instructions', { code });
        expect(loops >= 1 && loops < 8,
          'scenario w7 (loop): the loop must be cut mid-way (analysis charge exhausts the budget in ~2 calls)',
          { loops });
        expect(ms20 < 2000, 'scenario w7 (loop): bounded — later calls trip before analyzing', { ms20 });
        result.scenarios.w7_cap_loop = {
          probe: 'up to 8 cap-pattern finds per frame until the quota error',
          quotaErrors, hostFrames, loopsPerFrame: loops, ms20, msPerFrame: ms20 / 20,
          lastErrorCode: code,
        };
      }

      // w8: fidelity on both sides of every new charge (fresh context,
      // zero errors of any kind, exact results). Frontier-legit: a
      // LEADING frontier keeps the word pattern linear (%f[%a]%a+ over
      // "  hello world" and the %f[%w]%w+ variant), a trailing segment
      // closed by a frontier charges ~binomial(R+2,2) and passes on
      // ordinary words (%a+%f[%A] over "hello "), a short anchored
      // partition closed by a frontier (^a*a*%f[%s] over "aaa "), and a
      // frontier gsub word shape. Literal-legit: a 5000-byte needle that
      // actually matches over a 5000-byte subject (plain charge
      // 5000*5000/16 = 1.56M, pattern charge 5000*5000 = 25M since
      // FIX7 — both < the 50M load budget, exact
      // 1..5000), and a long failing needle over a subject with zero
      // first-byte candidates (exact nil, plain AND pattern).
      {
        const rc = restart([
          'w8_checks = 0',
          'w8_failed = 0',
          'local function chk(cond)',
          '  w8_checks = w8_checks + 1',
          '  if not cond then w8_failed = w8_failed + 1 end',
          'end',
          // leading frontier: linear word patterns
          'do',
          '  local text = "  hello world"',
          '  local f1, f2 = text:find("%f[%a]%a+")',
          '  chk(f1 == 3 and f2 == 7)',
          '  chk(text:match("%f[%a]%a+") == "hello")',
          '  local words = {}',
          '  for w in text:gmatch("%f[%a]%a+") do words[#words + 1] = w end',
          '  chk(#words == 2 and words[1] == "hello" and words[2] == "world")',
          '  local fw1, fw2 = text:find("%f[%w]%w+")',
          '  chk(fw1 == 3 and fw2 == 7)',
          'end',
          // trailing segment closed by a frontier: charged, still cheap on words
          'do',
          '  local a, b = ("hello "):find("%a+%f[%A]")',
          '  chk(a == 1 and b == 5)',
          '  local c, d = ("aaa "):find("^a*a*%f[%s]")',
          '  chk(c == 1 and d == 3)',
          'end',
          // a frontier gsub word shape (capitalize), exact
          'do',
          '  local g, n = ("hello world"):gsub("%f[%w]%w", string.upper)',
          '  chk(g == "Hello World" and n == 2)',
          'end',
          // literal-legit: long matching needle, plain and pattern, exact
          'do',
          '  local hay = string.rep("a", 5000)',
          '  local needle = string.rep("a", 5000)',
          '  local p1, p2 = hay:find(needle, 1, true)',
          '  chk(p1 == 1 and p2 == 5000)',
          '  local q1, q2 = hay:find(needle)',
          '  chk(q1 == 1 and q2 == 5000)',
          'end',
          // literal-legit: long failing needle, zero candidates, exact nil
          'do',
          '  local hay = string.rep("x", 50000)',
          '  local needle = string.rep("a", 10000) .. "b"',
          '  chk(hay:find(needle, 1, true) == nil)',
          '  chk(hay:find(needle) == nil)',
          'end',
        ].join('\n'));
        expect(rc === 0, 'scenario w8: the fidelity script should load', { rc });
        const checks = readGlobal('w8_checks');
        const failed = readGlobal('w8_failed');
        expect(failed === 0 && checks === 11,
          'scenario w8: every frontier/literal fidelity check must pass exactly',
          { checks, failed });
        const errors = stat(STAT.ERROR_COUNT);
        const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT);
        expect(errors === 0 && quotaErrors === 0,
          'scenario w8: a legitimate frontier/literal script must record zero errors',
          { errors, quotaErrors });
        result.scenarios.w8_legit_fidelity = {
          checks, failed, errorCount: errors, quotaErrorCount: quotaErrors,
        };
      }
    }

    // ---- x. FIX6: literal+quantifier, subject cap, scan charge, estimator cost ----
    {
      // The FIX6 re-review findings, all at the DEFAULT quota unless noted,
      // host frames advancing, tight ms asserts (the pre-FIX6 numbers are
      // the coordinator's re-review measurements on the FIX5 build):
      //
      // 1. A long literal run behind a can-empty quantifier prefix escaped
      //    the literal scan (it fired only when the pattern had NO
      //    quantified items): big = rep("a",100000), pat =
      //    "b*"..rep("a",5000).."b" — the b* segment closes with runSum 0
      //    over the all-'a' subject (a 3-unit term) while every start
      //    recursively compares ~5000 literal items: 2.85 s per frame,
      //    11.4 s at load. The literal term now applies to every
      //    unanchored pattern over the GATE item (FIX6 at F*plen/4 =
      //    125M here; FIX7 at F*plen = 500.3M after the scaled-to-
      //    budget re-review — see scenario y); plain find keeps
      //    F*plen/16; gmatch pays the full
      //    first-iteration charge once per invocation (a serial in the
      //    engine context), so the match-then-failing-tail iterator trips
      //    up front in every later frame.
      // 2. Estimator subject scans: 8 distinct dangerous shapes over an
      //    unanchored z^8M subject = 246 ms of estimator scans per call.
      //    Subjects are now hard-capped at 1 MiB (rejected BEFORE any
      //    analysis/scan; plain find exempt), and every scan the analysis
      //    runs is charged extraScans*nEff/2, PRE-CHECKED inside the
      //    analyzer (a budget that cannot pay runs none at all).
      // 3. Estimator calibration: the charset cap patterns rep("[^a]*",
      //    3276).."[^a]" / rep("%a*",8192) (both 16384 B) looped at
      //    67 / 60 ms per frame — the 32-byte AND per byte per item (and
      //    the 256-iteration ctype class build per %class item) outran
      //    the plen*64 charge. The AND is 64-bit-word-wise with a
      //    superset skip, %class bitsets are cached per parse, and the
      //    charge is plen*128. Minor: table.sort's 3-element length
      //    sample was evadable (short strings at exactly 1, n/2, n — the
      //    walk now takes the max over ALL elements) and string.format
      //    %q walked escape-heavy megabytes at /16 (string args are /2
      //    when the format has a valid %q conversion).

      // x1: literal+quantifier frame. big = a^100000, pat = "b*"..a^5000.."b"
      // built at load; the frame callback rotates find/match/gsub and the
      // gmatch first iteration. Every call is rejected up front
      // (literalTerm = 100000*5003 = 500,300,000 > 5M since FIX7; the fcap
      // early-stop saturates it long before the count scan finishes).
      {
        restartWith([
          'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
          'big = string.rep("a", 100000)',
          'pat = "b*" .. string.rep("a", 5000) .. "b"',
          'callbacks:add("frame", function()',
          '  local v = (frame_n or 0) + 1',
          '  frame_n = v',
          '  local m = v % 4',
          '  if m == 1 then return big:find(pat)',
          '  elseif m == 2 then return string.match(big, pat)',
          '  elseif m == 3 then return string.gsub(big, pat, "x")',
          '  else local it = big:gmatch(pat) return it() end',
          'end)',
        ].join('\n'));
        const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
        const ms20 = runFrames(20);
        const hostFrames = readGlobal('host_frames');
        const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore;
        const code = stat(STAT.LAST_ERROR_CODE);
        const msg = copyLastError();
        expect(hostFrames >= 20, 'scenario x1: frames must keep advancing', { hostFrames });
        expect(quotaErrors >= 20, 'scenario x1: every frame must end in a quota error', { quotaErrors });
        expect(code === ERR.QUOTA_INSTR, 'scenario x1: error code should be quota-instructions', { code });
        expect(msg.text.includes('MGS_QUOTA') && msg.text.includes('instruction'),
          'scenario x1: message should carry the MGS_QUOTA instruction marker', msg);
        expect(ms20 < 2000, 'scenario x1: contained (was 2.85 s per frame)', { ms20 });
        result.scenarios.x1_literal_quantifier_frame = {
          probe: 'rotate find/match/gsub/gmatch-first of b*..a^5000..b over a^100000, DEFAULT quota',
          literalCharge: '100000 * 5003 = 500,300,000 > 5M (FIX7 divisor 1)',
          quotaErrors, hostFrames, ms20, msPerFrame: ms20 / 20, lastErrorCode: code,
        };
      }

      // x2: the load-time variant — the top-level find of the x1 shape in
      // the chunk. The charge (500.3M since FIX7) exceeds the 50M load budget, so the
      // load fails contained, fast, and the host stays alive (was 11.4 s).
      {
        const t0 = performance.now();
        const rc = restart([
          'local big = string.rep("a", 100000)',
          'local pat = "b*" .. string.rep("a", 5000) .. "b"',
          'return big:find(pat)',
        ].join('\n'));
        const loadMs = performance.now() - t0;
        expect(rc === -4, 'scenario x2: the literal+quantifier load must fail contained', { rc, loadMs });
        expect(loadMs < 2000,
          'scenario x2: the contained load must be fast (the estimator rejects before the matcher runs)',
          { loadMs });
        const code = stat(STAT.LAST_ERROR_CODE);
        expect(code === ERR.QUOTA_INSTR,
          'scenario x2: the load failure must classify as quota-instructions', { code });
        const msg = copyLastError();
        expect(msg.text.includes('MGS_QUOTA') && msg.text.includes('instruction'),
          'scenario x2: the message must carry the MGS_QUOTA instruction marker', msg);
        expect(load('x2_ok = 5') === 0,
          'scenario x2: a good load must succeed right after (host alive)');
        expect(readGlobal('x2_ok') === 5,
          'scenario x2: the good load must have actually run', { x2ok: readGlobal('x2_ok') });
        result.scenarios.x2_literal_quantifier_load = {
          probe: 'top-level find of b*..a^5000..b over a^100000 (load budget 50M/500 ms)',
          loadRc: rc, loadMs, lastErrorCode: code, goodLoadAfter: readGlobal('x2_ok'),
        };
      }

      // x3: the gmatch match-then-failing-tail shape. The iterator is
      // created and its FIRST iteration taken at load: the match is exact
      // (1..1001) and the c1 charge fits the 50M load budget. The frame
      // callback calls it() again — a NEW invocation (a fresh serial), so
      // the FIX6 per-invocation amortization re-charges c1 and trips up
      // front, before the failing tail scan (~0.9 s uncontained) can burn.
      // Fixture note (adjusted twice, and said so): the mandated
      // a^100000 tail would make c1 exceed the 50M LOAD budget, so the
      // load itself would fail before the first iteration ever ran.
      // FIX6 sized the tail to 30000 (c1 = 35000*5003/4 = 43.8M); at
      // the FIX7 divisor 1 that is 175M, again over the load budget,
      // so the needle is now a^1000 with the a^30000 tail kept:
      // c1 = 31000*1003 = 31,093,000 fits the load budget while still
      // sextupling the 5M frame budget, and the uncontained failing
      // tail scan is ~30M item steps (~170 ms) — the scenario's
      // intent (match at load, tail contained per frame) is preserved
      // exactly.
      {
        const x3Script = (skipLoadIteration) => [
          's3 = string.rep("a", 1000) .. "b" .. string.rep("a", 30000)',
          'p3 = "b*" .. string.rep("a", 1000) .. "b"',
          'it3 = s3:gmatch(p3)',
          ...(skipLoadIteration ? [] : [
            'local m = it3()             -- exact first match at load; c1 fits the load budget',
            'x3_len = m and #m or -1',
          ]),
          'callbacks:add("frame", function() return it3() end)',
        ];
        const rc = restart([
          'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
          ...x3Script(),
        ].join('\n'));
        expect(rc === 0, 'scenario x3: the gmatch-tail script should load', { rc });
        expect(readGlobal('x3_len') === 1001,
          'scenario x3: the first match at load must be exact (1..1001)',
          { x3len: readGlobal('x3_len') });
        const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
        const ms20 = runFrames(20);
        const hostFrames = readGlobal('host_frames');
        const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore;
        const code = stat(STAT.LAST_ERROR_CODE);
        expect(hostFrames >= 20, 'scenario x3: frames must keep advancing', { hostFrames });
        expect(quotaErrors >= 20,
          'scenario x3: the failing tail scan must trip on c1 every frame', { quotaErrors });
        expect(code === ERR.QUOTA_INSTR, 'scenario x3: error code should be quota-instructions', { code });
        expect(ms20 < 2000, 'scenario x3: contained, fast', { ms20 });
        result.scenarios.x3_gmatch_tail = {
          probe: 'gmatch of b*..a^1000..b over a^1000 b a^30000: first iteration at load, it() per frame',
          fixtureNote: 'needle a^1000, tail a^30000 (FIX7 divisor 1: the FIX6 fixture c1 = 175M would fail the load itself)',
          c1Charge: '4 + 31000*1003 = 31,093,004 (fits 50M load, trips 5M frame)',
          firstMatchLen: readGlobal('x3_len'),
          quotaErrors, hostFrames, ms20, msPerFrame: ms20 / 20, lastErrorCode: code,
        };

        // The lazy-true variant (the FIXED mechanics: quota 0 set before
        // creation, like w4(ii) now): the iterator is created unarmed and
        // its first ARMED iteration is contained 20/20 — the lazy analysis
        // path's F-count saturates through fcap and c1 trips.
        restartWith(['callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)'],
          { instr: 0, mem: FAMILY.MEM });
        expect(load([
          ...x3Script(true),
        ].join('\n')) === 0,
          'scenario x3 (lazy): the iterator script should load while the quota is disabled');
        expect(setQuota(FAMILY.INSTR, FAMILY.MEM) === 0,
          'scenario x3 (lazy): re-enabling the default quota should succeed');
        const quotaBefore2 = stat(STAT.QUOTA_ERROR_COUNT);
        const ms20b = runFrames(20);
        const hostFrames2 = readGlobal('host_frames');
        const quotaErrors2 = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore2;
        const code2 = stat(STAT.LAST_ERROR_CODE);
        expect(hostFrames2 >= 20, 'scenario x3 (lazy): frames must keep advancing', { hostFrames2 });
        expect(quotaErrors2 >= 20,
          'scenario x3 (lazy): the first armed iteration must be contained every frame', { quotaErrors2 });
        expect(code2 === ERR.QUOTA_INSTR, 'scenario x3 (lazy): error code should be quota-instructions', { code2 });
        expect(ms20b < 2000, 'scenario x3 (lazy): contained, fast', { ms20b });
        result.scenarios.x3_gmatch_tail_lazy = {
          probe: 'quota-0-created gmatch of the x3 shape, first armed iteration per frame',
          quotaErrors: quotaErrors2, hostFrames: hostFrames2, ms20: ms20b,
          msPerFrame: ms20b / 20, lastErrorCode: code2,
        };
      }

      // x4: pattern subject cap + estimator scan charge. 8 distinct
      // dangerous shapes: (a*a*c)(b*b*d)(e*e*f)(g*g*h)(i*i*j)(k*k*l)(m*m*n)
      // (o*o*p) — one analysis runs 8 shape scans + the literal gate count
      // = 9 subject scans. Over z^8000000 the subject cap rejects every
      // call BEFORE any analysis (instant; 8 shapes over an unanchored 8M
      // subject was 246 ms of estimator scans per call); over z^1048576
      // (exactly the cap, allowed) the scan charge (8 extra scans * 1MiB/2
      // = 4,194,304) cuts a find loop to ~1 call per frame, and a gmatch
      // creation loop pays it at every creation that runs the scans.
      {
        const pat8 = '(a*a*c)(b*b*d)(e*e*f)(g*g*h)(i*i*j)(k*k*l)(m*m*n)(o*o*p)';
        restartWith([
          'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
          'big = string.rep("z", 8000000)',
          `pat = ${JSON.stringify(pat8)}`,
          'callbacks:add("frame", function()',
          '  local v = (frame_n or 0) + 1',
          '  frame_n = v',
          '  local m = v % 4',
          '  if m == 1 then return big:find(pat)',
          '  elseif m == 2 then return string.match(big, pat)',
          '  elseif m == 3 then return string.gsub(big, pat, "x")',
          '  else return big:gmatch(pat) end   -- creation itself is over the cap',
          'end)',
        ].join('\n'));
        const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
        const ms20 = runFrames(20);
        const hostFrames = readGlobal('host_frames');
        const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore;
        const code = stat(STAT.LAST_ERROR_CODE);
        expect(hostFrames >= 20, 'scenario x4 (over-cap): frames must keep advancing', { hostFrames });
        expect(quotaErrors >= 20,
          'scenario x4 (over-cap): every call must be rejected by the subject cap', { quotaErrors });
        expect(code === ERR.QUOTA_INSTR, 'scenario x4 (over-cap): error code should be quota-instructions', { code });
        expect(ms20 < 2000, 'scenario x4 (over-cap): rejected before any analysis, instant', { ms20 });
        result.scenarios.x4_shapes_subject_cap = {
          probe: 'rotate find/match/gsub/gmatch-creation of the 8-shape pattern over z^8000000',
          quotaErrors, hostFrames, ms20, msPerFrame: ms20 / 20, lastErrorCode: code,
        };

        // Under the cap (z^1048576): a find loop per frame is cut by the
        // scan charge — one scan-paying find (~4.27M) fits, the second
        // trips inside the analyzer's scan pre-check BEFORE any scan runs.
        restartWith([
          'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
          'big = string.rep("z", 1048576)',
          `pat = ${JSON.stringify(pat8)}`,
          'callbacks:add("frame", function()',
          '  x4_loops = 0',
          '  for i = 1, 8 do             -- the scan charge cuts the loop',
          '    big:find(pat)',
          '    x4_loops = x4_loops + 1',
          '  end',
          'end)',
        ].join('\n'));
        const quotaBefore2 = stat(STAT.QUOTA_ERROR_COUNT);
        const ms20b = runFrames(20);
        const hostFrames2 = readGlobal('host_frames');
        const quotaErrors2 = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore2;
        const code2 = stat(STAT.LAST_ERROR_CODE);
        const loops = readGlobal('x4_loops');
        expect(hostFrames2 >= 20, 'scenario x4 (find loop): frames must keep advancing', { hostFrames2 });
        expect(quotaErrors2 >= 20, 'scenario x4 (find loop): every frame must end in a quota error', { quotaErrors2 });
        expect(code2 === ERR.QUOTA_INSTR, 'scenario x4 (find loop): error code should be quota-instructions', { code2 });
        expect(loops >= 1 && loops < 8,
          'scenario x4 (find loop): the loop must be cut mid-way (one scan-paying find fits, the second trips)',
          { loops });
        expect(ms20b < 2000, 'scenario x4 (find loop): bounded ms', { ms20b });
        result.scenarios.x4_shapes_find_loop = {
          probe: 'loop find of the 8-shape pattern over z^1048576 until the quota error',
          loopsPerFrame: loops, quotaErrors: quotaErrors2, hostFrames: hostFrames2,
          ms20: ms20b, msPerFrame: ms20b / 20, lastErrorCode: code2,
        };

        // And a gmatch creation loop over the same subject: the FIRST
        // creation pays base+analysis+scanCharge; later creations in the
        // frame find the scan pre-check saturated (their c1 saturates, no
        // scans run) and pay only base+analysis until the pre-check trips
        // — the loop is bounded and a quota error ends every frame.
        restartWith([
          'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
          'big = string.rep("z", 1048576)',
          `pat = ${JSON.stringify(pat8)}`,
          'callbacks:add("frame", function()',
          '  x4_creations = 0',
          '  for i = 1, 16 do            -- creation pays the scan charge (first) / analysis (rest)',
          '    big:gmatch(pat)',
          '    x4_creations = x4_creations + 1',
          '  end',
          'end)',
        ].join('\n'));
        const quotaBefore3 = stat(STAT.QUOTA_ERROR_COUNT);
        const ms20c = runFrames(20);
        const hostFrames3 = readGlobal('host_frames');
        const quotaErrors3 = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore3;
        const code3 = stat(STAT.LAST_ERROR_CODE);
        const creations = readGlobal('x4_creations');
        expect(hostFrames3 >= 20, 'scenario x4 (creation loop): frames must keep advancing', { hostFrames3 });
        expect(quotaErrors3 >= 20, 'scenario x4 (creation loop): every frame must end in a quota error', { quotaErrors3 });
        expect(code3 === ERR.QUOTA_INSTR, 'scenario x4 (creation loop): error code should be quota-instructions', { code3 });
        expect(creations >= 1 && creations < 16,
          'scenario x4 (creation loop): the loop must be cut mid-way', { creations });
        expect(ms20c < 2000, 'scenario x4 (creation loop): bounded ms', { ms20c });
        result.scenarios.x4_shapes_creation_loop = {
          probe: 'loop gmatch creation of the 8-shape pattern over z^1048576 until the quota error',
          creationsPerFrame: creations, quotaErrors: quotaErrors3, hostFrames: hostFrames3,
          ms20: ms20c, msPerFrame: ms20c / 20, lastErrorCode: code3,
        };
      }

      // x5: charset cap patterns — the estimator-cost fix. patA =
      // rep("[^a]*",3276).."[^a]" (16384 B, exactly at the cap), patB =
      // rep("%a*",5461) (16383 B — the closest all-can-empty class
      // pattern under the cap: "%a*" is 3 bytes per item, so the
      // re-review's stated rep("%a*",8192) would be 24576 B, over the
      // 16384-byte pattern cap and correctly rejected by it; the fixture
      // is adjusted to sit at the cap like patA). Phase 1: ONE find per
      // frame, rotating patA over "aaa" (zero runs of the complement set
      // — the mandatory [^a] cannot match 'a', exact nil) and patB over
      // "123" (no gate item — every item can match empty — exact EMPTY
      // match 1..0): 0 errors, exact results, fast (the 64-bit-word AND
      // with the superset skip and the per-parse class cache must keep
      // the estimator in the ~ms range; the FIX5 build measured 67 ms
      // per call on the patA shape, ~60 ms on the class shape).
      {
        const patA = '[^a]*'.repeat(3276) + '[^a]';
        const patB = '%a*'.repeat(5461);
        restartWith([
          'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
          `pa = ${JSON.stringify(patA)}`,
          `pb = ${JSON.stringify(patB)}`,
          'sa = "aaa"',
          'sb = "123"',
          'callbacks:add("frame", function()',
          '  local v = (frame_n or 0) + 1',
          '  frame_n = v',
          '  if v % 2 == 1 then',
          '    x5_res = (sa:find(pa) == nil) and 1 or 0      -- exact nil',
          '  else',
          '    local f1, f2 = sb:find(pb)',
          '    x5_res = (f1 == 1 and f2 == 0) and 1 or 0    -- exact empty match 1..0',
          '  end',
          'end)',
        ].join('\n'));
        const errBefore = stat(STAT.ERROR_COUNT);
        const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
        const ms20 = runFrames(20);
        const hostFrames = readGlobal('host_frames');
        const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore;
        const errors = stat(STAT.ERROR_COUNT) - errBefore;
        expect(hostFrames >= 20, 'scenario x5 (single): frames must keep advancing', { hostFrames });
        expect(readGlobal('x5_res') === 1,
          'scenario x5 (single): the charset cap patterns must match exactly (nil / empty 1..0)',
          { x5res: readGlobal('x5_res') });
        expect(quotaErrors === 0 && errors === 0,
          'scenario x5 (single): one find per frame must fit the budget (analysis 2,097,152 + base ~1025)',
          { quotaErrors, errors });
        expect(ms20 < 300,
          'scenario x5 (single): 20 charset-cap finds must be fast (the estimator was 67 / 60 ms per call pre-FIX6)',
          { ms20 });
        result.scenarios.x5_charset_cap_single = {
          probe: 'rotate rep("[^a]*",3276).."[^a]" over "aaa" (nil) and rep("%a*",5461) over "123" (1..0), one find per frame',
          fixtureNote: 'patB is 5461x "%a*" = 16383 B ("%a*" is 3 bytes/item — 8192 items would be 24576 B, over the pattern cap)',
          analysisChargePerCall: 16384 * 128, ms20, msPerFrame: ms20 / 20,
          quotaErrors, errors, exactOk: readGlobal('x5_res'), hostFrames,
        };

        // Phase 2: a loop of up to 8 finds rotating the two patterns per
        // frame — the ~2.1M charge per call (analysis 2,097,152 + the
        // FIX6 terms) cuts it at ~2 calls every frame.
        restartWith([
          'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
          `pa = ${JSON.stringify(patA)}`,
          `pb = ${JSON.stringify(patB)}`,
          'sa = "aaa"',
          'sb = "123"',
          'callbacks:add("frame", function()',
          '  x5_loops = 0',
          '  for i = 1, 8 do',
          '    if i % 2 == 1 then sa:find(pa) else sb:find(pb) end',
          '    x5_loops = x5_loops + 1',
          '  end',
          'end)',
        ].join('\n'));
        const quotaBefore2 = stat(STAT.QUOTA_ERROR_COUNT);
        const ms20b = runFrames(20);
        const hostFrames2 = readGlobal('host_frames');
        const quotaErrors2 = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore2;
        const code2 = stat(STAT.LAST_ERROR_CODE);
        const loops = readGlobal('x5_loops');
        expect(hostFrames2 >= 20, 'scenario x5 (loop): frames must keep advancing', { hostFrames2 });
        expect(quotaErrors2 >= 20, 'scenario x5 (loop): every frame must end in a quota error', { quotaErrors2 });
        expect(code2 === ERR.QUOTA_INSTR, 'scenario x5 (loop): error code should be quota-instructions', { code2 });
        expect(loops >= 1 && loops < 8,
          'scenario x5 (loop): the loop must be cut mid-way (~2 calls fit the 5M budget)',
          { loops });
        expect(ms20b < 2000, 'scenario x5 (loop): bounded — later calls trip before analyzing', { ms20b });
        result.scenarios.x5_charset_cap_loop = {
          probe: 'up to 8 charset-cap finds per frame until the quota error',
          loopsPerFrame: loops, quotaErrors: quotaErrors2, hostFrames: hostFrames2,
          ms20: ms20b, msPerFrame: ms20b / 20, lastErrorCode: code2,
        };
      }

      // x6: sort sample evasion + format %q. (a) A 5000-element table with
      // SHORT strings at exactly the old sample indices (1, 2, n/2, n) and
      // 256-byte common-prefix strings everywhere else: the old 3-element
      // sample charged cmps-only while every comparison memcmp'd through
      // 255 common bytes; the all-elements maxLen walk (early stop at the
      // 256 clamp) must cut a sort loop every frame. (b) A
      // format("%q", rep("\1a",500000)) loop per frame: string args are
      // charged /2 when the format has a valid %q conversion, so the
      // per-byte escape walk is contained.
      {
        restartWith([
          'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
          'local pref = string.rep("c", 255)',
          'big = {}',
          'for i = 1, 5000 do',
          '  if i == 1 or i == 2 or i == 2500 or i == 5000 then big[i] = tostring(i)',
          '  else big[i] = pref .. string.char(33 + (i % 90)) end',
          'end',
          'callbacks:add("frame", function()',
          '  while true do table.sort(big) end',
          'end)',
        ].join('\n'));
        const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
        const ms20 = runFrames(20);
        const hostFrames = readGlobal('host_frames');
        const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore;
        const code = stat(STAT.LAST_ERROR_CODE);
        expect(hostFrames >= 20, 'scenario x6 (sort): frames must keep advancing', { hostFrames });
        expect(quotaErrors >= 20, 'scenario x6 (sort): every frame must end in a quota error', { quotaErrors });
        expect(code === ERR.QUOTA_INSTR, 'scenario x6 (sort): error code should be quota-instructions', { code });
        expect(ms20 < 2000, 'scenario x6 (sort): contained (the old sample let the loop run at cmps-only charge)', { ms20 });
        result.scenarios.x6_sort_evasion = {
          probe: 'while true do table.sort(5000 els: short at 1/2/n/2/n, 256B common-prefix elsewhere) end',
          quotaErrors, hostFrames, ms20, msPerFrame: ms20 / 20, lastErrorCode: code,
        };

        restartWith([
          'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
          'qarg = string.rep("\\1a", 500000)',
          'callbacks:add("frame", function()',
          '  while true do string.format("%q", qarg) end',
          'end)',
        ].join('\n'));
        const quotaBefore2 = stat(STAT.QUOTA_ERROR_COUNT);
        const ms20b = runFrames(20);
        const hostFrames2 = readGlobal('host_frames');
        const quotaErrors2 = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore2;
        const code2 = stat(STAT.LAST_ERROR_CODE);
        expect(hostFrames2 >= 20, 'scenario x6 (format %q): frames must keep advancing', { hostFrames2 });
        expect(quotaErrors2 >= 20, 'scenario x6 (format %q): every frame must end in a quota error', { quotaErrors2 });
        expect(ms20b < 2000, 'scenario x6 (format %q): contained by the /2 string-arg charge', { ms20b });
        result.scenarios.x6_format_q = {
          probe: 'while true do string.format("%q", rep("\\1a",500000)) end',
          quotaErrors: quotaErrors2, hostFrames: hostFrames2, ms20: ms20b,
          msPerFrame: ms20b / 20, lastErrorCode: code2,
        };
      }

      // x7: FIX6 fidelity (fresh context, zero errors of any kind, exact
      // results on every new charge): small b*+needle find/match/gsub/
      // gmatch; the anchored ^b*+a^5000 needle over its exact match; the
      // 8-shape pattern exact on a small matching subject; complement-set
      // and class shapes exact on words; a sort of long common-prefix
      // strings in exact order; %q exact with control-byte escapes; a
      // gmatch %a+ walk over ~128 KiB with the exact match count (the
      // per-invocation c1 amortization keeps it cheap — one c1 plus
      // 32768 per-start iterations); and a pattern find over a subject
      // just under the 1 MiB cap (800002 bytes, charge ~450k, fits the
      // load budget with two orders of magnitude to spare).
      {
        const rc = restart([
          'x7_checks = 0',
          'x7_failed = 0',
          'local function chk(cond)',
          '  x7_checks = x7_checks + 1',
          '  if not cond then x7_failed = x7_failed + 1 end',
          'end',
          // small b*+needle: find/match/gsub/gmatch exact
          'do',
          '  local s = "xxabcxx"',
          '  local p = "b*" .. "abc"',
          '  local f1, f2 = s:find(p)',
          '  chk(f1 == 3 and f2 == 5)',
          '  chk(s:match(p) == "abc")',
          '  local g, n = s:gsub(p, "X")',
          '  chk(g == "xxXxx" and n == 1)',
          '  local cnt = 0',
          '  for m in s:gmatch(p) do cnt = cnt + 1 end',
          '  chk(cnt == 1)',
          'end',
          // anchored ^b* + the a^5000 needle over its exact match
          'do',
          '  local s = string.rep("a", 5000) .. "b"',
          '  local p = "^b*" .. string.rep("a", 5000) .. "b"',
          '  local f1, f2 = s:find(p)',
          '  chk(f1 == 1 and f2 == 5001)',
          '  chk(s:match(p) == s)',
          'end',
          // the 8-shape pattern exact on a small matching subject (the
          // groups are captures: match returns them — assert exactly)
          'do',
          '  local s = "cdfhjlnp"',
          '  local p = "(a*a*c)(b*b*d)(e*e*f)(g*g*h)(i*i*j)(k*k*l)(m*m*n)(o*o*p)"',
          '  local f1, f2 = s:find(p)',
          '  chk(f1 == 1 and f2 == 8)',
          '  local cm = {s:match(p)}',
          '  chk(#cm == 8 and table.concat(cm) == s)',
          'end',
          // complement-set / class shapes exact on words
          'do',
          '  chk(string.match("haystack", "[^a]*") == "h")',
          '  chk(string.match("haystack", "[^a]+") == "h")',
          '  local e1, e2 = ("  hi"):find("%a*")',
          '  chk(e1 == 1 and e2 == 0)',
          '  chk(string.match("hey", "%a+") == "hey")',
          // set elements accumulate through the per-parse class cache:
          // [a%d] / [%d%a] / [^%d] must keep every element (coordinator
          // audit: the first cache version overwrote prior elements)
          '  chk(string.match("a1b2", "[a%d]+") == "a1")',
          '  chk(string.match("1a2b", "[%d%a]+") == "1a2b")',
          '  chk(string.match("12ab", "[^%d]+") == "ab")',
          'end',
          // sort of long common-prefix strings: exact order
          'do',
          '  local pref = string.rep("p", 100)',
          '  local t = {}',
          '  for i = 1, 20 do t[i] = pref .. string.char(65 + (23 * i) % 26) end',
          '  table.sort(t)',
          '  local ok = true',
          '  for i = 2, 20 do ok = ok and t[i - 1] <= t[i] end',
          '  chk(ok and #t[1] == 101)',
          'end',
          // %q exact with control-byte escapes
          'chk(string.format("%q", "\\1a\\2") == "\\"\\\\1a\\\\2\\"")',
          // gmatch %a+ over ~128 KiB: the per-invocation c1 amortization
          'do',
          '  local t = string.rep("x y ", 16384)',
          '  local n = 0',
          '  for w in t:gmatch("%a+") do n = n + 1 end',
          '  chk(n == 32768)',
          'end',
          // pattern find just under the 1 MiB subject cap
          'do',
          '  local s = string.rep("x ", 400000) .. "42"',
          '  chk(#s == 800002)',
          '  local f1, f2 = s:find("%d+")',
          '  chk(f1 == 800001 and f2 == 800002)',
          '  chk(s:match("%d+") == "42")',
          'end',
        ].join('\n'));
        expect(rc === 0, 'scenario x7: the fidelity script should load', { rc });
        const checks = readGlobal('x7_checks');
        const failed = readGlobal('x7_failed');
        expect(failed === 0 && checks === 21,
          'scenario x7: every FIX6 fidelity check must pass exactly',
          { checks, failed });
        const errors = stat(STAT.ERROR_COUNT);
        const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT);
        expect(errors === 0 && quotaErrors === 0,
          'scenario x7: a legitimate FIX6 script must record zero errors',
          { errors, quotaErrors });
        result.scenarios.x7_legit_fidelity = {
          checks, failed, errorCount: errors, quotaErrorCount: quotaErrors,
        };
      }
    }


    // ---- y. FIX7: scaled-to-budget literal calibration (divisor 1) ----
    {
      // The FIX7 re-review HOLD: at the FIX6 divisor /4 an attacker
      // scales the literal shape TO the budget — F*plen just under 4x
      // the budget charges just under the budget and burns F*plen
      // recursive item steps: 120-177 ms per frame, 1469 ms at load
      // (deadlines 50/500 ms). At divisor /1 the same sizing buys the
      // most matcher work a fitting charge can buy: subject a^100000
      // (F = 100000, gate = first mandatory 'a'), needle sized so the
      // literal charge is ~90-95% of the budget. Zero quota errors is
      // itself the deadline proof — the pattern wrappers force a
      // post-delegation clock read, so a >50 ms frame or >500 ms load
      // would surface as a quota time error. Variants b? / b- / (b*)
      // (can-empty quantifier / lazy / capture-wrapped star) plus b*,
      // operations find/match/gsub, frame and load.

      // y1: frame scaled. plen 45/45/47/45, literal 4.5M/4.5M/4.7M/
      // 4.5M; + analysis plen*128 + scanCharge 50000 + base ~6253, all
      // < 5M. Real work ~4.3M item steps per frame (~25 ms expected).
      {
        restartWith([
          'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
          'big = string.rep("a", 100000)',
          'pats = { "b?" .. string.rep("a", 42) .. "b",'
          + ' "b-" .. string.rep("a", 42) .. "b",'
          + ' "(b*)" .. string.rep("a", 42) .. "b",'
          + ' "b*" .. string.rep("a", 42) .. "b" }',
          'y_exact = 0',
          'callbacks:add("frame", function()',
          '  local v = (frame_n or 0) + 1',
          '  frame_n = v',
          '  local pat = pats[(v - 1) % 4 + 1]',
          '  local op = (v - 1) % 3',
          '  if op == 0 then',
          '    if big:find(pat) == nil then y_exact = y_exact + 1 end',
          '  elseif op == 1 then',
          '    if string.match(big, pat) == nil then y_exact = y_exact + 1 end',
          '  else',
          '    local g, n = string.gsub(big, pat, "x")',
          '    if n == 0 and #g == 100000 then y_exact = y_exact + 1 end',
          '  end',
          'end)',
        ].join('\n'));
        const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
        const errBefore = stat(STAT.ERROR_COUNT);
        const ms20 = runFrames(20);
        const hostFrames = readGlobal('host_frames');
        const exact = readGlobal('y_exact');
        const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore;
        const errors = stat(STAT.ERROR_COUNT) - errBefore;
        expect(hostFrames >= 20, 'scenario y1: frames must keep advancing', { hostFrames });
        expect(exact === 20, 'scenario y1: every scaled call must return the exact nil/0 result', { exact });
        expect(quotaErrors === 0 && errors === 0,
          'scenario y1: a scaled-to-budget call must fit the frame budget AND deadline (was 120-177 ms/frame at /4)',
          { quotaErrors, errors });
        expect(ms20 < 1000, 'scenario y1: inside the 50 ms/frame deadline', { ms20 });
        result.scenarios.y1_scaled_frame = {
          probe: 'rotate b?/b-/(b*)/b* .. a^42 .. b over a^100000, find/match/gsub, DEFAULT quota',
          literalCharge: '100000*45 = 4,500,000 ((b*) 100000*47 = 4,700,000) of 5M',
          exact, quotaErrors, errors, hostFrames, ms20, msPerFrame: ms20 / 20,
        };
      }

      // y2: load scaled. Three top-level loads, one per op, rotating
      // the mandated variants; plen 453/453/455, literal 45.3M/45.3M/
      // 45.5M + analysis ~58k + scan 50k + base + rep charges < 50M.
      // Real work ~45M item steps per load (~260 ms expected).
      {
        const loads = [
          ['find', 'b?', 'y2_ok = (big:find(pat) == nil) and 1 or 0'],
          ['match', 'b-', 'y2_ok = (string.match(big, pat) == nil) and 1 or 0'],
          ['gsub', '(b*)', 'local g, n = string.gsub(big, pat, "x") y2_ok = (n == 0 and #g == 100000) and 1 or 0'],
        ];
        const y2 = {};
        for (const [op, prefix, tail] of loads) {
          const patExpr = prefix === '(b*)'
            ? '"(b*)" .. string.rep("a", 450) .. "b"'
            : `"${prefix}" .. string.rep("a", 450) .. "b"`;
          const t0 = performance.now();
          const rc = restart([
            'local big = string.rep("a", 100000)',
            `local pat = ${patExpr}`,
            tail,
          ].join('\n'));
          const loadMs = performance.now() - t0;
          const ok = readGlobal('y2_ok');
          expect(rc === 0, `scenario y2 (${op}): the scaled load must fit the load budget`, { rc, loadMs });
          expect(ok === 1, `scenario y2 (${op}): exact nil/0 result`, { ok });
          expect(loadMs < 500,
            `scenario y2 (${op}): inside the 500 ms load deadline (was 1469 ms at /4)`,
            { loadMs });
          y2[op] = { variant: prefix, loadRc: rc, loadMs, exact: ok };
        }
        expect(load('y2_after = 5') === 0,
          'scenario y2: a good load must succeed right after (host alive)');
        result.scenarios.y2_scaled_load = {
          probe: 'top-level find(b?)/match(b-)/gsub((b*)) of prefix..a^450..b over a^100000 (load budget 50M/500 ms)',
          literalCharge: '100000*453 = 45,300,000 ((b*) 100000*455 = 45,500,000) of 50M',
          loads: y2,
        };
      }
    }


    // ---- z. FIX8: expanded-width literal charge (W) ----
    {
      // The FIX8 re-review HOLD: the literal term charged the PATTERN
      // bytes, but a backreference re-matches its whole capture at
      // every start, so the per-attempt compare width is the EXPANDED
      // width W = plenEff + the bounded (maximum) length of every
      // backreference item's capture (saturating; a variable /
      // position / unclosed / unknown capture adds 0 — the segment
      // model already charges variable captures, and invalid
      // backrefs error cheaply in stock Lua on first reach). The
      // probe: subject a^80000, pattern "("..a^295..")"..("%1"):rep
      // (147).."b" — plen 592, gate = first 'a', F = 80000: F*plen =
      // 47,360,000 fits the 50M load budget, but the matcher
      // memcmp-compares up to 295 bytes per %1 at every start —
      // measured 1124 ms at load (deadline 500 ms). W = 592 +
      // 147*295 = 43,957 charges F*W = 3,516,560,000 and the
      // precharge rejects before the matcher runs. No-backref
      // patterns keep W = plenEff exactly, so every FIX7 charge is
      // unchanged. Containment in frames and at load, the scaled
      // fitting shapes as the calibration pin, discriminating
      // variants, and legitimate backref fidelity.

      // z1: frame containment, the original shape. Every call is
      // rejected up front (fcap = 5M/43,957 + 1 = 114: the candidate
      // count scan saturates almost immediately).
      {
        restartWith([
          'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
          'big = string.rep("a", 80000)',
          'pat = "(" .. string.rep("a", 295) .. ")" .. ("%1"):rep(147) .. "b"',
          'z_exact = 0',
          'callbacks:add("frame", function()',
          '  local v = (frame_n or 0) + 1',
          '  frame_n = v',
          '  local op = (v - 1) % 3',
          '  if op == 0 then',
          '    if big:find(pat) == nil then z_exact = z_exact + 1 end',
          '  elseif op == 1 then',
          '    if string.match(big, pat) == nil then z_exact = z_exact + 1 end',
          '  else',
          '    local g, n = string.gsub(big, pat, "x")',
          '    if n == 0 and #g == 80000 then z_exact = z_exact + 1 end',
          '  end',
          'end)',
        ].join('\n'));
        const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
        const errBefore = stat(STAT.ERROR_COUNT);
        const ms20 = runFrames(20);
        const hostFrames = readGlobal('host_frames');
        const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore;
        const errors = stat(STAT.ERROR_COUNT) - errBefore;
        const code = stat(STAT.LAST_ERROR_CODE);
        expect(hostFrames >= 20, 'scenario z1: frames must keep advancing', { hostFrames });
        expect(quotaErrors === 20,
          'scenario z1: every frame must end in a quota error (20/20)', { quotaErrors });
        expect(errors === 20, 'scenario z1: 20 quota errors / 20 frames', { errors });
        expect(code === ERR.QUOTA_INSTR, 'scenario z1: error code should be quota-instructions', { code });
        expect(ms20 < 1000,
          'scenario z1: contained fast (the expanded charge rejects before the matcher runs)',
          { ms20 });
        result.scenarios.z1_expanded_frame = {
          probe: 'rotate find/match/gsub of (a^295)%1x147b over a^80000, DEFAULT quota',
          charge: 'W = 592 + 147*295 = 43,957; F*W = 80,000*43,957 = 3,516,560,000 > 5M',
          quotaErrors, errors, hostFrames, ms20, msPerFrame: ms20 / 20, lastErrorCode: code,
        };
      }

      // z2: frame scaled-to-budget FITTING (the calibration pin).
      // Subject a^10000, pattern (a^20)%1x20b: plen 63,
      // W = 63 + 20*20 = 463, F*W = 10,000*463 = 4,630,000 < 5M
      // (+ analysis 63*128 = 8,064 + base 10,000/16 + 63/16 + 1 = 629;
      // no segment term — the pattern has no quantified items — and no
      // scan charge: only the gate count scan runs, covered by the
      // base). The most matcher work an EXPANDED fitting charge can
      // buy: ~10,000 starts x ~421 compare steps ≈ 4.2M steps per
      // frame (~24 ms expected). Zero quota errors is the deadline
      // proof — the pattern wrappers force a post-delegation clock
      // read, so a >50 ms frame would surface as a quota time error.
      {
        restartWith([
          'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
          'big = string.rep("a", 10000)',
          'pat = "(" .. string.rep("a", 20) .. ")" .. ("%1"):rep(20) .. "b"',
          'z_exact = 0',
          'callbacks:add("frame", function()',
          '  local v = (frame_n or 0) + 1',
          '  frame_n = v',
          '  local op = (v - 1) % 3',
          '  if op == 0 then',
          '    if big:find(pat) == nil then z_exact = z_exact + 1 end',
          '  elseif op == 1 then',
          '    if string.match(big, pat) == nil then z_exact = z_exact + 1 end',
          '  else',
          '    local g, n = string.gsub(big, pat, "x")',
          '    if n == 0 and #g == 10000 then z_exact = z_exact + 1 end',
          '  end',
          'end)',
        ].join('\n'));
        const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
        const errBefore = stat(STAT.ERROR_COUNT);
        const ms20 = runFrames(20);
        const hostFrames = readGlobal('host_frames');
        const exact = readGlobal('z_exact');
        const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore;
        const errors = stat(STAT.ERROR_COUNT) - errBefore;
        expect(hostFrames >= 20, 'scenario z2: frames must keep advancing', { hostFrames });
        expect(exact === 20, 'scenario z2: every scaled call must return the exact nil/0 result', { exact });
        expect(quotaErrors === 0 && errors === 0,
          'scenario z2: a scaled-to-budget expanded call must fit the frame budget AND deadline',
          { quotaErrors, errors });
        expect(ms20 < 1000, 'scenario z2: inside the 50 ms/frame deadline', { ms20 });
        result.scenarios.z2_scaled_frame = {
          probe: 'rotate find/match/gsub of (a^20)%1x20b over a^10000, DEFAULT quota',
          charge: 'W = 63 + 20*20 = 463; F*W = 10,000*463 = 4,630,000 of 5M (+ analysis 8,064 + base 629)',
          exact, quotaErrors, errors, hostFrames, ms20, msPerFrame: ms20 / 20,
        };
      }

      // z3: load containment, the original shape — top-level find /
      // match / gsub / gmatch-first-iteration loads of (a^295)%1x147b
      // over a^80000. Charge = base (5,000 + 37 + 1 = 5,038) +
      // analysis 592*128 = 75,776 + literal 80,000*43,957 = 3.5e9 >>
      // the 50M load budget: every load fails contained, fast (the
      // fcap count scan stops at fcap = 50M/43,957 + 1 = 1,138
      // candidates). gmatch shape as the model has it: CREATION pays
      // only base+analysis (no scans), so the load reaches the first
      // iteration and fails there — it()'s c1 = 4 + the saturated
      // literal term — asserted as observed, not forced.
      {
        const loads = [
          ['find', 'return big:find(pat)'],
          ['match', 'return string.match(big, pat)'],
          ['gsub', 'local g, n = string.gsub(big, pat, "x") return g, n'],
          ['gmatch-first', 'local it = big:gmatch(pat) return it()'],
        ];
        const z3 = {};
        for (const [op, tail] of loads) {
          const t0 = performance.now();
          const rc = restart([
            'local big = string.rep("a", 80000)',
            'local pat = "(" .. string.rep("a", 295) .. ")" .. ("%1"):rep(147) .. "b"',
            tail,
          ].join('\n'));
          const loadMs = performance.now() - t0;
          expect(rc === -4, `scenario z3 (${op}): the expanded-width load must fail contained`, { rc, loadMs });
          expect(loadMs < 500,
            `scenario z3 (${op}): inside the 500 ms load deadline (was 1124 ms pre-FIX8)`,
            { loadMs });
          const code = stat(STAT.LAST_ERROR_CODE);
          expect(code === ERR.QUOTA_INSTR,
            `scenario z3 (${op}): the load failure must classify as quota-instructions`, { code });
          z3[op] = { loadRc: rc, loadMs, lastErrorCode: code };
        }
        const msg = copyLastError();
        expect(msg.text.includes('MGS_QUOTA') && msg.text.includes('instruction'),
          'scenario z3: the message must carry the MGS_QUOTA instruction marker', msg);
        expect(load('z3_ok = 5') === 0,
          'scenario z3: a good load must succeed right after (host alive)');
        expect(readGlobal('z3_ok') === 5,
          'scenario z3: the good load must have actually run', { z3ok: readGlobal('z3_ok') });
        result.scenarios.z3_expanded_load = {
          probe: 'top-level find/match/gsub/gmatch-first-iteration of (a^295)%1x147b over a^80000 (load budget 50M/500 ms)',
          charge: 'W = 43,957; F*W = 3,516,560,000 >> 50M (gmatch: creation fits, the first iteration carries c1)',
          loads: z3,
        };
      }

      // z4: load scaled FITTING: subject a^80000, pattern (a^20)%1x25b
      // — plen 73, W = 73 + 25*20 = 573, F*W = 80,000*573 =
      // 45,840,000 < 50M (+ analysis 73*128 = 9,344 + base 5,005). The
      // most matcher work an EXPANDED fitting load charge can buy:
      // ~80,000 starts x ~521 compare steps ≈ 41.7M steps (~240 ms
      // expected).
      {
        const loads = [
          ['find', 'z4_ok = (big:find(pat) == nil) and 1 or 0'],
          ['match', 'z4_ok = (string.match(big, pat) == nil) and 1 or 0'],
          ['gsub', 'local g, n = string.gsub(big, pat, "x") z4_ok = (n == 0 and #g == 80000) and 1 or 0'],
        ];
        const z4 = {};
        for (const [op, tail] of loads) {
          const t0 = performance.now();
          const rc = restart([
            'local big = string.rep("a", 80000)',
            'local pat = "(" .. string.rep("a", 20) .. ")" .. ("%1"):rep(25) .. "b"',
            tail,
          ].join('\n'));
          const loadMs = performance.now() - t0;
          const ok = readGlobal('z4_ok');
          expect(rc === 0, `scenario z4 (${op}): the scaled load must fit the load budget`, { rc, loadMs });
          expect(ok === 1, `scenario z4 (${op}): exact nil/0 result`, { ok });
          expect(loadMs < 500, `scenario z4 (${op}): inside the 500 ms load deadline`, { loadMs });
          z4[op] = { loadRc: rc, loadMs, exact: ok };
        }
        result.scenarios.z4_scaled_load = {
          probe: 'top-level find/match/gsub of (a^20)%1x25b over a^80000 (load budget 50M/500 ms)',
          charge: 'W = 73 + 25*20 = 573; F*W = 80,000*573 = 45,840,000 of 50M (+ analysis 9,344 + base 5,005)',
          loads: z4,
        };
      }

      // z5: containment variants (discriminating where stated).
      {
        const z5 = {};

        // (a) can-empty prefix: "b*" before the capture does not
        // change the gate (the gate search skips can-empty quantified
        // items — still the first 'a') or the containment: plen 594,
        // W = 594 + 147*295 = 43,959, F*W >> 5M, contained per frame.
        {
          restartWith([
            'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
            'big = string.rep("a", 80000)',
            'pat = "b*" .. "(" .. string.rep("a", 295) .. ")" .. ("%1"):rep(147) .. "b"',
            'callbacks:add("frame", function() return big:find(pat) end)',
          ].join('\n'));
          const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
          const ms20 = runFrames(20);
          const hostFrames = readGlobal('host_frames');
          const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore;
          expect(hostFrames >= 20, 'scenario z5 (can-empty): frames must keep advancing', { hostFrames });
          expect(quotaErrors === 20,
            'scenario z5 (can-empty): every frame must end in a quota error', { quotaErrors });
          expect(ms20 < 1000, 'scenario z5 (can-empty): contained fast', { ms20 });
          z5.canEmptyPrefixFrame = {
            probe: 'find of b*..(a^295)%1x147b over a^80000 per frame, DEFAULT quota',
            charge: 'W = 594 + 147*295 = 43,959; F*W >> 5M',
            quotaErrors, hostFrames, ms20, msPerFrame: ms20 / 20,
          };
        }

        // (b) class/set capture: ([a]x295)%1x147b over a^80000 at
        // load — every [a] set item is a mandatory CHAR item, so the
        // capture's bounded length is 295 exactly like the literal
        // probe: plen 1,182, W = 1,182 + 147*295 = 44,547, F*W >> 50M,
        // the load fails contained.
        {
          const t0 = performance.now();
          const rc = restart([
            'local big = string.rep("a", 80000)',
            'local pat = "(" .. string.rep("[a]", 295) .. ")" .. ("%1"):rep(147) .. "b"',
            'return big:find(pat)',
          ].join('\n'));
          const loadMs = performance.now() - t0;
          expect(rc === -4, 'scenario z5 (set): the class-set load must fail contained', { rc, loadMs });
          expect(loadMs < 500, 'scenario z5 (set): fast, inside the 500 ms load deadline', { loadMs });
          z5.setCaptureLoad = {
            probe: 'top-level find of ([a]x295)%1x147b over a^80000 (load budget 50M/500 ms)',
            charge: 'W = 1,182 + 147*295 = 44,547; F*W >> 50M',
            loadRc: rc, loadMs,
          };
        }

        // (c) nested DISCRIMINATING: frame, subject a^5000, pattern
        // ((a^25)%2)%1x20b — plen 72, capture2 = (a^25) has length
        // 25, capture1 = ((a^25)%2) accumulates 25 + 25 (%2) = 50,
        // so W = 72 + 25 (the %2 item) + 20*50 (the %1 items) = 1,097
        // and F*W = 5,000*1,097 = 5,485,000 > 5M must trip. A walk
        // that priced capture1 at its literal content only (25, not
        // the %2-expanded 50) would charge 5,000*597 = 2,985,000 and
        // FIT — the assertion pins the nested accumulation.
        {
          restartWith([
            'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
            'big = string.rep("a", 5000)',
            'pat = "(" .. "(" .. string.rep("a", 25) .. ")" .. "%2" .. ")" .. ("%1"):rep(20) .. "b"',
            'callbacks:add("frame", function() return big:find(pat) end)',
          ].join('\n'));
          const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
          const ms20 = runFrames(20);
          const hostFrames = readGlobal('host_frames');
          const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore;
          expect(hostFrames >= 20, 'scenario z5 (nested): frames must keep advancing', { hostFrames });
          expect(quotaErrors === 20,
            'scenario z5 (nested): the nested-expanded charge must trip every frame (naive capture1=25 would fit)',
            { quotaErrors });
          expect(ms20 < 1000, 'scenario z5 (nested): contained fast', { ms20 });
          z5.nestedDiscriminatingFrame = {
            probe: 'find of ((a^25)%2)%1x20b over a^5000 per frame, DEFAULT quota',
            charge: 'W = 72 + 25 + 20*50 = 1,097; F*W = 5,485,000 > 5M (naive capture1=25: 2,985,000 fits)',
            quotaErrors, hostFrames, ms20, msPerFrame: ms20 / 20,
          };
        }

        // (d) multiple captures DISCRIMINATING: frame, subject
        // a^10000, pattern (a^30)(a^30)(%1%2)x10b — plen 105
        // (32+32+10*4+1), capture1 = capture2 = 30,
        // W = 105 + 10*(30+30) = 705, F*W = 10,000*705 = 7,050,000 >
        // 5M must trip. Counting only %1 (not %2) would charge
        // 10,000*405 = 4,050,000 and FIT.
        {
          restartWith([
            'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
            'big = string.rep("a", 10000)',
            'pat = "(" .. string.rep("a", 30) .. ")" .. "(" .. string.rep("a", 30) .. ")" .. ("%1%2"):rep(10) .. "b"',
            'callbacks:add("frame", function() return big:find(pat) end)',
          ].join('\n'));
          const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
          const ms20 = runFrames(20);
          const hostFrames = readGlobal('host_frames');
          const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore;
          expect(hostFrames >= 20, 'scenario z5 (multi): frames must keep advancing', { hostFrames });
          expect(quotaErrors === 20,
            'scenario z5 (multi): both captures must be charged (counting only %1 would fit)',
            { quotaErrors });
          expect(ms20 < 1000, 'scenario z5 (multi): contained fast', { ms20 });
          z5.multiCaptureDiscriminatingFrame = {
            probe: 'find of (a^30)(a^30)(%1%2)x10b over a^10000 per frame, DEFAULT quota',
            charge: 'W = 105 + 10*60 = 705; F*W = 7,050,000 > 5M (only %1: 4,050,000 fits)',
            quotaErrors, hostFrames, ms20, msPerFrame: ms20 / 20,
          };
        }

        // (e) variable capture: (a*)%1x147b over a^80000 at load — W
        // adds 0 BY DESIGN (a* is unbounded, so %1 is an invalid
        // target and the enclosing capture is VARIABLE), but the
        // SEGMENT term contains the shape: the a* segment (count 1)
        // is closed by the backreference blocker, E = 1 + starts + 1
        // = 3, runSum binomial(80,003,3) ≈ 8.5e14 >> 50M: rc -4, fast
        // (the run-sum scan stops as soon as it passes the budget).
        {
          const t0 = performance.now();
          const rc = restart([
            'local big = string.rep("a", 80000)',
            'local pat = "(a*)" .. ("%1"):rep(147) .. "b"',
            'return big:find(pat)',
          ].join('\n'));
          const loadMs = performance.now() - t0;
          expect(rc === -4, 'scenario z5 (variable): the variable-capture load must fail contained', { rc, loadMs });
          expect(loadMs < 500, 'scenario z5 (variable): fast, inside the 500 ms load deadline', { loadMs });
          z5.variableCaptureLoad = {
            probe: 'top-level find of (a*)%1x147b over a^80000 (load budget 50M/500 ms)',
            charge: 'W adds 0 by design; the segment term (E=3 over an 80,000-run) contains it',
            loadRc: rc, loadMs,
          };
        }

        // (f) anchored original shape: ^(a^295)%1x147b over a^80000
        // at load FITS — anchored means a single attempt, charged the
        // W/16 floor: 43,957/16 = 2,747 + base 5,038 + analysis 75,776
        // ≈ 83.5k < 50M: rc 0, exact nil (the capture and all 147 %1's
        // match but the trailing 'b' never does), fast.
        {
          const t0 = performance.now();
          const rc = restart([
            'local big = string.rep("a", 80000)',
            'local pat = "^(" .. string.rep("a", 295) .. ")" .. ("%1"):rep(147) .. "b"',
            'z5f_ok = (big:find(pat) == nil) and 1 or 0',
          ].join('\n'));
          const loadMs = performance.now() - t0;
          const ok = readGlobal('z5f_ok');
          expect(rc === 0, 'scenario z5 (anchored): the anchored load must fit (single attempt)', { rc, loadMs });
          expect(ok === 1, 'scenario z5 (anchored): exact nil result', { ok });
          expect(loadMs < 500, 'scenario z5 (anchored): fast, inside the 500 ms load deadline', { loadMs });
          z5.anchoredFitsLoad = {
            probe: 'top-level find of ^(a^295)%1x147b over a^80000 (load budget 50M/500 ms)',
            charge: 'anchored floor W/16 = 2,747 + base + analysis ≈ 83.5k < 50M',
            loadRc: rc, loadMs, exact: ok,
          };
        }

        // (g) position capture inside a bounded capture (the audit
        // escape): ((a^295)())%1x147b over a^80000 at load — the '()'
        // consumes capture 3 (numbering by opening order) and is
        // zero-width, so capture1 = ((a^295)()) still has bounded
        // length 295 and every %1 memcmp-compares those 295 bytes:
        // plen 596, W = 596 + 147*295 = 43,961, F*W = 80,000*43,961
        // = 3,516,880,000 >> 50M, rc -4 fast. A walk that PUSHED a
        // frame for the '()' (the parser consumed both parens, so no
        // CAP_CLOSE pops it) would let the final ')' pop the position
        // frame instead of capture1 — capture1 never closes, every %1
        // adds 0, W = plen = 596 and 80,000*596 = 47,680,000 FITS the
        // load budget: the matcher would run the full HOLD (this
        // variant discriminates exactly that).
        {
          const t0 = performance.now();
          const rc = restart([
            'local big = string.rep("a", 80000)',
            'local pat = "((" .. string.rep("a", 295) .. ")()" .. ")" .. ("%1"):rep(147) .. "b"',
            'return big:find(pat)',
          ].join('\n'));
          const loadMs = performance.now() - t0;
          expect(rc === -4,
            'scenario z5 (position): the position-capture load must fail contained (capture1 must close and charge the %1s)',
            { rc, loadMs });
          expect(loadMs < 500, 'scenario z5 (position): fast, inside the 500 ms load deadline', { loadMs });
          z5.positionCaptureLoad = {
            probe: 'top-level find of ((a^295)())%1x147b over a^80000 (load budget 50M/500 ms)',
            charge: 'W = 596 + 147*295 = 43,961; F*W = 3,516,880,000 >> 50M (frame-desync walk: W = 596, F*W = 47,680,000 fits — the escape)',
            loadRc: rc, loadMs,
          };
        }

        result.scenarios.z5_variants = z5;
      }

      // z6: legitimate backref fidelity — exact results, zero quota
      // errors, zero errors, run in a FRAME callback (stated: frame
      // preferred; one invocation under the DEFAULT quota, every
      // charge tiny — the widest is (a^100)%1 over a^200 at
      // W = 104 + 100 = 204, F*W = 40,800). Includes both position-
      // capture fixtures: the numbering probe '()(a^10)%2' (the '()'
      // consumes capture 1) and the position-inside-bounded-capture
      // probe '((a^10)())%1' (the '()' consumes capture 3, capture1
      // keeps bounded length 10 and %1 repeats it), plus stock's own
      // invalid-capture-index error text through the delegation
      // (Lua 5.4.7 lstrlib raises "invalid capture index %N"; the
      // estimator delegates and the error surfaces unchanged,
      // catchable by pcall like any normal error).
      {
        const rc = restart([
          'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
          'z6_checks = 0',
          'z6_failed = 0',
          'local function ok(c)',
          '  z6_checks = z6_checks + 1',
          '  if not c then z6_failed = z6_failed + 1 end',
          'end',
          'local function run()',
          // (ab)%1%1 over "ababab": exact find 1..6; match returns the
          // CAPTURE ("ab") — match pushes captures only (push_captures)
          '  do',
          '    local f1, f2 = string.find("ababab", "(ab)%1%1")',
          '    ok(f1 == 1 and f2 == 6)',
          '    local m = string.match("ababab", "(ab)%1%1")',
          '    ok(m == "ab")',
          '  end',
          // (%a+)%s%1 over "hello hello": match captures "hello"
          // (a VARIABLE capture — W adds 0, the segment term is tiny)
          '  do',
          '    local f1, f2 = string.find("hello hello", "(%a+)%s%1")',
          '    ok(f1 == 1 and f2 == 11)',
          '    local m = string.match("hello hello", "(%a+)%s%1")',
          '    ok(m == "hello")',
          '  end',
          // ((a)(b))%2%3%1 over "ababab": nested captures, exact —
          // match returns capture1/capture2/capture3 in order
          '  do',
          '    local f1, f2 = string.find("ababab", "((a)(b))%2%3%1")',
          '    ok(f1 == 1 and f2 == 6)',
          '    local c1, c2, c3 = string.match("ababab", "((a)(b))%2%3%1")',
          '    ok(c1 == "ab" and c2 == "a" and c3 == "b")',
          '  end',
          // (a^100)%1 over a^200: exact find 1..200
          '  do',
          '    local s = string.rep("a", 200)',
          '    local f1, f2 = s:find("(" .. string.rep("a", 100) .. ")%1")',
          '    ok(f1 == 1 and f2 == 200)',
          '  end',
          // ()(a^10)%2 over a^20: position-capture numbering — the
          // zero-width '()' consumes capture 1 (find returns its
          // POSITION as an integer), the (a^10) is capture 2 (find
          // returns its TEXT), and %2 matches it: exact find 1..20.
          // (The pattern is built with string.rep: in Lua patterns
          // '^' is an anchor/literal, not repetition.)
          '  do',
          '    local s = string.rep("a", 20)',
          '    local f1, f2, p1, c2 = s:find("()" .. "(" .. string.rep("a", 10) .. ")" .. "%2")',
          '    ok(f1 == 1 and f2 == 20 and p1 == 1 and type(c2) == "string" and #c2 == 10)',
          '  end',
          // ((a^10)())%1 over a^20: position capture INSIDE a bounded
          // capture — the '()' consumes capture 3 and is zero-width,
          // so capture1 = ((a^10)()) has bounded length 10 and %1
          // repeats it (the analyzer's W = 18 + 10 = 28, F*W = 560,
          // no quota trip): exact find 1..20 with c1/c2 the a^10 text
          // and p3 the position capture 11.
          '  do',
          '    local s = string.rep("a", 20)',
          '    local f1, f2, c1, c2, p3 = s:find("((" .. string.rep("a", 10) .. ")()" .. ")" .. "%1")',
          '    ok(f1 == 1 and f2 == 20 and c1 == c2 and #c1 == 10 and p3 == 11)',
          '  end',
          // gmatch (%a)%1 over "aa bb aa": yields a, b, a
          '  do',
          '    local acc = {}',
          '    for m in string.gmatch("aa bb aa", "(%a)%1") do acc[#acc + 1] = m end',
          '    ok(#acc == 3 and acc[1] == "a" and acc[2] == "b" and acc[3] == "a")',
          '  end',
          // anchored ^(a^100)%1$ over a^200: exact find 1..200
          '  do',
          '    local s = string.rep("a", 200)',
          '    local f1, f2 = s:find("^(" .. string.rep("a", 100) .. ")%1$")',
          '    ok(f1 == 1 and f2 == 200)',
          '  end',
          // invalid backref: stock's own error text surfaces through
          // the delegation and stays pcall-catchable
          '  do',
          '    local pok, perr = pcall(string.match, "aaa", "%1")',
          '    ok(pok == false and type(perr) == "string"',
          '       and perr:find("invalid capture index", 1, true) ~= nil',
          '       and perr:find("%1", 1, true) ~= nil)',
          '  end',
          'end',
          'callbacks:add("frame", function() run() z6_ran = (z6_ran or 0) + 1 end)',
        ].join('\n'));
        expect(rc === 0, 'scenario z6: the fidelity script should load', { rc });
        const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
        const errBefore = stat(STAT.ERROR_COUNT);
        runFrames(1);
        const checks = readGlobal('z6_checks');
        const failed = readGlobal('z6_failed');
        const ran = readGlobal('z6_ran');
        const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore;
        const errors = stat(STAT.ERROR_COUNT) - errBefore;
        expect(ran === 1, 'scenario z6: the fidelity frame callback must run', { ran });
        expect(failed === 0 && checks === 12,
          'scenario z6: every backref fidelity check must pass exactly (12 ok() calls in the block)',
          { checks, failed });
        expect(quotaErrors === 0 && errors === 0,
          'scenario z6: legitimate backrefs must record zero errors of any kind',
          { quotaErrors, errors });
        result.scenarios.z6_legit_backref_fidelity = {
          ran: 'frame callback, 1 frame, DEFAULT quota',
          checks, failed, quotaErrorCount: quotaErrors, errorCount: errors,
        };
      }
    }

    // ---- aa. FIX9: variable-capture minimum width + segment x width product ----
    {
      // The FIX9 re-review HOLD, three composition escapes of the
      // max(segmentTerm, F*W) model with W adding 0 for a variable
      // capture:
      //  1. "(b*"..a^295..")"..("%1"):rep(147).."b" over a^80000:
      //     plen 594, gate 'a', F = 80000, capture VARIABLE (b*) so
      //     W = plen and F*W = 47,520,000 fits the 50M load budget,
      //     but the capture's mandatory content is a^295 and every %1
      //     memcmp-compares 295 bytes at every start — 1128 ms at
      //     load. FIX9 charges a variable capture's mandatory MINIMUM
      //     length: W = 594 + 147*295 = 43,959, F*W = 3,516,720,000.
      //  2. "^a*a*"..a^500.."b" over an 'a' run: anchored, so the
      //     literal term is only the W/16 floor and the segment term
      //     is partitions binomial(R+2,2) — but EVERY partition walks
      //     the ~500-item literal suffix before failing. R sized so
      //     partitions fit (frame R=2000: 2,003,001 < 5M; load
      //     R=9000: 40,513,501 < 50M) burned partitions x suffix
      //     steps: 1025 ms/frame, 19.9 s at load.
      //  3. "^a*a*"..a^500.."%f[%z]b": the frontier closer does not
      //     change the per-partition suffix walk — 568 ms.
      // FIX9 composes the shapes as a PRODUCT: term =
      // max(segmentTerm * W, F * W), segmentTerm being the
      // dangerous-partitions term (instances or suffix candidates;
      // the linear R/16 candidate term is not multiplied, and no
      // suffix-position tracking — the full W multiplies even when
      // the suffix precedes the segment or sits behind a frontier
      // that fails first, conservative by design). The gmatch
      // per-iteration term carries the same factor. Containment in
      // frames and at load for all three escapes, scaled fitting
      // shapes as the calibration pins, discriminating variants, and
      // legitimate fidelity (s/v6/w8/x7/z6 shapes keep passing: the
      // literal term dominates y/x3, the segment terms of v6/x7 are
      // tiny against their budgets).

      // Frame helper: rotate find/match/gsub over big/pat for 20
      // frames at DEFAULT quota; exact counts nil/0 results.
      const aaFrame = (label, setup) => {
        restartWith([
          'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
          ...setup,
          'aa_exact = 0',
          'callbacks:add("frame", function()',
          '  local v = (frame_n or 0) + 1',
          '  frame_n = v',
          '  local op = (v - 1) % 3',
          '  if op == 0 then',
          '    if big:find(pat) == nil then aa_exact = aa_exact + 1 end',
          '  elseif op == 1 then',
          '    if string.match(big, pat) == nil then aa_exact = aa_exact + 1 end',
          '  else',
          '    local g, n = string.gsub(big, pat, "x")',
          '    if n == 0 and #g == #big then aa_exact = aa_exact + 1 end',
          '  end',
          'end)',
        ].join('\n'));
        const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
        const errBefore = stat(STAT.ERROR_COUNT);
        const ms20 = runFrames(20);
        const out = {
          hostFrames: readGlobal('host_frames'),
          exact: readGlobal('aa_exact'),
          quotaErrors: stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore,
          errors: stat(STAT.ERROR_COUNT) - errBefore,
          code: stat(STAT.LAST_ERROR_CODE),
          ms20, msPerFrame: ms20 / 20,
        };
        expect(out.hostFrames >= 20, `scenario ${label}: frames must keep advancing`, out);
        expect(ms20 < 1000, `scenario ${label}: inside the 50 ms/frame deadline`, out);
        return out;
      };
      const aaContained = (label, out) => {
        expect(out.quotaErrors === 20,
          `scenario ${label}: every frame must end in a quota error (20/20)`, out);
        expect(out.errors === 20, `scenario ${label}: 20 quota errors / 20 frames`, out);
        expect(out.code === ERR.QUOTA_INSTR,
          `scenario ${label}: error code should be quota-instructions`, out);
      };
      const aaFitting = (label, out) => {
        expect(out.exact === 20,
          `scenario ${label}: every scaled call must return the exact nil/0 result`, out);
        expect(out.quotaErrors === 0 && out.errors === 0,
          `scenario ${label}: a scaled-to-budget call must fit the frame budget AND deadline`, out);
      };
      // Load helper: top-level find/match/gsub (+ optional gmatch
      // first iteration) of pat over big, one restart per op.
      const aaLoads = (label, setup, contained, withGmatch) => {
        const ops = [
          ['find', contained ? 'return big:find(pat)'
            : 'aa_ok = (big:find(pat) == nil) and 1 or 0'],
          ['match', contained ? 'return string.match(big, pat)'
            : 'aa_ok = (string.match(big, pat) == nil) and 1 or 0'],
          ['gsub', contained ? 'local g, n = string.gsub(big, pat, "x") return g, n'
            : 'local g, n = string.gsub(big, pat, "x") aa_ok = (n == 0 and #g == #big) and 1 or 0'],
        ];
        if (withGmatch) {
          ops.push(['gmatch-first', 'local it = big:gmatch(pat) return it()']);
        }
        const loads = {};
        for (const [op, tail] of ops) {
          const t0 = performance.now();
          const rc = restart([...setup, tail].join('\n'));
          const loadMs = performance.now() - t0;
          expect(loadMs < 500,
            `scenario ${label} (${op}): inside the 500 ms load deadline`, { rc, loadMs });
          if (contained) {
            expect(rc === -4,
              `scenario ${label} (${op}): the load must fail contained`, { rc, loadMs });
            const code = stat(STAT.LAST_ERROR_CODE);
            expect(code === ERR.QUOTA_INSTR,
              `scenario ${label} (${op}): quota-instructions classification`, { code });
            loads[op] = { loadRc: rc, loadMs, lastErrorCode: code };
          } else {
            const ok = readGlobal('aa_ok');
            expect(rc === 0, `scenario ${label} (${op}): the scaled load must fit`, { rc, loadMs });
            expect(ok === 1, `scenario ${label} (${op}): exact nil/0 result`, { ok });
            loads[op] = { loadRc: rc, loadMs, exact: ok };
          }
        }
        if (contained) {
          const msg = copyLastError();
          expect(msg.text.includes('MGS_QUOTA') && msg.text.includes('instruction'),
            `scenario ${label}: the message must carry the MGS_QUOTA marker`, msg);
          expect(load('aa_after = 5') === 0,
            `scenario ${label}: a good load must succeed right after (host alive)`);
          expect(readGlobal('aa_after') === 5,
            `scenario ${label}: the good load must have actually run`);
        }
        return loads;
      };

      // aa1: escape 1 containment, frame + load (gmatch shape as the
      // model has it: creation fits, the first iteration carries c1).
      {
        const setup = [
          'local big = string.rep("a", 80000)',
          'local pat = "(b*" .. string.rep("a", 295) .. ")" .. ("%1"):rep(147) .. "b"',
        ];
        const frameSetup = setup.map((l) => l.replace('local ', ''));
        const out = aaFrame('aa1', frameSetup);
        aaContained('aa1', out);
        result.scenarios.aa1_varcap_frame = {
          probe: 'rotate find/match/gsub of (b*a^295)%1x147b over a^80000, DEFAULT quota',
          charge: 'plen 594, capture min 295, W = 594 + 147*295 = 43,959; F*W = 3,516,720,000 > 5M (old F*plen = 47,520,000)',
          ...out,
        };
        const loads = aaLoads('aa1', setup, true, true);
        result.scenarios.aa1_varcap_load = {
          probe: 'top-level find/match/gsub/gmatch-first of (b*a^295)%1x147b over a^80000 (load 50M/500 ms, was 1128 ms)',
          charge: 'W = 43,959; F*W = 3,516,720,000 >> 50M (gmatch: creation fits, first iteration trips)',
          loads,
        };
      }

      // aa2: escape 1 scaled FITTING, frame + load (calibration pin
      // for the minimum-length charge: the most matcher work a
      // fitting minimum-width charge can buy; zero quota errors is
      // the deadline proof via the forced post-delegation clock read).
      {
        const out = aaFrame('aa2', [
          'big = string.rep("a", 10000)',
          'pat = "(b*" .. string.rep("a", 20) .. ")" .. ("%1"):rep(20) .. "b"',
        ]);
        aaFitting('aa2', out);
        result.scenarios.aa2_varcap_scaled_frame = {
          probe: 'rotate find/match/gsub of (b*a^20)%1x20b over a^10000, DEFAULT quota',
          charge: 'plen 65, W = 65 + 20*20 = 465; F*W = 4,650,000 of 5M',
          ...out,
        };
        const loads = aaLoads('aa2', [
          'local big = string.rep("a", 80000)',
          'local pat = "(b*" .. string.rep("a", 20) .. ")" .. ("%1"):rep(25) .. "b"',
        ], false, false);
        result.scenarios.aa2_varcap_scaled_load = {
          probe: 'top-level find/match/gsub of (b*a^20)%1x25b over a^80000 (load 50M/500 ms)',
          charge: 'plen 75, W = 75 + 25*20 = 575; F*W = 46,000,000 of 50M',
          loads,
        };
      }

      // aa3: escape 2 containment, frame + load.
      {
        const out = aaFrame('aa3', [
          'big = string.rep("a", 2000)',
          'pat = "^a*a*" .. string.rep("a", 500) .. "b"',
        ]);
        aaContained('aa3', out);
        result.scenarios.aa3_segment_literal_frame = {
          probe: 'rotate find/match/gsub of ^a*a*a^500b over a^2000, DEFAULT quota (was 1025 ms/frame)',
          charge: 'partitions binomial(2002,2) = 2,003,001 (fit the old max term); x W 505 = 1,011,515,505 > 5M',
          ...out,
        };
        const loads = aaLoads('aa3', [
          'local big = string.rep("a", 9000)',
          'local pat = "^a*a*" .. string.rep("a", 500) .. "b"',
        ], true, false);
        result.scenarios.aa3_segment_literal_load = {
          probe: 'top-level find/match/gsub of ^a*a*a^500b over a^9000 (load 50M/500 ms, was 19.9 s)',
          charge: 'partitions binomial(9002,2) = 40,513,501 (fit the old load term); x W 505 = 20,459,318,005 >> 50M',
          loads,
        };
      }

      // aa4: escape 2 scaled FITTING, frame + load (calibration pin
      // for the product: real work ~partitions x suffix walk).
      {
        const out = aaFrame('aa4', [
          'big = string.rep("a", 450)',
          'pat = "^a*a*" .. string.rep("a", 40) .. "b"',
        ]);
        aaFitting('aa4', out);
        result.scenarios.aa4_segment_literal_scaled_frame = {
          probe: 'rotate find/match/gsub of ^a*a*a^40b over a^450, DEFAULT quota',
          charge: 'partitions binomial(452,2) = 101,926; x W 45 = 4,586,670 of 5M',
          ...out,
        };
        const loads = aaLoads('aa4', [
          'local big = string.rep("a", 1800)',
          'local pat = "^a*a*" .. string.rep("a", 25) .. "b"',
        ], false, false);
        result.scenarios.aa4_segment_literal_scaled_load = {
          probe: 'top-level find/match/gsub of ^a*a*a^25b over a^1800 (load 50M/500 ms)',
          charge: 'partitions binomial(1802,2) = 1,622,701; x W 30 = 48,681,030 of 50M',
          loads,
        };
      }

      // aa5: escape 3 (frontier closer) containment + scaled fitting.
      {
        const out = aaFrame('aa5', [
          'big = string.rep("a", 2000)',
          'pat = "^a*a*" .. string.rep("a", 500) .. "%f[%z]b"',
        ]);
        aaContained('aa5', out);
        result.scenarios.aa5_frontier_literal_frame = {
          probe: 'rotate find/match/gsub of ^a*a*a^500%f[%z]b over a^2000, DEFAULT quota (was 568 ms)',
          charge: 'partitions 2,003,001; plen 511; product 1,023,533,511 > 5M',
          ...out,
        };
        const loads = aaLoads('aa5', [
          'local big = string.rep("a", 9000)',
          'local pat = "^a*a*" .. string.rep("a", 500) .. "%f[%z]b"',
        ], true, false);
        result.scenarios.aa5_frontier_literal_load = {
          probe: 'top-level find/match/gsub of ^a*a*a^500%f[%z]b over a^9000 (load 50M/500 ms)',
          charge: 'partitions 40,513,501; x W 511 = 20,702,399,011 >> 50M',
          loads,
        };
        const fit = aaFrame('aa5-fit', [
          'big = string.rep("a", 450)',
          'pat = "^a*a*" .. string.rep("a", 34) .. "%f[%z]b"',
        ]);
        aaFitting('aa5-fit', fit);
        result.scenarios.aa5_frontier_literal_scaled_frame = {
          probe: 'rotate find/match/gsub of ^a*a*a^34%f[%z]b over a^450, DEFAULT quota',
          charge: 'partitions 101,926; plen 45; product 4,586,670 of 5M',
          ...fit,
        };
      }

      // aa6: variants — quantifier/class/nested minimum shapes at
      // load, discriminating inner-backref and unanchored-product
      // shapes in frames, gmatch product, frontier-before-suffix
      // conservative product.
      {
        const aa6 = {};
        const loadVariants = [
          // (a^295b+), not (b+a^295): a leading b+ would BE the gate
          // item (F = 0 over an all-a subject, matcher dies on the
          // first byte — genuinely cheap); the mandatory a-run first
          // keeps gate a and min 296.
          ['bplus', '"(" .. string.rep("a", 295) .. "b+)" .. ("%1"):rep(147) .. "b"',
            'min 296, W = 594 + 147*296 = 44,106'],
          ['blazy', '"(b-" .. string.rep("a", 295) .. ")" .. ("%1"):rep(147) .. "b"',
            'min 295, W = 43,959'],
          ['bclass', '"([b]*" .. string.rep("a", 295) .. ")" .. ("%1"):rep(147) .. "b"',
            'plen 596, min 295, W = 43,961'],
          ['nested', '"((b*" .. string.rep("a", 295) .. "))" .. ("%1"):rep(147) .. "b"',
            'plen 596, min 295 through the nested close, W = 43,961'],
        ];
        for (const [name, patExpr, charge] of loadVariants) {
          const t0 = performance.now();
          const rc = restart([
            'local big = string.rep("a", 80000)',
            `local pat = ${patExpr}`,
            'return big:find(pat)',
          ].join('\n'));
          const loadMs = performance.now() - t0;
          expect(rc === -4, `scenario aa6 (${name}): load must fail contained`, { rc, loadMs });
          expect(loadMs < 500, `scenario aa6 (${name}): inside the load deadline`, { loadMs });
          aa6[name] = { charge, loadRc: rc, loadMs };
        }
        // inner backref to a variable capture, discriminating:
        // ((b*a^20)%2)%1x20b over a^10000 — plen 69, capture2 min 20
        // (inner %2 adds 20 to W), capture1 min 40 (each %1 adds 40):
        // W = 69 + 20 + 20*40 = 889, F*W = 8,890,000 > 5M. Adding 0
        // for variable captures would charge 690,000 and fit.
        const inner = aaFrame('aa6-inner', [
          'big = string.rep("a", 10000)',
          'pat = "((b*" .. string.rep("a", 20) .. ")%2)" .. ("%1"):rep(20) .. "b"',
        ]);
        aaContained('aa6-inner', inner);
        aa6.inner_backref_variable = {
          charge: 'plen 69, W = 69 + 20 + 20*40 = 889; F*W = 8,890,000 > 5M (variable-adds-0 would fit at 690,000)',
          ...inner,
        };
        // unanchored segment x literal, discriminating: a*a*a^500b
        // over a^200 — runSum binomial(203,3) = 1,373,701 fits the
        // old max term; product x505 = 693,719,005.
        const unanch = aaFrame('aa6-unanchored', [
          'big = string.rep("a", 200)',
          'pat = "a*a*" .. string.rep("a", 500) .. "b"',
        ]);
        aaContained('aa6-unanchored', unanch);
        aa6.unanchored_product = {
          charge: 'runSum binomial(203,3) = 1,373,701; x W 505 = 693,719,005 > 5M',
          ...unanch,
        };
        // gmatch segment x literal: creation fits, first iteration
        // carries c1 = max(segment*W, literal) and trips.
        {
          const t0 = performance.now();
          const rc = restart([
            'local big = string.rep("a", 200)',
            'local pat = "a*a*" .. string.rep("a", 500) .. "b"',
            'local it = big:gmatch(pat) return it()',
          ].join('\n'));
          const loadMs = performance.now() - t0;
          expect(rc === -4, 'scenario aa6 (gmatch): first iteration must fail contained', { rc, loadMs });
          expect(loadMs < 500, 'scenario aa6 (gmatch): inside the load deadline', { loadMs });
          aa6.gmatch_product = { loadRc: rc, loadMs };
        }
        // frontier BEFORE the suffix: the frontier fails before the
        // suffix is walked, and the product charges it anyway —
        // documented conservative bound, no suffix-position tracking.
        const frontFirst = aaFrame('aa6-frontier-first', [
          'big = string.rep("a", 2000)',
          'pat = "^a*a*%f[%z]" .. string.rep("a", 500) .. "b"',
        ]);
        aaContained('aa6-frontier-first', frontFirst);
        aa6.frontier_before_suffix = {
          charge: 'partitions 2,003,001; plen 511; product 1,023,533,511 (conservative: frontier fails before the suffix walk)',
          ...frontFirst,
        };
        expect(load('aa6_ok = 5') === 0, 'scenario aa6: a good load must succeed after');
        result.scenarios.aa6_variants = aa6;
      }

      // aa7: legitimate fidelity on both new charges (frame
      // callback, exact results, zero errors of any kind).
      {
        const rc = restart([
          'aa7_checks = 0',
          'aa7_failed = 0',
          'local function ok(cond)',
          '  aa7_checks = aa7_checks + 1',
          '  if not cond then aa7_failed = aa7_failed + 1 end',
          'end',
          'local function run()',
          '  do',
          '    local s = string.rep("a", 40)',
          '    local p = "(b*" .. string.rep("a", 20) .. ")%1"',
          '    local f1, f2 = s:find(p)',
          '    ok(f1 == 1 and f2 == 40)',
          '  end',
          '  do',
          '    local f1, f2 = ("bbaaa bbaaa"):find("(b+aaa) %1")',
          '    ok(f1 == 1 and f2 == 11)',
          '  end',
          '  do',
          '    local s = string.rep("a", 12)',
          '    local f1, f2 = s:find("((b*aaa)%2)%1")',
          '    ok(f1 == 1 and f2 == 12)',
          '  end',
          '  do',
          '    local s = "()" .. string.rep("a", 20) .. "()" .. string.rep("a", 20)',
          '    local p = "(%b()" .. string.rep("a", 20) .. ")%1"',
          '    local f1, f2 = s:find(p)',
          '    ok(f1 == 1 and f2 == 44)',
          '  end',
          '  do',
          '    local s = string.rep("a", 42) .. "b"',
          '    local p = "^a*a*" .. string.rep("a", 40) .. "b"',
          '    local f1, f2 = s:find(p)',
          '    ok(f1 == 1 and f2 == 43)',
          '  end',
          '  do',
          '    local s = string.rep("a", 36) .. "b"',
          '    local p = "^a*a*" .. string.rep("a", 34) .. "%f[%b]b"',
          '    local f1, f2 = s:find(p)',
          '    ok(f1 == 1 and f2 == 37)',
          '  end',
          '  do',
          '    local f1, f2 = ("aac"):find("a*a*c")',
          '    ok(f1 == 1 and f2 == 3)',
          '  end',
          '  do',
          '    local y, m, d = ("2026-12-29"):match("(%d+)-(%d+)-(%d+)")',
          '    ok(y == "2026" and m == "12" and d == "29")',
          '  end',
          'end',
          'callbacks:add("frame", function() run() aa7_ran = (aa7_ran or 0) + 1 end)',
        ].join('\n'));
        expect(rc === 0, 'scenario aa7: the fidelity script should load', { rc });
        const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
        const errBefore = stat(STAT.ERROR_COUNT);
        runFrames(1);
        const checks = readGlobal('aa7_checks');
        const failed = readGlobal('aa7_failed');
        const ran = readGlobal('aa7_ran');
        const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore;
        const errors = stat(STAT.ERROR_COUNT) - errBefore;
        expect(ran === 1, 'scenario aa7: the fidelity frame callback must run', { ran });
        expect(failed === 0 && checks === 8,
          'scenario aa7: every FIX9 fidelity check must pass exactly (8 ok() calls)',
          { checks, failed });
        expect(quotaErrors === 0 && errors === 0,
          'scenario aa7: legitimate shapes must record zero errors of any kind',
          { quotaErrors, errors });
        result.scenarios.aa7_legit_fidelity = {
          ran: 'frame callback, 1 frame, DEFAULT quota',
          checks, failed, quotaErrorCount: quotaErrors, errorCount: errors,
        };
      }
    }

    // ---- ab. FIX10: segment x balance-scan width product ----
    {
      // The FIX10 re-review HOLD: the FIX9 product priced a %b item
      // at its 4 pattern bytes (W), but matchbalance walks the
      // balanced CONTENT, and the balance term only runs over
      // open/close bytes — the content is invisible to both.
      // ^a*a*%b()z over a^450 '(' c^400000 ')' charged partitions
      // binomial(452,2) = 101,926 x balance runs 4 x W 9 =
      // 3,669,336 (fits the 5M frame budget) while the 451 splits
      // reaching '(' each rescanned the 400,002-byte span: 119 ms
      // per frame measured pre-FIX10 (count-3 segment 484 ms,
      // load-scaled a^1400 '(' c^900000 823 ms, gmatch first
      // iteration 492 ms — same machine, probe before the fix).
      // FIX10 widens the product's attempt width to
      // max(W, balanceScanWidth), balanceScanWidth B being the
      // subject-derived longest span a %b scan can walk in THIS
      // subject (exact per distinct pair, <= 8 pairs scanned and
      // charged; more pairs fall back to nEff - firstOpenPos).
      // The literal term stays F * W (F counts starts; F * B would
      // double-count), a B/16 linear floor prices one bare scan
      // after the product, and the gmatch per-iteration term
      // carries the same max(W, B) factor with its balance floor
      // max(Rb, B)/16 applied after the product (audit: itTerm
      // previously priced a %b iteration at Rb/16 = 0 over
      // '(c^400000)'). Capture-%b + backreference audit: %1
      // re-compares up to the capture length, whose invisible part
      // is bounded by B (W adds the mandatory minimum), so
      // scan + compare <= ~2B per reaching split against
      // partitions x B charged, partitions >= reaching splits.
      // B is exact, not nEff: legitimate segment+%b over a small
      // span with a long trailing subject, and gmatch over repeated
      // small blocks, pass exactly (ab5/ab7) where an nEff width
      // would reject them.

      const abFrame = (label, setup) => {
        restartWith([
          'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
          ...setup,
          'ab_exact = 0',
          'callbacks:add("frame", function()',
          '  local v = (frame_n or 0) + 1',
          '  frame_n = v',
          '  local op = (v - 1) % 3',
          '  if op == 0 then',
          '    if big:find(pat) == nil then ab_exact = ab_exact + 1 end',
          '  elseif op == 1 then',
          '    if string.match(big, pat) == nil then ab_exact = ab_exact + 1 end',
          '  else',
          '    local g, n = string.gsub(big, pat, "x")',
          '    if n == 0 and #g == #big then ab_exact = ab_exact + 1 end',
          '  end',
          'end)',
        ].join('\n'));
        const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
        const errBefore = stat(STAT.ERROR_COUNT);
        const ms20 = runFrames(20);
        const out = {
          hostFrames: readGlobal('host_frames'),
          exact: readGlobal('ab_exact'),
          quotaErrors: stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore,
          errors: stat(STAT.ERROR_COUNT) - errBefore,
          code: stat(STAT.LAST_ERROR_CODE),
          ms20, msPerFrame: ms20 / 20,
        };
        expect(out.hostFrames >= 20, `scenario ${label}: frames must keep advancing`, out);
        expect(ms20 < 1000, `scenario ${label}: inside the 50 ms/frame deadline`, out);
        return out;
      };
      const abContained = (label, out) => {
        expect(out.quotaErrors === 20,
          `scenario ${label}: every frame must end in a quota error (20/20)`, out);
        expect(out.errors === 20, `scenario ${label}: 20 quota errors / 20 frames`, out);
        expect(out.code === ERR.QUOTA_INSTR,
          `scenario ${label}: error code should be quota-instructions`, out);
      };
      const abFitting = (label, out) => {
        expect(out.exact === 20,
          `scenario ${label}: every scaled call must return the exact nil/0 result`, out);
        expect(out.quotaErrors === 0 && out.errors === 0,
          `scenario ${label}: a scaled-to-budget call must fit the frame budget AND deadline`, out);
      };
      const abLoads = (label, setup, contained, withGmatch) => {
        const ops = [
          ['find', contained ? 'return big:find(pat)'
            : 'ab_ok = (big:find(pat) == nil) and 1 or 0'],
          ['match', contained ? 'return string.match(big, pat)'
            : 'ab_ok = (string.match(big, pat) == nil) and 1 or 0'],
          ['gsub', contained ? 'local g, n = string.gsub(big, pat, "x") return g, n'
            : 'local g, n = string.gsub(big, pat, "x") ab_ok = (n == 0 and #g == #big) and 1 or 0'],
        ];
        if (withGmatch) {
          ops.push(['gmatch-first', 'local it = big:gmatch(pat) return it()']);
        }
        const loads = {};
        for (const [op, tail] of ops) {
          const t0 = performance.now();
          const rc = restart([...setup, tail].join('\n'));
          const loadMs = performance.now() - t0;
          expect(loadMs < 500,
            `scenario ${label} (${op}): inside the 500 ms load deadline`, { rc, loadMs });
          if (contained) {
            expect(rc === -4,
              `scenario ${label} (${op}): the load must fail contained`, { rc, loadMs });
            const code = stat(STAT.LAST_ERROR_CODE);
            expect(code === ERR.QUOTA_INSTR,
              `scenario ${label} (${op}): quota-instructions classification`, { code });
            loads[op] = { loadRc: rc, loadMs, lastErrorCode: code };
          } else {
            const ok = readGlobal('ab_ok');
            expect(rc === 0, `scenario ${label} (${op}): the scaled load must fit`, { rc, loadMs });
            expect(ok === 1, `scenario ${label} (${op}): exact nil/0 result`, { ok });
            loads[op] = { loadRc: rc, loadMs, exact: ok };
          }
        }
        if (contained) {
          const msg = copyLastError();
          expect(msg.text.includes('MGS_QUOTA') && msg.text.includes('instruction'),
            `scenario ${label}: the message must carry the MGS_QUOTA marker`, msg);
          expect(load('ab_after = 5') === 0,
            `scenario ${label}: a good load must succeed right after (host alive)`);
          expect(readGlobal('ab_after') === 5,
            `scenario ${label}: the good load must have actually run`);
        }
        return loads;
      };

      // ab1: the HOLD shape, frame containment (was 119 ms/frame
      // at a fitting charge; rejection must be pre-delegation).
      {
        const out = abFrame('ab1', [
          'big = string.rep("a", 450) .. "(" .. string.rep("c", 400000) .. ")"',
          'pat = "^a*a*%b()z"',
        ]);
        abContained('ab1', out);
        result.scenarios.ab1_balance_frame = {
          probe: 'rotate find/match/gsub of ^a*a*%b()z over a^450 (c^400000), DEFAULT quota (was 119 ms/frame)',
          charge: 'partitions binomial(452,2) = 101,926 x balance runs 4 = 407,704; B = 400,002; product 163,082,415,408 > 5M (old x W 9 = 3,669,336 fit)',
          ...out,
        };
      }

      // ab2: load containment, the HOLD shape and the load-scaled
      // shape (was 823 ms at load under a fitting 17.7M charge).
      {
        const loads = abLoads('ab2', [
          'local big = string.rep("a", 450) .. "(" .. string.rep("c", 400000) .. ")"',
          'local pat = "^a*a*%b()z"',
        ], true, false);
        result.scenarios.ab2_balance_load = {
          probe: 'top-level find/match/gsub of ^a*a*%b()z over a^450 (c^400000) (load 50M/500 ms)',
          charge: 'product 163,082,415,408 >> 50M',
          loads,
        };
        const scaled = abLoads('ab2-scaled', [
          'local big = string.rep("a", 1400) .. "(" .. string.rep("c", 900000)',
          'local pat = "^a*a*%b()z"',
        ], true, false);
        result.scenarios.ab2_balance_load_scaled = {
          probe: 'top-level find/match/gsub of ^a*a*%b()z over a^1400 (c^900000 unclosed (was 823 ms at load)',
          charge: 'partitions binomial(1402,2) = 982,101 x balance runs 2 = 1,964,202; B = 900,001 (unmatched open scans to end); product 1,767,783,764,202 >> 50M (old x W 9 = 17,677,818 fit)',
          loads: scaled,
        };
      }

      // ab3: count-3 segment (was 484 ms/frame at a fitting
      // charge), frame + load containment.
      {
        const out = abFrame('ab3', [
          'big = string.rep("a", 60) .. "(" .. string.rep("c", 400000) .. ")"',
          'pat = "^a*a*a*%b()z"',
        ]);
        abContained('ab3', out);
        result.scenarios.ab3_count3_frame = {
          probe: 'rotate find/match/gsub of ^a*a*a*%b()z over a^60 (c^400000), DEFAULT quota (was 484 ms/frame)',
          charge: 'partitions binomial(63,3) = 39,711 x balance runs 4 = 158,844; B = 400,002; product 63,537,917,688 > 5M (old x W 10 = 1,588,440 fit)',
          ...out,
        };
        const loads = abLoads('ab3', [
          'local big = string.rep("a", 60) .. "(" .. string.rep("c", 400000) .. ")"',
          'local pat = "^a*a*a*%b()z"',
        ], true, false);
        result.scenarios.ab3_count3_load = {
          probe: 'top-level find/match/gsub of ^a*a*a*%b()z over a^60 (c^400000) (load 50M/500 ms)',
          charge: 'product 63,537,917,688 >> 50M',
          loads,
        };
      }

      // ab4: scaled FITTING, frame + load (calibration pin for
      // max(W, B): the most matcher work a fitting balance-width
      // charge can buy; zero quota errors is the deadline proof
      // via the forced post-delegation clock read).
      {
        const out = abFrame('ab4', [
          'big = string.rep("a", 450) .. "(" .. string.rep("c", 10) .. ")"',
          'pat = "^a*a*%b()z"',
        ]);
        abFitting('ab4', out);
        result.scenarios.ab4_balance_scaled_frame = {
          probe: 'rotate find/match/gsub of ^a*a*%b()z over a^450 (c^10), DEFAULT quota',
          charge: 'partitions 101,926 x balance runs 4 = 407,704; B = 12; product 4,892,448 of 5M',
          ...out,
        };
        const loads = abLoads('ab4', [
          'local big = string.rep("a", 1400) .. "(" .. string.rep("c", 10) .. ")"',
          'local pat = "^a*a*%b()z"',
        ], false, false);
        result.scenarios.ab4_balance_scaled_load = {
          probe: 'top-level find/match/gsub of ^a*a*%b()z over a^1400 (c^10) (load 50M/500 ms)',
          charge: 'partitions 982,101 x balance runs 4 = 3,928,404; B = 12; product 47,140,848 of 50M',
          loads,
        };
      }

      // ab5: gmatch audit — containment of the first iteration in
      // frames and at load (was 492 ms: every start in the a-run
      // re-partitioned into the same 400,002-byte scan), plus a
      // scaled FITTING iterator over repeated small blocks pinning
      // c1 (segment x B), c2/itTerm (partitions x B per later
      // iteration) and B exactness (B = 42, not the 416-byte
      // subject — an nEff width would charge 45.7M and reject).
      {
        restartWith([
          'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
          'big = string.rep("a", 60) .. "(" .. string.rep("c", 400000) .. ")"',
          'pat = "a*a*%b()z"',
          'callbacks:add("frame", function() local it = big:gmatch(pat) local v = it() end)',
        ].join('\n'));
        const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
        const errBefore = stat(STAT.ERROR_COUNT);
        const ms20 = runFrames(20);
        const out = {
          hostFrames: readGlobal('host_frames'),
          quotaErrors: stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore,
          errors: stat(STAT.ERROR_COUNT) - errBefore,
          code: stat(STAT.LAST_ERROR_CODE),
          ms20, msPerFrame: ms20 / 20,
        };
        expect(out.hostFrames >= 20, 'scenario ab5: frames must keep advancing', out);
        expect(ms20 < 1000, 'scenario ab5: inside the 50 ms/frame deadline', out);
        expect(out.quotaErrors === 20 && out.errors === 20,
          'scenario ab5: every gmatch first iteration must end in a quota error (20/20)', out);
        expect(out.code === ERR.QUOTA_INSTR,
          'scenario ab5: error code should be quota-instructions', out);
        result.scenarios.ab5_gmatch_frame = {
          probe: 'gmatch a*a*%b()z over a^60 (c^400000), first iteration per frame, DEFAULT quota (was 492 ms)',
          charge: 'c1: runSum binomial(63,3) = 39,711 x balance runs 6 = 238,266; B = 400,002; product 95,306,876,532 > 5M (old max with literal F*W = 3,200,496 fit)',
          ...out,
        };
        const loads = abLoads('ab5', [
          'local big = string.rep("a", 60) .. "(" .. string.rep("c", 400000) .. ")"',
          'local pat = "a*a*%b()z"',
        ], true, true);
        result.scenarios.ab5_gmatch_load = {
          probe: 'top-level find/match/gsub/gmatch-first of a*a*%b()z over a^60 (c^400000) (load 50M/500 ms)',
          charge: 'c1 product 95,306,876,532 >> 50M (gmatch: creation fits, first iteration trips)',
          loads,
        };
        // Scaled fitting iterator: 8 blocks a^10 (c^40), exact
        // 8 matches of 52 bytes in one frame at DEFAULT quota.
        restartWith([
          'big = string.rep(string.rep("a", 10) .. "(" .. string.rep("c", 40) .. ")", 8)',
          'pat = "a*a*%b()"',
          'ab5_count = 0',
          'ab5_total = 0',
          'callbacks:add("frame", function()',
          '  for m in big:gmatch(pat) do',
          '    ab5_count = ab5_count + 1',
          '    ab5_total = ab5_total + #m',
          '  end',
          '  ab5_ran = (ab5_ran or 0) + 1',
          'end)',
        ].join('\n'));
        const q0 = stat(STAT.QUOTA_ERROR_COUNT);
        const e0 = stat(STAT.ERROR_COUNT);
        const ms1 = runFrames(1);
        const fit = {
          ran: readGlobal('ab5_ran'),
          count: readGlobal('ab5_count'),
          total: readGlobal('ab5_total'),
          quotaErrors: stat(STAT.QUOTA_ERROR_COUNT) - q0,
          errors: stat(STAT.ERROR_COUNT) - e0,
          ms1,
        };
        expect(fit.ran === 1 && fit.count === 8 && fit.total === 416,
          'scenario ab5-fit: 8 exact gmatch blocks of 52 bytes', fit);
        expect(fit.quotaErrors === 0 && fit.errors === 0,
          'scenario ab5-fit: scaled gmatch must fit budget AND deadline', fit);
        result.scenarios.ab5_gmatch_scaled_frame = {
          probe: 'gmatch a*a*%b() over 8x a^10 (c^40) in one frame, DEFAULT quota',
          charge: 'c1: runSum 8x binomial(13,3) = 2,288 x balance runs 48 = 109,824; B = 42 (exact span, subject 416); product 4,612,608 of 5M; c2/itTerm partitions binomial(12,2) = 66 x B 42 = 2,772 per later iteration',
          ...fit,
        };
      }

      // ab6: capture-%b + backreference audit — containment frame
      // + load (old charge fit the frame budget; scan + %1 compare
      // each walk the 450,002-byte span per reaching split), plus
      // the capture-before-segment variant at load.
      {
        const out = abFrame('ab6', [
          'big = string.rep("a", 60) .. "(" .. string.rep("c", 450000) .. ")(" .. string.rep("c", 450000) .. ")"',
          'pat = "^a*a*(%b())%1z"',
        ]);
        abContained('ab6', out);
        result.scenarios.ab6_backref_frame = {
          probe: 'rotate find/match/gsub of ^a*a*(%b())%1z over a^60 (c^450000)(c^450000), DEFAULT quota',
          charge: 'partitions binomial(63,3) = 39,711 (backref factor) x balance runs 7 = 277,977; B = 450,002; product 125,090,205,954 > 5M (old x W 16 = 4,447,632 fit; W adds only the capture minimum 2)',
          ...out,
        };
        const loads = abLoads('ab6', [
          'local big = string.rep("a", 60) .. "(" .. string.rep("c", 450000) .. ")(" .. string.rep("c", 450000) .. ")"',
          'local pat = "^a*a*(%b())%1z"',
        ], true, false);
        result.scenarios.ab6_backref_load = {
          probe: 'top-level find/match/gsub of ^a*a*(%b())%1z over a^60 (c^450000)(c^450000) (load 50M/500 ms)',
          charge: 'product 125,090,205,954 >> 50M',
          loads,
        };
        const capFirst = abLoads('ab6-capfirst', [
          'local big = "(" .. string.rep("c", 450000) .. ")" .. string.rep("a", 60) .. "(" .. string.rep("c", 450000) .. ")"',
          'local pat = "(%b())a*a*%1z"',
        ], true, false);
        result.scenarios.ab6_backref_capture_first_load = {
          probe: 'top-level find/match/gsub of (%b())a*a*%1z over (c^450000) a^60 (c^450000) (load 50M/500 ms)',
          charge: 'partitions 39,711 x balance runs 8 = 317,688; B = 450,002; product 142,960,235,376 >> 50M (old x W 16 = 5,083,008 fit the load budget; no suffix-position tracking)',
          loads: capFirst,
        };
      }

      // ab7: legitimate segment+%b fidelity (frame callback,
      // exact results, zero errors of any kind) — including the
      // shapes an nEff-conservative B would reject (trailing
      // subject, repeated blocks are ab5-fit), open==close,
      // multiple pairs, and >8 pairs on the fallback bound.
      {
        const rc = restart([
          'ab7_checks = 0',
          'ab7_failed = 0',
          'local function ok(cond)',
          '  ab7_checks = ab7_checks + 1',
          '  if not cond then ab7_failed = ab7_failed + 1 end',
          'end',
          'local function run()',
          '  do',
          '    local s = string.rep("a", 10) .. "(" .. string.rep("c", 40) .. ")" .. string.rep("x", 100000)',
          '    local f1, f2 = s:find("^a*a*%b()")',
          '    ok(f1 == 1 and f2 == 52)',
          '  end',
          '  do',
          '    local f1, f2 = ("xxaaa(y)z"):find("a*a*%b()")',
          '    ok(f1 == 3 and f2 == 8)',
          '  end',
          '  do',
          '    local blk = "(" .. string.rep("c", 40) .. ")"',
          '    local s = string.rep("a", 10) .. blk .. blk',
          '    local f1, f2 = s:find("^a*a*(%b())%1")',
          '    ok(f1 == 1 and f2 == 94)',
          '  end',
          '  do',
          '    local blk = "(" .. string.rep("c", 10) .. ")aaaaa"',
          '    local s = string.rep("a", 10) .. blk .. blk',
          '    local f1, f2 = s:find("^a*a*(%b()aaaaa)%1")',
          '    ok(f1 == 1 and f2 == 44)',
          '  end',
          '  do',
          '    local cnt, tot = 0, 0',
          '    for m in ("(a)(bb)(ccc)"):gmatch("%b()") do cnt = cnt + 1 tot = tot + #m end',
          '    ok(cnt == 3 and tot == 12)',
          '  end',
          '  do',
          '    local s = string.rep("a", 10) .. "[hello]"',
          '    local f1, f2 = s:find("^a*a*%b[]")',
          '    ok(f1 == 1 and f2 == 17)',
          '  end',
          '  do',
          '    local s = string.rep("a", 10) .. "((x)(y))"',
          '    local f1, f2 = s:find("^a*a*%b()")',
          '    ok(f1 == 1 and f2 == 18)',
          '  end',
          '  do',
          '    local s = string.rep("a", 10) .. "bbb"',
          '    ok(s:find("^a*a*%b()z") == nil)',
          '  end',
          '  do',
          '    local s = string.rep("a", 5) .. string.rep("(", 100) .. string.rep("c", 10) .. string.rep(")", 100)',
          '    local f1, f2 = s:find("^a*a*%b()")',
          '    ok(f1 == 1 and f2 == 215)',
          '  end',
          '  do',
          '    local s = string.rep("a", 12)',
          '    local f1, f2 = s:find("^a*a*%baa")',
          '    ok(f1 == 1 and f2 == 12)',
          '  end',
          '  do',
          '    local s = string.rep("a", 10) .. "(x)[y]"',
          '    local f1, f2 = s:find("^a*a*%b()%b[]")',
          '    ok(f1 == 1 and f2 == 16)',
          '  end',
          '  do',
          '    local s = string.rep("a", 5) .. "(x)[x]{x}<x>/x\\\\|x!@x#$x%^x&"',
          '    local p = "^a*a*%b()%b[]%b{}%b<>%b/\\\\%b|!%b@#%b$%%b^&"',
          '    local f1, f2 = s:find(p)',
          '    ok(f1 == 1 and f2 == 32)',
          '  end',
          'end',
          'callbacks:add("frame", function() run() ab7_ran = (ab7_ran or 0) + 1 end)',
        ].join('\n'));
        expect(rc === 0, 'scenario ab7: the fidelity script should load', { rc });
        const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
        const errBefore = stat(STAT.ERROR_COUNT);
        runFrames(1);
        const checks = readGlobal('ab7_checks');
        const failed = readGlobal('ab7_failed');
        const ran = readGlobal('ab7_ran');
        const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore;
        const errors = stat(STAT.ERROR_COUNT) - errBefore;
        expect(ran === 1, 'scenario ab7: the fidelity frame callback must run', { ran });
        expect(failed === 0 && checks === 12,
          'scenario ab7: every FIX10 fidelity check must pass exactly (12 ok() calls)',
          { checks, failed });
        expect(quotaErrors === 0 && errors === 0,
          'scenario ab7: legitimate shapes must record zero errors of any kind',
          { quotaErrors, errors });
        result.scenarios.ab7_legit_fidelity = {
          ran: 'frame callback, 1 frame, DEFAULT quota',
          checks, failed, quotaErrorCount: quotaErrors, errorCount: errors,
        };
      }
    }


    // ---- ac. FIX11: starts x balance-scan floor ----
    {
      // The FIX11 re-review HOLD: starts x B with NO segment.
      // FIX10 claimed the balance run term prices the candidate-
      // start dimension (F * B would double-count), but that fails
      // when the gate byte breaks the open runs: a%b()z over
      // ("a(" x1400) c^900000 (")" x1400) charged 1,947,910 total
      // (balance run term 986,301 — 1400 isolated '(' runs at
      // binomial(3,2) = 3 each plus binomial(1402,2) = 982,101 for
      // the ')' run; literal F * W = 1400 x 7 = 9,800; B/16 one
      // scan; base/analysis/scan charge the rest), fitting the 5M
      // frame AND 50M load budgets, while each of the 1400 starts
      // rescanned a ~904,199-byte span: 813 ms/frame, 818 ms at
      // load, 812 ms for a gmatch first iteration (measured
      // pre-FIX11 on this machine, probe before the fix). FIX11
      // adds a starts floor F * B/16 after the segment product and
      // the literal max, whenever startsFactor holds (unanchored
      // find/match/gsub, always gmatch) and a %b item is reachable
      // from a candidate start — F exactly the literal term's
      // candidate-start count (gate-charset count, or nEff when a
      // blocker/no gate leaves every start a candidate), /16 like
      // the other linear scan terms, never multiplied by the
      // product. Probe floor: 1400 x 904,199/16 = 79,117,412,
      // rejected in the precharge at both budgets. Anchored
      // patterns try one start and keep the B/16 floor only.
      // Gmatch audit: the floor lands in c1/firstTerm, paid by the
      // first iteration of EVERY invocation; later iterations scan
      // starts from an advanced iterator position — a suffix of
      // the starts c1 priced, never a rescan of earlier starts —
      // so c2/itTerm keeps its one-scan max(Rb, B)/16 floor.
      // Small-block fidelity: B is the exact block span, so
      // repeated small blocks pay F * blockSpan/16, not F * nEff.

      const acFrame = (label, setup) => {
        restartWith([
          'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
          ...setup,
          'ac_exact = 0',
          'callbacks:add("frame", function()',
          '  local v = (frame_n or 0) + 1',
          '  frame_n = v',
          '  local op = (v - 1) % 3',
          '  if op == 0 then',
          '    if big:find(pat) == nil then ac_exact = ac_exact + 1 end',
          '  elseif op == 1 then',
          '    if string.match(big, pat) == nil then ac_exact = ac_exact + 1 end',
          '  else',
          '    local g, n = string.gsub(big, pat, "x")',
          '    if n == 0 and #g == #big then ac_exact = ac_exact + 1 end',
          '  end',
          'end)',
        ].join('\n'));
        const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
        const errBefore = stat(STAT.ERROR_COUNT);
        const ms20 = runFrames(20);
        const out = {
          hostFrames: readGlobal('host_frames'),
          exact: readGlobal('ac_exact'),
          quotaErrors: stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore,
          errors: stat(STAT.ERROR_COUNT) - errBefore,
          code: stat(STAT.LAST_ERROR_CODE),
          ms20, msPerFrame: ms20 / 20,
        };
        expect(out.hostFrames >= 20, `scenario ${label}: frames must keep advancing`, out);
        expect(ms20 < 1000, `scenario ${label}: inside the 50 ms/frame deadline`, out);
        return out;
      };
      const acContained = (label, out) => {
        expect(out.quotaErrors === 20,
          `scenario ${label}: every frame must end in a quota error (20/20)`, out);
        expect(out.errors === 20, `scenario ${label}: 20 quota errors / 20 frames`, out);
        expect(out.code === ERR.QUOTA_INSTR,
          `scenario ${label}: error code should be quota-instructions`, out);
      };
      const acFitting = (label, out) => {
        expect(out.exact === 20,
          `scenario ${label}: every scaled call must return the exact nil/0 result`, out);
        expect(out.quotaErrors === 0 && out.errors === 0,
          `scenario ${label}: a scaled-to-budget call must fit the frame budget AND deadline`, out);
      };
      const acLoads = (label, setup, contained, withGmatch) => {
        const ops = [
          ['find', contained ? 'return big:find(pat)'
            : 'ac_ok = (big:find(pat) == nil) and 1 or 0'],
          ['match', contained ? 'return string.match(big, pat)'
            : 'ac_ok = (string.match(big, pat) == nil) and 1 or 0'],
          ['gsub', contained ? 'local g, n = string.gsub(big, pat, "x") return g, n'
            : 'local g, n = string.gsub(big, pat, "x") ac_ok = (n == 0 and #g == #big) and 1 or 0'],
        ];
        if (withGmatch) {
          ops.push(['gmatch-first', contained ? 'local it = big:gmatch(pat) return it()'
            : 'local it = big:gmatch(pat) ac_ok = (it() == nil) and 1 or 0']);
        }
        const loads = {};
        for (const [op, tail] of ops) {
          const t0 = performance.now();
          const rc = restart([...setup, tail].join('\n'));
          const loadMs = performance.now() - t0;
          expect(loadMs < 500,
            `scenario ${label} (${op}): inside the 500 ms load deadline`, { rc, loadMs });
          if (contained) {
            expect(rc === -4,
              `scenario ${label} (${op}): the load must fail contained`, { rc, loadMs });
            const code = stat(STAT.LAST_ERROR_CODE);
            expect(code === ERR.QUOTA_INSTR,
              `scenario ${label} (${op}): quota-instructions classification`, { code });
            loads[op] = { loadRc: rc, loadMs, lastErrorCode: code };
          } else {
            const ok = readGlobal('ac_ok');
            expect(rc === 0, `scenario ${label} (${op}): the scaled load must fit`, { rc, loadMs });
            expect(ok === 1, `scenario ${label} (${op}): exact nil/0 result`, { ok });
            loads[op] = { loadRc: rc, loadMs, exact: ok };
          }
        }
        if (contained) {
          const msg = copyLastError();
          expect(msg.text.includes('MGS_QUOTA') && msg.text.includes('instruction'),
            `scenario ${label}: the message must carry the MGS_QUOTA marker`, msg);
          expect(load('ac_after = 5') === 0,
            `scenario ${label}: a good load must succeed right after (host alive)`);
          expect(readGlobal('ac_after') === 5,
            `scenario ${label}: the good load must have actually run`);
        }
        return loads;
      };

      // ac1: the HOLD shape, frame containment (was 813 ms/frame
      // at a fitting 1,947,910 charge; rejection pre-delegation).
      {
        const out = acFrame('ac1', [
          'big = string.rep("a(", 1400) .. string.rep("c", 900000) .. string.rep(")", 1400)',
          'pat = "a%b()z"',
        ]);
        acContained('ac1', out);
        result.scenarios.ac1_starts_frame = {
          probe: 'rotate find/match/gsub of a%b()z over ("a(" x1400) c^900000 (")" x1400), DEFAULT quota (was 813 ms/frame)',
          charge: 'F = 1400 gate starts; B = 904,199; floor 1400 x 904,199/16 = 79,117,412 > 5M (old total 1,947,910 fit: run term 986,301, literal 9,800, B/16 one scan)',
          ...out,
        };
      }

      // ac2: load containment, find/match/gsub/gmatch-first (was
      // 818 ms at load under the same fitting charge; gmatch
      // creation fits, first iteration trips on c1's floor).
      {
        const loads = acLoads('ac2', [
          'local big = string.rep("a(", 1400) .. string.rep("c", 900000) .. string.rep(")", 1400)',
          'local pat = "a%b()z"',
        ], true, true);
        result.scenarios.ac2_starts_load = {
          probe: 'top-level find/match/gsub/gmatch-first of a%b()z over ("a(" x1400) c^900000 (")" x1400) (load 50M/500 ms, was 818 ms)',
          charge: 'floor 79,117,412 > 50M (old total 1,947,910 fit the load budget too)',
          loads,
        };
      }

      // ac3: gmatch audit — first-iteration frame containment
      // (was 812 ms), plus the blocker-gate variant at load:
      // %b()z has no gate item, so F = nEff; its old load charge
      // fit (the literal nEff x W = 5,416,800 already contained
      // frames, but not the 50M load budget).
      {
        restartWith([
          'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
          'big = string.rep("a(", 1400) .. string.rep("c", 900000) .. string.rep(")", 1400)',
          'pat = "a%b()z"',
          'callbacks:add("frame", function() local it = big:gmatch(pat) local v = it() end)',
        ].join('\n'));
        const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
        const errBefore = stat(STAT.ERROR_COUNT);
        const ms20 = runFrames(20);
        const out = {
          hostFrames: readGlobal('host_frames'),
          quotaErrors: stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore,
          errors: stat(STAT.ERROR_COUNT) - errBefore,
          code: stat(STAT.LAST_ERROR_CODE),
          ms20, msPerFrame: ms20 / 20,
        };
        expect(out.hostFrames >= 20, 'scenario ac3: frames must keep advancing', out);
        expect(ms20 < 1000, 'scenario ac3: inside the 50 ms/frame deadline', out);
        expect(out.quotaErrors === 20 && out.errors === 20,
          'scenario ac3: every gmatch first iteration must end in a quota error (20/20)', out);
        expect(out.code === ERR.QUOTA_INSTR,
          'scenario ac3: error code should be quota-instructions', out);
        result.scenarios.ac3_gmatch_frame = {
          probe: 'gmatch a%b()z over ("a(" x1400) c^900000 (")" x1400), first iteration per frame, DEFAULT quota (was 812 ms)',
          charge: 'c1 floor 79,117,412 > 5M; c2/itTerm keeps max(Rb, B)/16 one-scan floor (later iterations scan a suffix of the priced starts)',
          ...out,
        };
        const loads = acLoads('ac3-blocker', [
          'local big = string.rep("(", 1400) .. string.rep("c", 900000) .. string.rep(")", 1400)',
          'local pat = "%b()z"',
        ], true, true);
        result.scenarios.ac3_blocker_gate_load = {
          probe: 'top-level find/match/gsub/gmatch-first of %b()z over "(" x1400 c^900000 ")" x1400 (load 50M/500 ms)',
          charge: 'no gate item: F = nEff = 902,800; B = 902,800; floor 902,800^2/16 = 50,940,490,000 >> 50M (old total 6,376,794 fit: literal 5,416,800, run term 1,964,202)',
          loads,
        };
      }

      // ac4: scaled FITTING, frame + load (calibration pin for
      // F * B/16: the floor dominates the charge and the matcher
      // really rescans the span at every start, so zero quota
      // errors is the deadline proof via the forced
      // post-delegation clock read; sized to ~52% of each budget
      // so the real per-start rescan work (~26 ms/frame measured)
      // keeps deadline margin under machine load).
      {
        const out = acFrame('ac4', [
          'big = string.rep("a(", 75) .. string.rep("c", 450000) .. string.rep(")", 75)',
          'pat = "a%b()z"',
        ]);
        acFitting('ac4', out);
        result.scenarios.ac4_starts_scaled_frame = {
          probe: 'rotate find/match/gsub of a%b()z over ("a(" x75) c^450000 (")" x75), DEFAULT quota',
          charge: 'F = 75; B = 450,224; floor 75 x 450,224/16 = 2,110,500; total 2,589,761 of 5M (base 28,140 + analysis 896 + scan 450,225 + floor)',
          ...out,
        };
        const loads = acLoads('ac4', [
          'local big = string.rep("a(", 550) .. string.rep("c", 750000) .. string.rep(")", 550)',
          'local pat = "a%b()z"',
        ], false, false);
        result.scenarios.ac4_starts_scaled_load = {
          probe: 'top-level find/match/gsub of a%b()z over ("a(" x550) c^750000 (")" x550) (load 50M/500 ms)',
          charge: 'F = 550; B = 751,649; floor 550 x 751,649/16 = 25,837,934; total 26,637,459 of 50M',
          loads,
        };
      }

      // ac5: gmatch small-block fidelity at scale — repeated
      // small balanced blocks keep B at the 42-byte block span,
      // so the floor stays proportional to the block, not the
      // subject: gate-pattern blocks and pure-%b blocks (the
      // blocker-gate F = nEff case) both iterate exact in one
      // frame at DEFAULT quota.
      {
        restartWith([
          'big = string.rep("a(" .. string.rep("c", 40) .. ")z", 5000)',
          'ac5_count = 0',
          'ac5_total = 0',
          'callbacks:add("frame", function()',
          '  for m in big:gmatch("a%b()z") do',
          '    ac5_count = ac5_count + 1',
          '    ac5_total = ac5_total + #m',
          '  end',
          '  ac5_ran = (ac5_ran or 0) + 1',
          'end)',
        ].join('\n'));
        const q0 = stat(STAT.QUOTA_ERROR_COUNT);
        const e0 = stat(STAT.ERROR_COUNT);
        const ms1 = runFrames(1);
        const fit = {
          ran: readGlobal('ac5_ran'),
          count: readGlobal('ac5_count'),
          total: readGlobal('ac5_total'),
          quotaErrors: stat(STAT.QUOTA_ERROR_COUNT) - q0,
          errors: stat(STAT.ERROR_COUNT) - e0,
          ms1,
        };
        expect(fit.ran === 1 && fit.count === 5000 && fit.total === 220000,
          'scenario ac5: 5000 exact gmatch blocks of 44 bytes', fit);
        expect(fit.quotaErrors === 0 && fit.errors === 0,
          'scenario ac5: small-block gmatch must fit budget AND deadline', fit);
        result.scenarios.ac5_gmatch_small_blocks = {
          probe: 'gmatch a%b()z over 5000x a(c^40)z in one frame, DEFAULT quota',
          charge: 'F = 5000; B = 42 (block span, subject 220,000); floor 5000 x 42/16 = 13,125; c1 term max(run 30,000, literal 35,000, floor) = 35,000; c2 = 4 + 42/16 = 6 per later iteration',
          ...fit,
        };
        restartWith([
          'big = string.rep("(" .. string.rep("c", 40) .. ")", 5000)',
          'ac5_count = 0',
          'ac5_total = 0',
          'callbacks:add("frame", function()',
          '  for m in big:gmatch("%b()") do',
          '    ac5_count = ac5_count + 1',
          '    ac5_total = ac5_total + #m',
          '  end',
          '  ac5_ran = (ac5_ran or 0) + 1',
          'end)',
        ].join('\n'));
        const q1 = stat(STAT.QUOTA_ERROR_COUNT);
        const e1 = stat(STAT.ERROR_COUNT);
        const ms2 = runFrames(1);
        const fit2 = {
          ran: readGlobal('ac5_ran'),
          count: readGlobal('ac5_count'),
          total: readGlobal('ac5_total'),
          quotaErrors: stat(STAT.QUOTA_ERROR_COUNT) - q1,
          errors: stat(STAT.ERROR_COUNT) - e1,
          ms1: ms2,
        };
        expect(fit2.ran === 1 && fit2.count === 5000 && fit2.total === 210000,
          'scenario ac5-pure: 5000 exact pure-%b gmatch blocks of 42 bytes', fit2);
        expect(fit2.quotaErrors === 0 && fit2.errors === 0,
          'scenario ac5-pure: pure-%b small-block gmatch must fit budget AND deadline', fit2);
        result.scenarios.ac5_gmatch_pure_small_blocks = {
          probe: 'gmatch %b() over 5000x (c^40) in one frame, DEFAULT quota',
          charge: 'no gate: F = nEff = 210,000; B = 42; c1 floor 210,000 x 42/16 = 551,250; c2 = 6 per later iteration',
          ...fit2,
        };
      }

      // ac6: legitimate starts+%b fidelity (frame callback,
      // exact results, zero errors) — anchored and single-start
      // %b over one huge span (no starts floor / F = 1), repeated
      // small blocks, capture-%b backreference, open==close,
      // no-open nil, nested, multiple pairs, frontier+gate.
      {
        const rc = restart([
          'ac6_checks = 0',
          'ac6_failed = 0',
          'local function ok(cond)',
          '  ac6_checks = ac6_checks + 1',
          '  if not cond then ac6_failed = ac6_failed + 1 end',
          'end',
          'local function run()',
          '  do',
          '    local s = "a(" .. string.rep("c", 400000) .. ")z"',
          '    local f1, f2 = s:find("^a%b()z")',
          '    ok(f1 == 1 and f2 == 400004)',
          '  end',
          '  do',
          '    local s = "a(" .. string.rep("c", 400000) .. ")z"',
          '    local f1, f2 = s:find("a%b()z")',
          '    ok(f1 == 1 and f2 == 400004)',
          '  end',
          '  do',
          '    local s = string.rep("a(" .. string.rep("c", 40) .. ")z", 100)',
          '    local f1, f2 = s:find("a%b()z")',
          '    ok(f1 == 1 and f2 == 44)',
          '    local g, n = string.gsub(s, "a%b()z", "x")',
          '    ok(n == 100 and #g == 100)',
          '  end',
          '  do',
          '    local s = string.rep("(" .. string.rep("c", 40) .. ")z", 100)',
          '    local f1, f2 = s:find("%b()z")',
          '    ok(f1 == 1 and f2 == 43)',
          '  end',
          '  do',
          '    local blk = "(" .. string.rep("c", 40) .. ")"',
          '    local s = "a" .. blk .. blk .. "z"',
          '    local f1, f2 = s:find("a(%b())%1z")',
          '    ok(f1 == 1 and f2 == 86)',
          '  end',
          '  do',
          '    local s = "aa" .. string.rep("c", 40) .. "az"',
          '    local f1, f2 = s:find("a%baaz")',
          '    ok(f1 == 1 and f2 == 44)',
          '  end',
          '  do',
          '    ok(string.rep("a", 1000):find("a%b()z") == nil)',
          '  end',
          '  do',
          '    local f1, f2 = ("a((x)(y))z"):find("a%b()z")',
          '    ok(f1 == 1 and f2 == 10)',
          '  end',
          '  do',
          '    local f1, f2 = ("a(x)[y]z"):find("a%b()%b[]z")',
          '    ok(f1 == 1 and f2 == 8)',
          '  end',
          '  do',
          '    local cap = ("a(hello)z"):match("a(%b())z")',
          '    ok(cap == "(hello)")',
          '  end',
          '  do',
          '    local f1, f2 = (" a(x)z"):find("%f[%a]a%b()z")',
          '    ok(f1 == 2 and f2 == 6)',
          '  end',
          'end',
          'callbacks:add("frame", function() run() ac6_ran = (ac6_ran or 0) + 1 end)',
        ].join('\n'));
        expect(rc === 0, 'scenario ac6: the fidelity script should load', { rc });
        const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
        const errBefore = stat(STAT.ERROR_COUNT);
        runFrames(1);
        const checks = readGlobal('ac6_checks');
        const failed = readGlobal('ac6_failed');
        const ran = readGlobal('ac6_ran');
        const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore;
        const errors = stat(STAT.ERROR_COUNT) - errBefore;
        expect(ran === 1, 'scenario ac6: the fidelity frame callback must run', { ran });
        expect(failed === 0 && checks === 12,
          'scenario ac6: every FIX11 fidelity check must pass exactly (12 ok() calls)',
          { checks, failed });
        expect(quotaErrors === 0 && errors === 0,
          'scenario ac6: legitimate shapes must record zero errors of any kind',
          { quotaErrors, errors });
        result.scenarios.ac6_legit_fidelity = {
          ran: 'frame callback, 1 frame, DEFAULT quota',
          checks, failed, quotaErrorCount: quotaErrors, errorCount: errors,
        };
      }
    }


    // ---- ad. FIX12: sequential %b width S = min(nEff, sum Bi) ----
    {
      // The FIX12 re-review HOLD: starts x sum of sequential %b
      // spans. FIX11's audit claimed sequential %b items' disjoint
      // spans make one B per start the right dimension — disjoint
      // bounds the SUM by the subject, not by the largest span.
      // "a" .. ("%b()a" x500) .. "z" over ("a(c^1045)") x1000
      // charged 3,935,913 total (literal F * W = 1000 x 2502 =
      // 2,502,000; FIX11 floor F * B/16 = 65,437 at B = 1047, one
      // block; base 65,657 + analysis 320,256 + scan 1,048,000),
      // fitting the 5M frame budget, while each of the 1000 starts
      // walked up to 500 sequential blocks: 271 ms/frame, 267 ms
      // for a gmatch first iteration, measured pre-FIX12 on this
      // machine (probe before the fix). Load-scaled (128-byte
      // blocks x8000, 1000 items) charged 41,744,569 fitting the
      // 50M load budget and burned 734 ms at load. FIX12 prices
      // the sequential width S = min(nEff, sum over %b ITEMS of
      // Bi), Bi the exact span of the item's pair (occurrences
      // summed, distinct pairs scanned once — no new scans), in
      // every width dimension: starts floor F * S/16, segment
      // product wf = max(W, S) in firstTerm and itTerm, bare
      // floor S/16, per-iteration balance floor max(Rb, S)/16.
      // Probe: S = min(1,048,000, 500 x 1047) = 523,500, floor
      // 1000 x 523,500/16 = 32,718,750, total 34,152,663 —
      // rejected at the frame budget (the same shape fits the
      // load budget at that total and burns ~279 ms, inside the
      // 500 ms load deadline). Load shape: S = min(1,024,000,
      // 1000 x 127) = 127,000, floor 8000 x 127,000/16 =
      // 63,500,000, total 65,228,569 — rejected at load. The
      // min(nEff, ...) cap is the disjointness bound itself (one
      // attempt's successful spans are disjoint, a failing scan
      // walks at most to the end), pinned on the passing side by
      // ad5; S >= B with equality for one %b item, so ac5/ac6
      // and every single-item charge are unchanged.

      const adFrame = (label, setup) => {
        restartWith([
          'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
          ...setup,
          'ad_exact = 0',
          'callbacks:add("frame", function()',
          '  local v = (frame_n or 0) + 1',
          '  frame_n = v',
          '  local op = (v - 1) % 3',
          '  if op == 0 then',
          '    if big:find(pat) == nil then ad_exact = ad_exact + 1 end',
          '  elseif op == 1 then',
          '    if string.match(big, pat) == nil then ad_exact = ad_exact + 1 end',
          '  else',
          '    local g, n = string.gsub(big, pat, "x")',
          '    if n == 0 and #g == #big then ad_exact = ad_exact + 1 end',
          '  end',
          'end)',
        ].join('\n'));
        const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
        const errBefore = stat(STAT.ERROR_COUNT);
        const ms20 = runFrames(20);
        const out = {
          hostFrames: readGlobal('host_frames'),
          exact: readGlobal('ad_exact'),
          quotaErrors: stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore,
          errors: stat(STAT.ERROR_COUNT) - errBefore,
          code: stat(STAT.LAST_ERROR_CODE),
          ms20, msPerFrame: ms20 / 20,
        };
        expect(out.hostFrames >= 20, `scenario ${label}: frames must keep advancing`, out);
        expect(ms20 < 1000, `scenario ${label}: inside the 50 ms/frame deadline`, out);
        return out;
      };
      const adContained = (label, out) => {
        expect(out.quotaErrors === 20,
          `scenario ${label}: every frame must end in a quota error (20/20)`, out);
        expect(out.errors === 20, `scenario ${label}: 20 quota errors / 20 frames`, out);
        expect(out.code === ERR.QUOTA_INSTR,
          `scenario ${label}: error code should be quota-instructions`, out);
      };
      const adFitting = (label, out) => {
        expect(out.exact === 20,
          `scenario ${label}: every scaled call must return the exact nil/0 result`, out);
        expect(out.quotaErrors === 0 && out.errors === 0,
          `scenario ${label}: a scaled-to-budget call must fit the frame budget AND deadline`, out);
      };
      const adLoads = (label, setup, contained, withGmatch) => {
        const ops = [
          ['find', contained ? 'return big:find(pat)'
            : 'ad_ok = (big:find(pat) == nil) and 1 or 0'],
          ['match', contained ? 'return string.match(big, pat)'
            : 'ad_ok = (string.match(big, pat) == nil) and 1 or 0'],
          ['gsub', contained ? 'local g, n = string.gsub(big, pat, "x") return g, n'
            : 'local g, n = string.gsub(big, pat, "x") ad_ok = (n == 0 and #g == #big) and 1 or 0'],
        ];
        if (withGmatch) {
          ops.push(['gmatch-first', contained ? 'local it = big:gmatch(pat) return it()'
            : 'local it = big:gmatch(pat) ad_ok = (it() == nil) and 1 or 0']);
        }
        const loads = {};
        for (const [op, tail] of ops) {
          const t0 = performance.now();
          const rc = restart([...setup, tail].join('\n'));
          const loadMs = performance.now() - t0;
          expect(loadMs < 500,
            `scenario ${label} (${op}): inside the 500 ms load deadline`, { rc, loadMs });
          if (contained) {
            expect(rc === -4,
              `scenario ${label} (${op}): the load must fail contained`, { rc, loadMs });
            const code = stat(STAT.LAST_ERROR_CODE);
            expect(code === ERR.QUOTA_INSTR,
              `scenario ${label} (${op}): quota-instructions classification`, { code });
            loads[op] = { loadRc: rc, loadMs, lastErrorCode: code };
          } else {
            const ok = readGlobal('ad_ok');
            expect(rc === 0, `scenario ${label} (${op}): the scaled load must fit`, { rc, loadMs });
            expect(ok === 1, `scenario ${label} (${op}): exact nil/0 result`, { ok });
            loads[op] = { loadRc: rc, loadMs, exact: ok };
          }
        }
        if (contained) {
          const msg = copyLastError();
          expect(msg.text.includes('MGS_QUOTA') && msg.text.includes('instruction'),
            `scenario ${label}: the message must carry the MGS_QUOTA marker`, msg);
          expect(load('ad_after = 5') === 0,
            `scenario ${label}: a good load must succeed right after (host alive)`);
          expect(readGlobal('ad_after') === 5,
            `scenario ${label}: the good load must have actually run`);
        }
        return loads;
      };

      // ad1: the HOLD shape, frame containment (was 271 ms/frame
      // at a fitting 3,935,913 charge; rejection pre-delegation).
      {
        const out = adFrame('ad1', [
          'big = string.rep("a(" .. string.rep("c", 1045) .. ")", 1000)',
          'pat = "a" .. string.rep("%b()a", 500) .. "z"',
        ]);
        adContained('ad1', out);
        result.scenarios.ad1_sequential_frame = {
          probe: 'rotate find/match/gsub of "a"..("%b()a" x500).."z" over ("a(c^1045)") x1000, DEFAULT quota (was 271 ms/frame)',
          charge: 'F = 1000; S = min(1048000, 500 x 1047) = 523500; floor 1000 x 523500/16 = 32718750; total 34152663 > 5M (old total 3935913 fit: literal 2502000, F*B/16 65437)',
          ...out,
        };
      }

      // ad2: load containment on the load-scaled shape,
      // find/match/gsub/gmatch-first (was 734 ms at load under a
      // fitting 41,744,569 charge).
      {
        const loads = adLoads('ad2', [
          'local big = string.rep("a(" .. string.rep("c", 125) .. ")", 8000)',
          'local pat = "a" .. string.rep("%b()a", 1000) .. "z"',
        ], true, true);
        result.scenarios.ad2_sequential_load = {
          probe: 'top-level find/match/gsub/gmatch-first of "a"..("%b()a" x1000).."z" over ("a(c^125)") x8000 (load 50M/500 ms, was 734 ms)',
          charge: 'F = 8000; S = min(1024000, 1000 x 127) = 127000; floor 8000 x 127000/16 = 63500000; total 65228569 > 50M (old total 41744569 fit)',
          loads,
        };
      }

      // ad3: gmatch audit — first-iteration frame containment of
      // the HOLD shape (was 267 ms; the floor lands in c1), plus
      // the segment variant at load: a*a* before the sequential
      // items carries wf = max(W, S) in the segment product of
      // BOTH firstTerm and itTerm (c2), contained pre-delegation.
      {
        restartWith([
          'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
          'big = string.rep("a(" .. string.rep("c", 1045) .. ")", 1000)',
          'pat = "a" .. string.rep("%b()a", 500) .. "z"',
          'callbacks:add("frame", function() local it = big:gmatch(pat) local v = it() end)',
        ].join('\n'));
        const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
        const errBefore = stat(STAT.ERROR_COUNT);
        const ms20 = runFrames(20);
        const out = {
          hostFrames: readGlobal('host_frames'),
          quotaErrors: stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore,
          errors: stat(STAT.ERROR_COUNT) - errBefore,
          code: stat(STAT.LAST_ERROR_CODE),
          ms20, msPerFrame: ms20 / 20,
        };
        expect(out.hostFrames >= 20, 'scenario ad3: frames must keep advancing', out);
        expect(ms20 < 1000, 'scenario ad3: inside the 50 ms/frame deadline', out);
        expect(out.quotaErrors === 20 && out.errors === 20,
          'scenario ad3: every gmatch first iteration must end in a quota error (20/20)', out);
        expect(out.code === ERR.QUOTA_INSTR,
          'scenario ad3: error code should be quota-instructions', out);
        result.scenarios.ad3_gmatch_frame = {
          probe: 'gmatch "a"..("%b()a" x500).."z" over ("a(c^1045)") x1000, first iteration per frame, DEFAULT quota (was 267 ms)',
          charge: 'c1 floor 32718750 > 5M; itTerm/c2 carries wf = max(W, S) product factor and max(Rb, S)/16 balance floor',
          ...out,
        };
        const loads = adLoads('ad3-seg', [
          'local big = string.rep("a(" .. string.rep("c", 1045) .. ")", 1000)',
          'local pat = "a*a*" .. string.rep("%b()a", 500) .. "z"',
        ], true, true);
        result.scenarios.ad3_segment_load = {
          probe: 'top-level find/match/gsub/gmatch-first of "a*a*"..("%b()a" x500).."z" over ("a(c^1045)") x1000 (load 50M/500 ms)',
          charge: 'segment product wf = max(W=2505, S=523500); firstTerm saturates, itTerm = 3 x 523500; contained pre-delegation',
          loads,
        };
      }

      // ad4: scaled FITTING, frame + load (calibration pin for
      // F * S/16: the floor dominates the charge and the matcher
      // really walks the sequential blocks at every start, so
      // zero quota errors is the deadline proof via the forced
      // post-delegation clock read; sized to ~46% / ~53% of each
      // budget so the real sequential-walk work keeps deadline
      // margin under machine load, like ac4).
      {
        const out = adFrame('ad4', [
          'big = string.rep("a(" .. string.rep("c", 1045) .. ")", 250)',
          'pat = "a" .. string.rep("%b()a", 120) .. "z"',
        ]);
        adFitting('ad4', out);
        result.scenarios.ad4_sequential_scaled_frame = {
          probe: 'rotate find/match/gsub of "a"..("%b()a" x120).."z" over ("a(c^1045)") x250, DEFAULT quota',
          charge: 'F = 250; S = min(262000, 120 x 1047) = 125640; floor 250 x 125640/16 = 1963125; total 2318594 of 5M (base 16413 + analysis 77056 + scan 262000 + floor)',
          ...out,
        };
        const loads = adLoads('ad4', [
          'local big = string.rep("a(" .. string.rep("c", 253) .. ")", 3500)',
          'local pat = "a" .. string.rep("%b()a", 450) .. "z"',
        ], false, false);
        result.scenarios.ad4_sequential_scaled_load = {
          probe: 'top-level find/match/gsub of "a"..("%b()a" x450).."z" over ("a(c^253)") x3500 (load 50M/500 ms)',
          charge: 'F = 3500; S = min(896000, 450 x 255) = 114750; floor 3500 x 114750/16 = 25101562; total 26341959 of 50M',
          loads,
        };
      }

      // ad5: legitimate multi-%b fidelity (frame callback, exact
      // results, zero errors) — sequential match/fail, multiple
      // pairs, nested sequential, capture-%b backreference,
      // open==close sequential, segment+sequential, the
      // min(nEff, sum Bi) cap passing side (300 items over a
      // 106-byte subject: uncapped sum 12600 would reject via
      // the segment product, S = 106 passes exact nil), gmatch
      // multi-%b small blocks at scale, >8 pairs sequential on
      // the fallback bound. ac5/ac6 fixtures run unchanged in
      // this suite (single-%b charges are exactly FIX11's).
      {
        const rc = restart([
          'ad5_checks = 0',
          'ad5_failed = 0',
          'local function ok(cond)',
          '  ad5_checks = ad5_checks + 1',
          '  if not cond then ad5_failed = ad5_failed + 1 end',
          'end',
          'local function run()',
          '  do',
          '    local blk = "a(" .. string.rep("c", 40) .. ")"',
          '    local s = string.rep(blk, 3) .. "z"',
          '    local f1, f2 = s:find("a" .. string.rep("%b()a", 2) .. "%b()z")',
          '    ok(f1 == 1 and f2 == 130)',
          '  end',
          '  do',
          '    local blk = "a(" .. string.rep("c", 40) .. ")"',
          '    ok(string.rep(blk, 3):find("a" .. string.rep("%b()a", 5) .. "z") == nil)',
          '  end',
          '  do',
          '    local f1, f2 = ("a(x)[y]{z}w"):find("a%b()%b[]%b{}w")',
          '    ok(f1 == 1 and f2 == 11)',
          '  end',
          '  do',
          '    local f1, f2 = ("a((x)(y))b((z))w"):find("a%b()b%b()w")',
          '    ok(f1 == 1 and f2 == 16)',
          '  end',
          '  do',
          '    local blk = "(" .. string.rep("c", 40) .. ")"',
          '    local s = "a" .. blk .. "a" .. blk .. "z"',
          '    local f1, f2 = s:find("a(%b())a%1z")',
          '    ok(f1 == 1 and f2 == 87)',
          '  end',
          '  do',
          '    local s = "a" .. string.rep("c", 40) .. "ab" .. string.rep("c", 40) .. "bz"',
          '    local f1, f2 = s:find("%baa%bbbz")',
          '    ok(f1 == 1 and f2 == 85)',
          '  end',
          '  do',
          '    local blk = "(" .. string.rep("c", 40) .. ")"',
          '    local s = string.rep("a", 10) .. blk .. "a" .. blk .. "z"',
          '    local f1, f2 = s:find("^a*a*%b()a%b()z")',
          '    ok(f1 == 1 and f2 == 96)',
          '  end',
          '  do',
          '    local blk = "(" .. string.rep("c", 40) .. ")"',
          '    local s = string.rep("a", 20) .. blk .. "a" .. blk .. "a"',
          '    ok(s:find("^a*a*" .. string.rep("%b()a", 300) .. "z") == nil)',
          '  end',
          '  do',
          '    local unit = "a(" .. string.rep("c", 40) .. ")a(" .. string.rep("c", 40) .. ")z"',
          '    local cnt, tot = 0, 0',
          '    for m in string.rep(unit, 200):gmatch("a%b()a%b()z") do cnt = cnt + 1 tot = tot + #m end',
          '    ok(cnt == 200 and tot == 17400)',
          '  end',
          '  do',
          '    local s = string.rep("a", 5) .. "(x)[x]{x}<x>/x\\\\|x!@x#$x%^x&"',
          '    local p = "^a*a*%b()%b[]%b{}%b<>%b/\\\\%b|!%b@#%b$%%b^&"',
          '    local f1, f2 = s:find(p)',
          '    ok(f1 == 1 and f2 == 32)',
          '  end',
          'end',
          'callbacks:add("frame", function() run() ad5_ran = (ad5_ran or 0) + 1 end)',
        ].join('\n'));
        expect(rc === 0, 'scenario ad5: the fidelity script should load', { rc });
        const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
        const errBefore = stat(STAT.ERROR_COUNT);
        runFrames(1);
        const checks = readGlobal('ad5_checks');
        const failed = readGlobal('ad5_failed');
        const ran = readGlobal('ad5_ran');
        const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore;
        const errors = stat(STAT.ERROR_COUNT) - errBefore;
        expect(ran === 1, 'scenario ad5: the fidelity frame callback must run', { ran });
        expect(failed === 0 && checks === 10,
          'scenario ad5: every FIX12 fidelity check must pass exactly (10 ok() calls)',
          { checks, failed });
        expect(quotaErrors === 0 && errors === 0,
          'scenario ad5: legitimate shapes must record zero errors of any kind',
          { quotaErrors, errors });
        result.scenarios.ad5_legit_fidelity = {
          ran: 'frame callback, 1 frame, DEFAULT quota',
          checks, failed, quotaErrorCount: quotaErrors, errorCount: errors,
        };
      }
    }

    // ---- ae. FIX13: repeated backref to a %b-containing capture ----
    {
      // The FIX13 re-review HOLD: repeated backreference x
      // capture-%b compare. The FIX10-FIX12 audit priced ONE
      // compare per reaching split/start (scan + compare ~2B/S),
      // but a repeated backreference compares once per
      // OCCURRENCE and W added only the capture's mandatory
      // minimum per occurrence (%b contributing 2):
      // "(a%b())" .. ("%1" x600) .. "z" over ("a(c^664)") x1200
      // charged 4,614,725 total (literal F * W = 1200 x 3008 =
      // 3,609,600, W = 1208 + 600 x 3; base 50,101 + analysis
      // 154,624 + scan 800,400; starts floor F * S/16 = 49,950
      // at S = 666) fitting the frame budget, while each start
      // captured a 667-byte block and compared it up to 600
      // times against the following identical blocks:
      // 155-184 ms/frame (152.7 ms measured pre-FIX13 on this
      // machine, probe before the fix; gmatch first iteration
      // the same; sequential k = 2 "(a%b()%b())" .. ("%1" x300)
      // over ("a(c^332)(c^332)") x1200 charged 3,465,750 and
      // burned 96.1 ms; nested "((a%b()))" .. ("%2" x600)
      // charged 4,617,381 and burned 159.6 ms; load-scaled
      // ("a(c^220)") x4500 with ("%1" x2000) charged 46,615,493
      // fitting the load budget and burned 640 ms at load).
      // FIX13: W charges each backreference to a capture
      // containing %b (directly, nested, or through an inner
      // backreference) at the capture's subject-bounded length
      // min(nEff, fixed parts + sum of Bi over the %b items
      // inside the capture) per occurrence, not the minimum —
      // Bi the exact span of each item's pair, occurrences
      // summed, distinct pairs still scanned once (no new
      // scans; >8 pairs / alloc failure price every item at
      // the fallback bound). Probe: capture length 1 + 666 =
      // 667, W = 1208 + 600 x 667 = 401,408, literal
      // 481,689,600, total 482,694,725 — rejected
      // pre-delegation at both budgets. The min(nEff, ...) cap
      // is the capture-in-subject bound (ae5 pins the passing
      // side); small blocks keep Bi at the block span.
      // Captures without %b keep the FIX8/FIX9 charge exactly.

      const aeFrame = (label, setup) => {
        restartWith([
          'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
          ...setup,
          'ae_exact = 0',
          'callbacks:add("frame", function()',
          '  local v = (frame_n or 0) + 1',
          '  frame_n = v',
          '  local op = (v - 1) % 3',
          '  if op == 0 then',
          '    if big:find(pat) == nil then ae_exact = ae_exact + 1 end',
          '  elseif op == 1 then',
          '    if string.match(big, pat) == nil then ae_exact = ae_exact + 1 end',
          '  else',
          '    local g, n = string.gsub(big, pat, "x")',
          '    if n == 0 and #g == #big then ae_exact = ae_exact + 1 end',
          '  end',
          'end)',
        ].join('\n'));
        const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
        const errBefore = stat(STAT.ERROR_COUNT);
        const ms20 = runFrames(20);
        const out = {
          hostFrames: readGlobal('host_frames'),
          exact: readGlobal('ae_exact'),
          quotaErrors: stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore,
          errors: stat(STAT.ERROR_COUNT) - errBefore,
          code: stat(STAT.LAST_ERROR_CODE),
          ms20, msPerFrame: ms20 / 20,
        };
        expect(out.hostFrames >= 20, `scenario ${label}: frames must keep advancing`, out);
        expect(ms20 < 1000, `scenario ${label}: inside the 50 ms/frame deadline`, out);
        return out;
      };
      const aeContained = (label, out) => {
        expect(out.quotaErrors === 20,
          `scenario ${label}: every frame must end in a quota error (20/20)`, out);
        expect(out.errors === 20, `scenario ${label}: 20 quota errors / 20 frames`, out);
        expect(out.code === ERR.QUOTA_INSTR,
          `scenario ${label}: error code should be quota-instructions`, out);
      };
      const aeFitting = (label, out) => {
        expect(out.exact === 20,
          `scenario ${label}: every scaled call must return the exact nil/0 result`, out);
        expect(out.quotaErrors === 0 && out.errors === 0,
          `scenario ${label}: a scaled-to-budget call must fit the frame budget AND deadline`, out);
      };
      const aeLoads = (label, setup, contained, withGmatch) => {
        const ops = [
          ['find', contained ? 'return big:find(pat)'
            : 'ae_ok = (big:find(pat) == nil) and 1 or 0'],
          ['match', contained ? 'return string.match(big, pat)'
            : 'ae_ok = (string.match(big, pat) == nil) and 1 or 0'],
          ['gsub', contained ? 'local g, n = string.gsub(big, pat, "x") return g, n'
            : 'local g, n = string.gsub(big, pat, "x") ae_ok = (n == 0 and #g == #big) and 1 or 0'],
        ];
        if (withGmatch) {
          ops.push(['gmatch-first', contained ? 'local it = big:gmatch(pat) return it()'
            : 'local it = big:gmatch(pat) ae_ok = (it() == nil) and 1 or 0']);
        }
        const loads = {};
        for (const [op, tail] of ops) {
          const t0 = performance.now();
          const rc = restart([...setup, tail].join('\n'));
          const loadMs = performance.now() - t0;
          expect(loadMs < 500,
            `scenario ${label} (${op}): inside the 500 ms load deadline`, { rc, loadMs });
          if (contained) {
            expect(rc === -4,
              `scenario ${label} (${op}): the load must fail contained`, { rc, loadMs });
            const code = stat(STAT.LAST_ERROR_CODE);
            expect(code === ERR.QUOTA_INSTR,
              `scenario ${label} (${op}): quota-instructions classification`, { code });
            loads[op] = { loadRc: rc, loadMs, lastErrorCode: code };
          } else {
            const ok = readGlobal('ae_ok');
            expect(rc === 0, `scenario ${label} (${op}): the scaled load must fit`, { rc, loadMs });
            expect(ok === 1, `scenario ${label} (${op}): exact nil/0 result`, { ok });
            loads[op] = { loadRc: rc, loadMs, exact: ok };
          }
        }
        if (contained) {
          const msg = copyLastError();
          expect(msg.text.includes('MGS_QUOTA') && msg.text.includes('instruction'),
            `scenario ${label}: the message must carry the MGS_QUOTA marker`, msg);
          expect(load('ae_after = 5') === 0,
            `scenario ${label}: a good load must succeed right after (host alive)`);
          expect(readGlobal('ae_after') === 5,
            `scenario ${label}: the good load must have actually run`);
        }
        return loads;
      };

      // ae1: the HOLD shape, frame containment (was
      // 152.7 ms/frame at a fitting 4,614,725 charge;
      // rejection pre-delegation).
      {
        const out = aeFrame('ae1', [
          'big = string.rep("a(" .. string.rep("c", 664) .. ")", 1200)',
          'pat = "(a%b())" .. string.rep("%1", 600) .. "z"',
        ]);
        aeContained('ae1', out);
        result.scenarios.ae1_backref_frame = {
          probe: 'rotate find/match/gsub of "(a%b())"..("%1" x600).."z" over ("a(c^664)") x1200, DEFAULT quota (was 152.7 ms/frame)',
          charge: 'capture length 1 + Bi 666 = 667; W = 1208 + 600 x 667 = 401408; literal 1200 x 401408 = 481689600; total 482694725 > 5M (old W = 3008, total 4614725 fit)',
          ...out,
        };
      }

      // ae2: load containment on the load-scaled shape,
      // find/match/gsub/gmatch-first (was 640 ms at load
      // under a fitting 46,615,493 charge).
      {
        const loads = aeLoads('ae2', [
          'local big = string.rep("a(" .. string.rep("c", 220) .. ")", 4500)',
          'local pat = "(a%b())" .. string.rep("%1", 2000) .. "z"',
        ], true, true);
        result.scenarios.ae2_backref_load = {
          probe: 'top-level find/match/gsub/gmatch-first of "(a%b())"..("%1" x2000).."z" over ("a(c^220)") x4500 (load 50M/500 ms, was 640 ms)',
          charge: 'capture length 1 + Bi 222 = 223; W = 4008 + 2000 x 223 = 450008; literal 4500 x 450008 = 2025036000; total 2026615493 > 50M (old total 46615493 fit)',
          loads,
        };
      }

      // ae3: gmatch audit — first-iteration frame containment
      // of the HOLD shape (was 152.7 ms; W lands in c1 via the
      // literal term), plus the sequential k = 2 capture
      // (capture sums both Bi: 1 + 334 + 334 = 669; was
      // 96.1 ms at a fitting 3,465,750) and the nested %2
      // capture (bound propagates through the outer capture;
      // was 159.6 ms at a fitting 4,617,381), frame rotate.
      {
        restartWith([
          'callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)',
          'big = string.rep("a(" .. string.rep("c", 664) .. ")", 1200)',
          'pat = "(a%b())" .. string.rep("%1", 600) .. "z"',
          'callbacks:add("frame", function() local it = big:gmatch(pat) local v = it() end)',
        ].join('\n'));
        const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
        const errBefore = stat(STAT.ERROR_COUNT);
        const ms20 = runFrames(20);
        const out = {
          hostFrames: readGlobal('host_frames'),
          quotaErrors: stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore,
          errors: stat(STAT.ERROR_COUNT) - errBefore,
          code: stat(STAT.LAST_ERROR_CODE),
          ms20, msPerFrame: ms20 / 20,
        };
        expect(out.hostFrames >= 20, 'scenario ae3: frames must keep advancing', out);
        expect(ms20 < 1000, 'scenario ae3: inside the 50 ms/frame deadline', out);
        expect(out.quotaErrors === 20 && out.errors === 20,
          'scenario ae3: every gmatch first iteration must end in a quota error (20/20)', out);
        expect(out.code === ERR.QUOTA_INSTR,
          'scenario ae3: error code should be quota-instructions', out);
        result.scenarios.ae3_gmatch_frame = {
          probe: 'gmatch "(a%b())"..("%1" x600).."z" over ("a(c^664)") x1200, first iteration per frame, DEFAULT quota (was 152.7 ms)',
          charge: 'c1 literal 481689600 > 5M (W = 401408 per-occurrence capture length)',
          ...out,
        };
        const seq = aeFrame('ae3-seq', [
          'big = string.rep("a(" .. string.rep("c", 332) .. ")(" .. string.rep("c", 332) .. ")", 1200)',
          'pat = "(a%b()%b())" .. string.rep("%1", 300) .. "z"',
        ]);
        aeContained('ae3-seq', seq);
        result.scenarios.ae3_sequential_k2_frame = {
          probe: 'rotate find/match/gsub of "(a%b()%b())"..("%1" x300).."z" over ("a(c^332)(c^332)") x1200, DEFAULT quota (was 96.1 ms/frame)',
          charge: 'capture length 1 + Bi 334 + Bi 334 = 669 (sum Bi inside capture); W = 612 + 300 x 669 = 201312; literal 241574400; total 242505750 > 5M (old total 3465750 fit)',
          ...seq,
        };
        const nested = aeFrame('ae3-nested', [
          'big = string.rep("a(" .. string.rep("c", 664) .. ")", 1200)',
          'pat = "((a%b()))" .. string.rep("%2", 600) .. "z"',
        ]);
        aeContained('ae3-nested', nested);
        result.scenarios.ae3_nested_backref_frame = {
          probe: 'rotate find/match/gsub of "((a%b()))"..("%2" x600).."z" over ("a(c^664)") x1200, DEFAULT quota (was 159.6 ms/frame)',
          charge: 'capture2 length 667 propagated nested; W = 1210 + 600 x 667 = 401410; literal 481692000; total 482697381 > 5M (old total 4617381 fit)',
          ...nested,
        };
      }

      // ae4: scaled FITTING, frame + load (exactness pin for
      // the per-occurrence Bi charge: sized ~50% of each
      // budget, the matcher really captures and compares the
      // 667-byte block at every start, and an nEff-per-
      // occurrence width would reject both shapes outright;
      // compare bytes are charged at the W item-step rate /1,
      // so zero quota errors with wide deadline margin is the
      // expected side, like the FIX8 scaled pins).
      {
        const out = aeFrame('ae4', [
          'big = string.rep("a(" .. string.rep("c", 664) .. ")", 120)',
          'pat = "(a%b())" .. string.rep("%1", 30) .. "z"',
        ]);
        aeFitting('ae4', out);
        result.scenarios.ae4_backref_scaled_frame = {
          probe: 'rotate find/match/gsub of "(a%b())"..("%1" x30).."z" over ("a(c^664)") x120, DEFAULT quota',
          charge: 'F = 120; W = 68 + 30 x 667 = 20078; literal 2409360; total 2503111 of 5M (base 5007 + analysis 8704 + scan 80040 + literal)',
          ...out,
        };
        const loads = aeLoads('ae4', [
          'local big = string.rep("a(" .. string.rep("c", 664) .. ")", 1200)',
          'local pat = "(a%b())" .. string.rep("%1", 30) .. "z"',
        ], false, false);
        result.scenarios.ae4_backref_scaled_load = {
          probe: 'top-level find/match/gsub of "(a%b())"..("%1" x30).."z" over ("a(c^664)") x1200 (load 50M/500 ms)',
          charge: 'F = 1200; W = 20078; literal 24093600; total 24952734 of 50M',
          loads,
        };
      }

      // ae5: legitimate small-block fidelity (frame callback,
      // exact results, zero errors) — capture-%b backref
      // match, gmatch small blocks at scale, sequential k = 2
      // capture, nested %2, inner-backreference propagation
      // ("(a%b())(%1)%2"), multiple pairs in one capture,
      // open==close capture, 9 pairs in one capture on the
      // fallback bound with the min(nEff, sum Bi) cap passing
      // side (uncapped fallback sum 9 x 55 = 495 per %1 over a
      // 55-byte subject; capped at 55 it passes exact),
      // fixed-suffix capture, no-open nil, anchored single
      // huge span capture+backref, gsub small blocks.
      // aa7/ab7/ac6/ad5 fixtures run unchanged in this suite
      // (captures without %b keep the FIX8/FIX9 charge).
      {
        const rc = restart([
          'ae5_checks = 0',
          'ae5_failed = 0',
          'local function ok(cond)',
          '  ae5_checks = ae5_checks + 1',
          '  if not cond then ae5_failed = ae5_failed + 1 end',
          'end',
          'local function run()',
          '  do',
          '    local blk = "a(" .. string.rep("c", 40) .. ")"',
          '    local f1, f2 = (blk .. blk .. "z"):find("(a%b())%1z")',
          '    ok(f1 == 1 and f2 == 87)',
          '  end',
          '  do',
          '    local blk = "a(" .. string.rep("c", 40) .. ")"',
          '    local cnt, tot = 0, 0',
          '    for m in string.rep(blk .. blk, 200):gmatch("(a%b())%1") do cnt = cnt + 1 tot = tot + #m end',
          '    ok(cnt == 200 and tot == 8600)',
          '  end',
          '  do',
          '    local blk = "a(" .. string.rep("c", 40) .. ")(" .. string.rep("c", 40) .. ")"',
          '    local f1, f2 = (blk .. blk .. "z"):find("(a%b()%b())%1z")',
          '    ok(f1 == 1 and f2 == 171)',
          '  end',
          '  do',
          '    local blk = "a(" .. string.rep("c", 40) .. ")"',
          '    local f1, f2 = (blk .. blk .. "z"):find("((a%b()))%2z")',
          '    ok(f1 == 1 and f2 == 87)',
          '  end',
          '  do',
          '    local blk = "a(" .. string.rep("c", 40) .. ")"',
          '    local f1, f2 = (blk .. blk .. blk .. "z"):find("(a%b())(%1)%2z")',
          '    ok(f1 == 1 and f2 == 130)',
          '  end',
          '  do',
          '    local f1, f2 = ("a[x]{y}a[x]{y}z"):find("(a%b[]%b{})%1z")',
          '    ok(f1 == 1 and f2 == 15)',
          '  end',
          '  do',
          '    local f1, f2 = ("acaacaz"):find("(%baa)%1z")',
          '    ok(f1 == 1 and f2 == 7)',
          '  end',
          '  do',
          '    local blk = "(x)[x]{x}<x>/x\\\\|x!@x#$x%^x&"',
          '    local p = "(%b()%b[]%b{}%b<>%b/\\\\%b|!%b@#%b$%%b^&)%1z"',
          '    local f1, f2 = (blk .. blk .. "z"):find(p)',
          '    ok(f1 == 1 and f2 == 55)',
          '  end',
          '  do',
          '    local blk = "(" .. string.rep("c", 40) .. ")aaaaa"',
          '    local f1, f2 = (blk .. blk):find("(%b()aaaaa)%1")',
          '    ok(f1 == 1 and f2 == 94)',
          '  end',
          '  do',
          '    ok(string.rep("a", 1000):find("(a%b())%1z") == nil)',
          '  end',
          '  do',
          '    local blk = "(" .. string.rep("c", 400000) .. ")"',
          '    local f1, f2 = (blk .. blk):find("^(%b())%1")',
          '    ok(f1 == 1 and f2 == 800004)',
          '  end',
          '  do',
          '    local blk = "a(" .. string.rep("c", 40) .. ")"',
          '    local g, n = string.gsub(string.rep(blk .. blk .. "z", 100), "(a%b())%1z", "x")',
          '    ok(n == 100 and #g == 100)',
          '  end',
          'end',
          'callbacks:add("frame", function() run() ae5_ran = (ae5_ran or 0) + 1 end)',
        ].join('\n'));
        expect(rc === 0, 'scenario ae5: the fidelity script should load', { rc });
        const quotaBefore = stat(STAT.QUOTA_ERROR_COUNT);
        const errBefore = stat(STAT.ERROR_COUNT);
        runFrames(1);
        const checks = readGlobal('ae5_checks');
        const failed = readGlobal('ae5_failed');
        const ran = readGlobal('ae5_ran');
        const quotaErrors = stat(STAT.QUOTA_ERROR_COUNT) - quotaBefore;
        const errors = stat(STAT.ERROR_COUNT) - errBefore;
        expect(ran === 1, 'scenario ae5: the fidelity frame callback must run', { ran });
        expect(failed === 0 && checks === 12,
          'scenario ae5: every FIX13 fidelity check must pass exactly (12 ok() calls)',
          { checks, failed });
        expect(quotaErrors === 0 && errors === 0,
          'scenario ae5: legitimate shapes must record zero errors of any kind',
          { quotaErrors, errors });
        result.scenarios.ae5_legit_fidelity = {
          ran: 'frame callback, 1 frame, DEFAULT quota',
          checks, failed, quotaErrorCount: quotaErrors, errorCount: errors,
        };
      }
    }

    result.asserts = 'all scenarios a-ae passed';
    return result;
  } finally {
    if (watchdog) clearTimeout(watchdog);
    call('mgs_quit', null);
  }
}
