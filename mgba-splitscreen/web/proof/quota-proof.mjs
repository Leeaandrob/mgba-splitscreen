// Family Mode Lua quota + lifecycle proof. Runs against the wasm module and
// asserts every scenario of issue #27 (wave 3): quota regression, instruction
// containment (incl. pcall/coroutine bypass attempts), memory containment,
// runtime-error survival, deferred-init lifecycle, restart semantics, and
// pcall/coroutine pass-through fidelity. Synthetic scripts only, no ROM.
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

    result.asserts = 'all scenarios a-p passed';
    return result;
  } finally {
    if (watchdog) clearTimeout(watchdog);
    call('mgs_quit', null);
  }
}
