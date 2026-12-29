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

      // Phase 2: add a host frame counter; the emulator must keep stepping.
      expect(load('callbacks:add("frame", function() host_frames = (host_frames or 0) + 1 end)') === 0,
        'scenario b: host counter script should load');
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

    result.asserts = 'all scenarios a-i passed';
    return result;
  } finally {
    if (watchdog) clearTimeout(watchdog);
    call('mgs_quit', null);
  }
}
