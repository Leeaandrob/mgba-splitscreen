const FRAMES = 600;
const INT_MIN = -2147483648;

export async function runProof(Module, scriptText) {
  if (typeof scriptText !== 'string' || !scriptText.length) {
    throw new Error('Synthetic Lua source is required');
  }
  const call = (name, returnType, argTypes = [], args = []) =>
    Module.ccall(name, returnType, argTypes, args);
  const readGlobal = (name) => {
    const bytes = new TextEncoder().encode(name);
    const ptr = Module._malloc(bytes.length);
    if (!ptr) throw new Error('malloc failed for global name');
    try {
      Module.HEAPU8.set(bytes, ptr);
      const value = call('mgs_script_get_global_int', 'number',
        ['number', 'number'], [ptr, bytes.length]);
      if (value === INT_MIN) throw new Error(`Global ${name} is unavailable`);
      return value;
    } finally {
      Module._free(ptr);
    }
  };
  const timeFrames = () => {
    const start = performance.now();
    for (let i = 0; i < FRAMES; i++) call('mgs_run_frame', null);
    return performance.now() - start;
  };

  call('mgs_init', null, ['number'], [1]);
  try {
    const init = call('mgs_script_init', 'number');
    if (init !== 0) throw new Error(`mgs_script_init returned ${init}`);
    // Phase A has an attached context but no registered frame callback.
    const baselineMs = timeFrames();
    const bytes = new TextEncoder().encode(scriptText);
    const ptr = Module._malloc(bytes.length);
    if (!ptr) throw new Error('malloc failed for Lua source');
    let load;
    try {
      Module.HEAPU8.set(bytes, ptr);
      load = call('mgs_script_load', 'number', ['number', 'number'],
        [ptr, bytes.length]);
    } finally {
      Module._free(ptr);
    }
    if (load !== 0) throw new Error(`mgs_script_load returned ${load}`);
    const sandboxOk = readGlobal('sandbox_ok');
    const libsOk = readGlobal('libs_ok');
    const initialCounter = readGlobal('frame_counter');
    if (sandboxOk !== 1 || libsOk !== 1 || initialCounter !== 0) {
      throw new Error(`Initial checks failed: sandbox=${sandboxOk}, libs=${libsOk}, counter=${initialCounter}`);
    }
    // Phase B runs the same 600-frame loop with one Lua frame callback.
    const callbackMs = timeFrames();
    const finalCounter = readGlobal('frame_counter');
    const increment = finalCounter - initialCounter;
    // mgs_run_frame budgets frameCycles per call, so a phase can cross one
    // extra video-frame boundary depending on where phase A stopped
    // mid-frame. Require at least one callback per requested frame and
    // report the raw increment instead of forcing exact equality.
    if (increment < FRAMES) {
      throw new Error(`Frame callback incremented ${increment} times; expected at least ${FRAMES} (final=${finalCounter})`);
    }
    return {
      framesPerPhase: FRAMES, sandboxOk, libsOk, initialCounter,
      finalCounter, increment,
      baselineMs, baselineMsPerFrame: baselineMs / FRAMES,
      callbackMs, callbackMsPerFrame: callbackMs / FRAMES,
      overheadMsPerFrame: (callbackMs - baselineMs) / FRAMES,
      method: '600 frames with attached context before loading Lua, then 600 frames with one frame callback; sequential wall time via performance.now()'
    };
  } finally {
    call('mgs_quit', null);
  }
}
