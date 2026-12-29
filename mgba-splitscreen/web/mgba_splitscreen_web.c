/* mgba-splitscreen in-browser emulation bridge.
 *
 * Compiles libmgba to WebAssembly (single-threaded) and exposes a small C API
 * the frontend drives: N GBA instances linked through mGBA's lockstep
 * coordinator, stepped cooperatively on the JS thread (one frame per call),
 * mirroring mgba-splitscreen's desktop wrapper (EmulationManager + GbaInstance).
 *
 * Exported functions (all prefixed mgs_):
 *   mgs_init(count)                  create `count` cores + platform link cable
 *   mgs_load_rom(ptr, len)           load the same ROM bytes into every core
 *   mgs_run_frame()                  advance every non-asleep core one frame
 *   mgs_get_video(player) -> ptr     RGBA8888 frame buffer (dynamic dimensions)
 *   mgs_get_video_width/height(player) -> current frame dimensions
 *   mgs_set_keys(player, keys)       GBA key mask (active-high, mGBA order)
 *   mgs_get_audio() -> ptr           mixed stereo s16 chunk @ 32768 Hz
 *   mgs_audio_frames() -> int        number of stereo frames in that chunk
 *   mgs_save_state(player) -> size   capture one core's save state
 *   mgs_state_ptr() -> ptr           the captured save state bytes
 *   mgs_load_state(player) -> int    restore the captured state into a core
 *   mgs_script_init() -> int          initialize Lua on player 0 (synthetic GBA if needed)
 *   mgs_script_load(ptr, len) -> int  load a Lua source buffer
 *   mgs_script_get_global_int(name, len) -> int  read an integer; INT_MIN on failure
 *   mgs_script_set_quota(instr, mem) -> int  set per-context CPU/memory limits
 *   mgs_script_quota_stat(which) -> int  read a quota/error statistic (INT_MIN = n/a)
 *   mgs_script_copy_last_error(ptr, cap) -> int  copy the last error message
 *   mgs_script_detach_core() -> int   detach the script context from the core
 *   mgs_script_attach_core() -> int   attach to player 0's core; fires "start"
 *   mgs_script_fire_start() -> int    fire the "start" callback explicitly
 *   mgs_script_restart(ptr, len) -> int  fresh context + load (semantics in LUA_BRIDGE.md)
 *   mgs_script_quit()                 detach and release the script context
 *   mgs_quit()                       tear everything down
 */
#include <mgba/core/core.h>
#include <mgba/core/config.h>
#include <mgba/core/log.h>
#include <mgba/core/lockstep.h>
#include <mgba/core/timing.h>
#include <mgba/internal/gba/sio/lockstep.h>
#include <mgba/internal/gb/gb.h>
#include <mgba/internal/gb/io.h>
#include <mgba/internal/gb/sio/lockstep.h>
#include <mgba/gba/interface.h>
#include <mgba-util/vfs.h>
#include <mgba-util/audio-buffer.h>
#ifdef ENABLE_SCRIPTING
#include <mgba/script/context.h>
#include <mgba/script/base.h>
#include <mgba/core/scripting.h>
#ifdef USE_LUA
#include <mgba/internal/script/lua.h>
#endif
#endif
#include <emscripten/emscripten.h>

#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define MAX_PLAYERS 4
#define GBA_W 240
#define GBA_H 160
/* Covers the largest mGBA GB output (SGB border) while keeping one stable
 * WASM allocation per player. The frontend uses the reported dimensions. */
#define MAX_W 256
#define MAX_H 224
#define FRAME_PIXELS (MAX_W * MAX_H)
#define AUDIO_MAX_FRAMES 2048

/* mGBA's GBA key masks (bit for a pressed button). */
#define KEY_A 0x001
#define KEY_B 0x002
#define KEY_SELECT 0x004
#define KEY_START 0x008
#define KEY_RIGHT 0x010
#define KEY_LEFT 0x020
#define KEY_UP 0x040
#define KEY_DOWN 0x080
#define KEY_R 0x100
#define KEY_L 0x200

struct Player {
	struct mCore* core;
	enum mPlatform platform;
	unsigned width;
	unsigned height;
	bool running;
	uint32_t video[FRAME_PIXELS];
	uint8_t rgba[FRAME_PIXELS * 4];
};

/* Logging.
 *
 * mGBA's mLog() falls back to printf/vprintf when NO logger is installed, which
 * formats AND prints every message — including the lockstep driver's DEBUG
 * chatter on every transfer event. On the web build that meant hundreds of
 * console.log calls per second during link-heavy play (the FS linking screen),
 * and browser console output is expensive, tanking the frame rate exactly when
 * the link is busiest. So we always install a silent logger: the filter test is
 * a cheap bitmask, DEBUG/INFO are suppressed by default, and mgs_enable_debug()
 * flips the filter to mLOG_ALL when you want the lockstep trace in the console.
 */
static struct mStandardLogger g_logger;
static bool g_logger_ready = false;

static void collect_audio(void); /* defined with the audio section, below */
static void reset_audio_streams(void);

/* Install the logger if needed and set its filter level. mgs_init always wants
 * the silent defaults, but must NOT clobber a level mgs_enable_debug() already
 * raised (call order isn't guaranteed), so force=false only installs the first
 * time and force=true always sets the level. */
static void install_logger(int levels, bool force) {
	if (!g_logger_ready) {
		mStandardLoggerInit(&g_logger);
		g_logger.logToStdout = true;
		mLogSetDefaultLogger(&g_logger.d);
		g_logger_ready = true;
	}
	if (force || g_logger.d.filter->defaultLevels == 0) {
		g_logger.d.filter->defaultLevels = levels;
	}
}

EMSCRIPTEN_KEEPALIVE
void mgs_enable_debug(void) {
	install_logger(mLOG_ALL, true);
}

static struct Player g_players[MAX_PLAYERS];
static int g_count = 0;
static enum mPlatform g_platform = mPLATFORM_NONE;
#ifdef ENABLE_SCRIPTING
/* The single context follows player 0 when its core is replaced. */
static struct mScriptContext g_script_ctx;
static bool g_script_ready;
static bool g_script_attached;
static bool g_synthetic_core;

/* Family Mode script quota defaults, applied by every mgs_script_init()
 * (including the implicit init inside mgs_script_restart). Measured
 * baseline for one fresh context (openlibs + socket prelude + sandbox
 * prelude + emu adapter) is ~37 KiB of Lua-side memory (LUA_BRIDGE.md);
 * 16 MiB is ~450x that headroom. 5M VM instructions per external
 * invocation (frame callback, host call) is ~2 orders of magnitude beyond
 * any sane per-frame script while still bounding a runaway loop to
 * milliseconds (a 200k-instruction spin is cut in ~1.5 ms/frame measured).
 * A load's chunk run is one-shot and host-initiated, so it derives its
 * own finite budget from the same limit: 10x the instructions
 * (default 50M) and clamp(limit/10000, 50, 500) ms (default 500 ms —
 * measured, a legitimate adapter-shaped top-level init like the socket
 * proof's needs ~71 ms / ~1.3M instructions, which the 50 ms frame
 * deadline used to reject). Both are adjustable per session with
 * mgs_script_set_quota; 0 disables a limit (and the load budget with it). */
#define MGS_FAMILY_INSTR_LIMIT 5000000
#define MGS_FAMILY_MEM_LIMIT (16u * 1024u * 1024u)

/* mgs_script_quota_stat(which) selectors. Values that do not fit an int
 * return INT_MIN. Error codes match enum mScriptLuaError. */
#define MGS_STAT_INSTR_LIMIT 0
#define MGS_STAT_INSTR_LAST 1
#define MGS_STAT_MEM_LIMIT 2
#define MGS_STAT_MEM_USED 3
#define MGS_STAT_MEM_PEAK 4
#define MGS_STAT_MEM_DENIED 5
#define MGS_STAT_ERROR_COUNT 6
#define MGS_STAT_QUOTA_ERROR_COUNT 7
#define MGS_STAT_LAST_ERROR_CODE 8
#define MGS_STAT_SUPPRESSED_LOGS 9
#define MGS_STAT_AGGREGATE_INSTR_LAST 10
#define MGS_STAT_LOAD_INSTR_LIMIT 11
#define MGS_STAT_LOAD_DEADLINE_MS 12

static struct mScriptEngineContext* script_lua_engine(void) {
	return HashTableLookup(&g_script_ctx.engines, "lua");
}

/* "start" lifecycle (exactly once per handler per attach epoch):
 *
 * - A "start" handler registered by a script is born PENDING for the
 *   current attach epoch. The natural fires — the initial attach in
 *   mgs_script_init, the reattach inside mgs_load_rom, each
 *   mgs_script_attach_core() transition, and every successful
 *   mgs_script_load/mgs_script_restart while attached — deliver only
 *   handlers still pending, and mark each one delivered BEFORE invoking it
 *   (exactly-once even if the handler errors). A second load therefore
 *   fires only the handlers registered by that load (or still pending from
 *   before), never re-firing delivered ones — no duplicated init/socket
 *   setup from repeated loads.
 * - Detaching (mgs_script_detach_core, the load_rom swap, mgs_script_quit)
 *   marks every "start" handler pending again: a reattach (new core/ROM)
 *   re-delivers each one exactly once more.
 * - mgs_script_fire_start() is host-driven and fires ALL handlers
 *   (delivered or not), marking pending ones delivered. Deferred-init
 *   scripts (if emu then init() else callbacks:add("start", init) end) wake
 *   on the attach fire; unconditionally-registered handlers wake on the
 *   load fire of the load that registered them.
 * - While detached, core→script callbacks (frame, keysRead, ...) do not
 *   fire at all. */
static void script_fire_start(void) {
	/* Natural fire: pending-only delivery for "start" (see above). */
	mScriptContextTriggerCallback(&g_script_ctx, "start", NULL);
}

static void script_fire_start_all(void) {
	/* Host-driven explicit fire: every "start" handler runs. */
	mScriptContextFireAllCallbacks(&g_script_ctx, "start", NULL);
}
#endif

EMSCRIPTEN_KEEPALIVE void mgs_script_quit(void);
EMSCRIPTEN_KEEPALIVE void mgs_quit(void);

/* Per-frame stepping stats, for profiling the cooperative loop. */
static int g_stat_steps = 0;
static int g_stat_sleeps = 0;
static int g_stat_wakes = 0;
static int64_t g_stat_cycles = 0;

/* Last completed frame counter per player, for tear-free snapshots in
 * mgs_run_frame (the live buffer is only complete between finishFrame and the
 * next vblank clear, exactly when frameCounter increments). */
static uint32_t g_last_fc[MAX_PLAYERS];

static struct GBASIOLockstepCoordinator g_coord;
static bool g_has_coord = false;
static struct GBASIOLockstepDriver g_drivers[MAX_PLAYERS];
static struct mLockstepUser g_users[MAX_PLAYERS];
static bool g_asleep[MAX_PLAYERS];

/* GB/GBC uses mGBA's separate two-device serial lockstep driver. Its
 * mLockstep callbacks are normally supplied by MultiplayerController's
 * threaded Qt frontend. The browser is cooperative, so provide the same
 * cycle-accounting contract locally and keep the GB link limited to two cores. */
struct GBLinkContext {
	struct GBSIOLockstep* lockstep;
	int32_t cyclesPosted[MAX_GBS];
	unsigned waitMask;
	bool awake[MAX_GBS];
};
static struct GBSIOLockstep g_gb_coord;
static struct GBLinkContext g_gb_context;
static struct GBSIOLockstepNode g_gb_nodes[MAX_GBS];
static bool g_has_gb_coord = false;

static void gb_lock(struct mLockstep* lockstep) { (void) lockstep; }
static void gb_unlock(struct mLockstep* lockstep) { (void) lockstep; }

static bool gb_signal(struct mLockstep* lockstep, unsigned mask) {
	struct GBLinkContext* context = lockstep->context;
	/* The GB lockstep driver's Qt implementation waits the master (player 0)
	 * while it catches the slave up. A signal releases that master; the mask
	 * names the slave that has reached the rendezvous. */
	context->waitMask &= ~mask;
	if (!context->waitMask) {
		context->awake[0] = true;
	}
	return true;
}

static bool gb_wait(struct mLockstep* lockstep, unsigned mask) {
	struct GBLinkContext* context = lockstep->context;
	/* Only the master thread sleeps in the GB implementation. The cooperative
	 * browser loop must keep invoking the timing callbacks, so this records the
	 * rendezvous without blocking the JS thread. */
	context->waitMask |= mask;
	context->awake[0] = false;
	return true;
}

static void gb_add_cycles(struct mLockstep* lockstep, int id, int32_t cycles) {
	struct GBLinkContext* context = lockstep->context;
	if (cycles < 0) {
		return;
	}
	/* Match MultiplayerController: the master posts elapsed time to the
	 * slave and wakes it whenever it is waiting. The slave accumulates its
	 * own elapsed time as a debt consumed by useCycles(). */
	int target = id ? id : 1;
	if (target >= MAX_GBS) {
		return;
	}
	context->cyclesPosted[target] += cycles;
	if (!id) {
		struct GBSIOLockstepNode* node = context->lockstep->players[target];
		if (node && !context->awake[target]) {
			node->nextEvent += context->cyclesPosted[target];
		}
		context->awake[target] = true;
	}
}

static int32_t gb_use_cycles(struct mLockstep* lockstep, int id, int32_t cycles) {
	struct GBLinkContext* context = lockstep->context;
	if (id < 0 || id >= MAX_GBS) {
		return 0;
	}
	context->cyclesPosted[id] -= cycles;
	if (context->cyclesPosted[id] <= 0) {
		context->awake[id] = false;
	}
	return context->cyclesPosted[id];
}

static int32_t gb_unused_cycles(struct mLockstep* lockstep, int id) {
	struct GBLinkContext* context = lockstep->context;
	return id >= 0 && id < MAX_GBS ? context->cyclesPosted[id] : 0;
}

static void gb_unload(struct mLockstep* lockstep, int id) {
	struct GBLinkContext* context = lockstep->context;
	if (id >= 0 && id < MAX_GBS) {
		context->cyclesPosted[id] = 0;
		context->awake[id] = true;
	}
	context->waitMask = 0;
	for (int i = 0; i < MAX_GBS; ++i) {
		context->awake[i] = true;
	}
}

static void init_gb_coord(void) {
	mLockstepInit(&g_gb_coord.d);
	GBSIOLockstepInit(&g_gb_coord);
	memset(&g_gb_context, 0, sizeof(g_gb_context));
	g_gb_context.lockstep = &g_gb_coord;
	g_gb_coord.d.context = &g_gb_context;
	g_gb_coord.d.lock = gb_lock;
	g_gb_coord.d.unlock = gb_unlock;
	g_gb_coord.d.signal = gb_signal;
	g_gb_coord.d.wait = gb_wait;
	g_gb_coord.d.addCycles = gb_add_cycles;
	g_gb_coord.d.useCycles = gb_use_cycles;
	g_gb_coord.d.unusedCycles = gb_unused_cycles;
	g_gb_coord.d.unload = gb_unload;
	for (int i = 0; i < MAX_GBS; ++i) {
		memset(&g_gb_nodes[i], 0, sizeof(g_gb_nodes[i]));
		GBSIOLockstepNodeCreate(&g_gb_nodes[i]);
		g_gb_context.awake[i] = true;
		GBSIOLockstepAttachNode(&g_gb_coord, &g_gb_nodes[i]);
	}
	g_has_gb_coord = true;
}

static void deinit_gb_coord(void) {
	if (g_has_gb_coord) {
		mLockstepDeinit(&g_gb_coord.d);
		g_has_gb_coord = false;
	}
}

static bool player_is_asleep(int i) {
	if (g_platform == mPLATFORM_GB && g_has_gb_coord) {
		return !g_gb_context.awake[i];
	}
	return g_asleep[i];
}

static bool player_can_run(int i) {
	return !player_is_asleep(i);
}

/* The lockstep calls sleep/wake while a player waits for the others to catch
 * up (e.g. mid-transfer). We step every core sequentially on one thread, so
 * these just flip a flag and mgs_run_frame skips sleeping cores — the same
 * cooperative model as native threaded play. */
static int user_index(struct mLockstepUser* u) {
	return (int)(u - g_users);
}
static void user_sleep(struct mLockstepUser* u) {
	g_asleep[user_index(u)] = true;
	++g_stat_sleeps;
}
static void user_wake(struct mLockstepUser* u) {
	g_asleep[user_index(u)] = false;
	++g_stat_wakes;
}

EMSCRIPTEN_KEEPALIVE
void mgs_init(int count) {
	/* Silent-by-default logger: suppress DEBUG/INFO so mLog never falls back to
	 * printf/vprintf (see the logging note above). WARN/ERROR/FATAL still pass. */
	install_logger(mLOG_WARN | mLOG_ERROR | mLOG_FATAL | mLOG_GAME_ERROR, false);
	mgs_script_quit();
	if (g_count) mgs_quit();
	g_count = count < 1 ? 1 : (count > MAX_PLAYERS ? MAX_PLAYERS : count);
	memset(g_players, 0, sizeof(g_players));
	memset(g_asleep, 0, sizeof(g_asleep));
	memset(g_last_fc, 0, sizeof(g_last_fc));
	reset_audio_streams();
	if (g_has_coord) {
		GBASIOLockstepCoordinatorDeinit(&g_coord);
		g_has_coord = false;
	}
	deinit_gb_coord();
	if (g_count >= 2) {
		memset(&g_coord, 0, sizeof(g_coord));
		GBASIOLockstepCoordinatorInit(&g_coord);
		for (int i = 0; i < g_count; ++i) {
			memset(&g_users[i], 0, sizeof(g_users[i]));
			memset(&g_drivers[i], 0, sizeof(g_drivers[i]));
			g_users[i].sleep = user_sleep;
			g_users[i].wake = user_wake;
			GBASIOLockstepDriverCreate(&g_drivers[i], &g_users[i]);
			GBASIOLockstepCoordinatorAttach(&g_coord, &g_drivers[i]);
		}
		g_has_coord = true;
	}
	g_platform = mPLATFORM_NONE;
	if (g_count == MAX_GBS) {
		init_gb_coord();
	}
}

EMSCRIPTEN_KEEPALIVE
int mgs_load_rom(const uint8_t* rom, size_t len) {
	if (len < 256 || len > (32u * 1024 * 1024)) {
		return -1;
	}
	for (int i = 0; i < g_count; ++i) {
		struct Player* p = &g_players[i];
		if (p->core) {
			#ifdef ENABLE_SCRIPTING
			if (i == 0 && g_script_attached) {
				mScriptContextDetachCore(&g_script_ctx);
				g_script_attached = false;
			}
			#endif
			if (p->running
#ifdef ENABLE_SCRIPTING
				&& !(i == 0 && g_synthetic_core)
#endif
			) {
				p->core->unloadROM(p->core);
			}
#ifdef ENABLE_SCRIPTING
			if (i == 0 && g_synthetic_core) {
				mCoreConfigDeinit(&p->core->config);
				g_synthetic_core = false;
				g_platform = mPLATFORM_NONE;
			}
#endif
			p->core->deinit(p->core);
			free(p->core);
			p->core = NULL;
			p->running = false;
		}
		/* Detect the platform from the ROM header instead of trusting the file
		 * extension. This lets a .gb/.gbc image use the GB core and also keeps
		 * renamed or extensionless ROMs working. */
		struct VFile* detect = VFileMemChunk(rom, len);
		if (!detect) {
			return -2;
		}
		enum mPlatform platform = mCoreIsCompatible(detect);
		detect->close(detect);
		if (platform == mPLATFORM_NONE) {
			return -3;
		}
		if (g_platform == mPLATFORM_NONE) {
			g_platform = platform;
		} else if (g_platform != platform) {
			return -10;
		}
		if (platform == mPLATFORM_GB && g_count > MAX_GBS) {
			/* The mGBA GB serial link is a two-device cable. A solo GB/GBC
			 * session remains valid; 3/4-player GB groups are not. */
			return -9;
		}
		p->platform = platform;
		p->core = mCoreCreate(platform);
		if (!p->core) {
			return -4;
		}
		if (!p->core->init(p->core)) {
			return -5;
		}
		/* Match the desktop wrapper's exact init order. */
		if (p->core->setAudioBufferSize) {
			p->core->setAudioBufferSize(p->core, 2048);
		}
		p->core->opts.volume = 0x100;
		mCoreInitConfig(p->core, NULL);
		mCoreLoadConfig(p->core);

		/* Use a fixed maximum stride; currentVideoSize tells the frontend how
		 * many pixels in each row are meaningful. */
		p->core->setVideoBuffer(p->core, p->video, MAX_W);
		if (g_has_coord && platform == mPLATFORM_GBA) {
			p->core->setPeripheral(p->core, 0x1001 /* mPERIPH_GBA_LINK_PORT */, &g_drivers[i]);
		} else if (g_has_gb_coord && platform == mPLATFORM_GB) {
			struct GB* gb = p->core->board;
			GBSIOSetDriver(&gb->sio, &g_gb_nodes[i].d);
		}
		/* VFileMemChunk copies the ROM bytes into core-owned memory. */
		struct VFile* vf = VFileMemChunk(rom, len);
		if (!vf) {
			return -6;
		}
		if (!p->core->loadROM(p->core, vf)) {
			return -7;
		}
		p->core->reset(p->core);
		p->core->currentVideoSize(p->core, &p->width, &p->height);
		if (p->width > MAX_W || p->height > MAX_H) {
			return -8;
		}
		/* GB uses the same mGBA key enum values as the shared UI mask after
		 * translation in mgs_set_keys. GB link wiring uses the dedicated
		 * two-device GBSIOLockstep path above. */
		p->running = true;
#ifdef ENABLE_SCRIPTING
		if (i == 0 && g_script_ready) {
			mScriptContextAttachCore(&g_script_ctx, p->core);
			g_script_attached = true;
			/* Reattach after a ROM swap starts a new attach epoch (detach
			 * above marked every "start" handler pending): natural fire
			 * re-delivers each one exactly once. */
			script_fire_start();
		}
#endif
	}
	memset(g_last_fc, 0, sizeof(g_last_fc));
	return 0;
}

#ifdef ENABLE_SCRIPTING
/* Lua starts with full standard libraries and mGBA also creates socket. Clear
 * these globals before user code; basename-only loads avoid Lua's require shim.
 * This is a Family Mode surface reduction, not a CPU/memory quota. `emu`
 * intentionally exposes the attached core's memory. */
static const char g_sandbox_prelude[] =
	"io=nil; os=nil; package=nil; debug=nil; require=nil; "
	"dofile=nil; loadfile=nil; load=nil; socket=nil\n";

/* Opt-in synchronous host socket bridge. The page owns transport lifetime. */
#include <mgba/script/macros.h>
struct mArcadeSocket { int32_t handle; int32_t kind; int32_t connected; char error[64]; };
mSCRIPT_DECLARE_STRUCT(mArcadeSocket);
EM_JS(int, mgs_host_sock_available, (), { try { return !!(Module.mgsSocketHost && typeof Module.mgsSocketHost.tcp === 'function'); } catch (_) { return 0; } });
EM_JS(int, mgs_host_sock_bind, (const char* a, int n, int port), {
  try { return Module.mgsSocketHost.bind(n ? UTF8ToString(a,n) : null,port)|0; } catch (_) { return 0; }
});
EM_JS(int, mgs_host_sock_tcp, (), { try { return Module.mgsSocketHost.tcp()|0; } catch (_) { return 0; } });
EM_JS(int, mgs_host_sock_listen, (int h), { try { return Module.mgsSocketHost.listen(h)|0; } catch (_) { return -1; } });
EM_JS(int, mgs_host_sock_accept, (int h), { try { return Module.mgsSocketHost.accept(h)|0; } catch (_) { return 0; } });
EM_JS(int, mgs_host_sock_connect, (int h, const char* a, int n, int p), {
  try { return Module.mgsSocketHost.connect(h, UTF8ToString(a,n),p)|0; } catch (_) { return -1; }
});
EM_JS(int, mgs_host_sock_send, (int h, const uint8_t* p, int n), {
  try { return Module.mgsSocketHost.send(h, HEAPU8.slice(p,p+n))|0; } catch (_) { return -1; }
});
EM_JS(int, mgs_host_sock_receive, (int h, uint8_t* out, int cap), {
  try { var b=Module.mgsSocketHost.receive(h,cap); if (!b || !b.length) return -1;
    var n=Math.min(cap,b.length); HEAPU8.set(b.subarray(0,n),out); return n;
  } catch (_) { return -1; }
});
EM_JS(int, mgs_host_sock_hasdata, (int h, int kind), { try { return Module.mgsSocketHost.hasdata(h,kind)|0; } catch (_) { return -1; } });
EM_JS(int, mgs_host_sock_close, (int h, int kind), { try { return Module.mgsSocketHost.close(h,kind)|0; } catch (_) { return 0; } });
EM_JS(int, mgs_host_sock_last_error, (char* out, int cap), {
  try { var s=String(Module.mgsSocketHost.last_error() || 'invalid state');
    var b=new TextEncoder().encode(s), n=Math.min(b.length,cap-1);
    HEAPU8.set(b.subarray(0,n),out); HEAPU8[out+n]=0; return n;
  } catch (_) { HEAPU8[out]=0; return 0; }
});
static void arcade_error(struct mArcadeSocket* s) {
    mgs_host_sock_last_error(s->error, sizeof(s->error));
    if (!s->error[0]) strcpy(s->error, "invalid state");
}
static struct mScriptValue* arcade_create(void) {
    struct mScriptValue* v = mScriptValueAlloc(mSCRIPT_TYPE_MS_S(mArcadeSocket));
    v->value.opaque = calloc(1, sizeof(struct mArcadeSocket));
    if (!v->value.opaque) abort();
    v->flags = mSCRIPT_VALUE_FLAG_FREE_BUFFER;
    return v;
}
static void arcade_close(struct mArcadeSocket* s) {
    if (s->handle) { mgs_host_sock_close(s->handle,s->kind); s->handle=0; }
    s->connected=0;
}
static int32_t arcade_valid(struct mArcadeSocket* s) { return s->handle != 0; }
static int32_t arcade_open(struct mArcadeSocket* s, const char* addr, uint16_t port) {
    if (s->handle) { strcpy(s->error,"invalid state"); return -1; }
    s->handle=mgs_host_sock_bind(addr, addr ? strlen(addr) : 0, port); s->kind=1;
    if (!s->handle) { arcade_error(s); return -1; } s->error[0]=0; return 0;
}
static int32_t arcade_connect(struct mArcadeSocket* s, const char* addr, uint16_t port) {
    if (!addr) { strcpy(s->error, "invalid argument"); return -1; }
    if (s->kind || s->connected) { strcpy(s->error, "invalid state"); return -1; }
    if (!s->handle) { s->handle=mgs_host_sock_tcp(); s->kind=0; }
    if (!s->handle) { arcade_error(s); return -1; }
    if (mgs_host_sock_connect(s->handle,addr,strlen(addr),port)) {
        arcade_error(s);
        arcade_close(s);
        return -1;
    }
    s->connected=1; s->error[0]=0; return 0;
}
static int32_t arcade_listen(struct mArcadeSocket* s, uint32_t backlog) {
    (void)backlog;
    if (!s->handle) { strcpy(s->error,"invalid state"); return -1; }
    if (s->kind!=1) { strcpy(s->error,"invalid state"); return -1; }
    if (mgs_host_sock_listen(s->handle)) { arcade_error(s); return -1; }
    s->error[0]=0; return 0;
}
static struct mScriptValue* arcade_accept(struct mArcadeSocket* s) {
    struct mScriptValue* v=arcade_create();
    struct mArcadeSocket* c=v->value.opaque;
    if (!s->handle) strcpy(s->error,"invalid state");
    else if (s->kind!=1) strcpy(s->error,"invalid state");
    else c->handle=mgs_host_sock_accept(s->handle);
    c->kind=0;
    if (c->handle) c->connected=1;
    if (!c->handle) {
        if (s->handle && s->kind==1) arcade_error(s);
        strcpy(c->error,s->error);
    } else s->error[0]=0;
    return v;
}
static int32_t arcade_send(struct mArcadeSocket* s, struct mScriptString* data) {
    if (!s->handle) { strcpy(s->error,"invalid state"); return -1; }
    if (s->kind || !s->connected) { strcpy(s->error,"invalid state"); return -1; }
    int n=mgs_host_sock_send(s->handle,(const uint8_t*)data->buffer,data->size);
    if (n<0) arcade_error(s); else s->error[0]=0; return n;
}
static struct mScriptValue* arcade_recv(struct mArcadeSocket* s, uint32_t cap) {
    if (cap>65536) cap=65536;
    struct mScriptValue* v=mScriptStringCreateEmpty(cap);
    struct mScriptString* str=v->value.string;
    int n=-1;
    if (!s->handle) strcpy(s->error,"invalid state");
    else if (s->kind || !s->connected) strcpy(s->error,"invalid state");
    else if (cap) n=mgs_host_sock_receive(s->handle,(uint8_t*)str->buffer,cap);
    if (n<=0) { str->size=0; if (s->handle && s->connected) arcade_error(s); }
    else { str->size=n; s->error[0]=0; }
    return v;
}
static int32_t arcade_select(struct mArcadeSocket* s, int64_t timeout) {
    (void)timeout;
    /* No handle yet (fresh tcp / failed connect awaiting retry): not ready, not an error. */
    if (!s->handle) { s->error[0]=0; return 0; }
    if (!s->kind && !s->connected) { strcpy(s->error,"invalid state"); return -1; }
    int n=mgs_host_sock_hasdata(s->handle,s->kind);
    if (n<0) arcade_error(s); else s->error[0]=0; return n;
}
static struct mScriptValue* arcade_last_error(struct mArcadeSocket* s) {
    size_t n=strlen(s->error);
    struct mScriptValue* v=mScriptStringCreateEmpty(n);
    memcpy(v->value.string->buffer,s->error,n); v->value.string->size=n;
    return v;
}
mSCRIPT_BIND_FUNCTION(mArcadeSocketCreate_Binding, W(mArcadeSocket), arcade_create, 0);
mSCRIPT_DECLARE_STRUCT_VOID_METHOD(mArcadeSocket, close, arcade_close, 0);
mSCRIPT_DECLARE_STRUCT_METHOD(mArcadeSocket, S32, valid, arcade_valid, 0);
mSCRIPT_DECLARE_STRUCT_METHOD(mArcadeSocket, W(mArcadeSocket), accept, arcade_accept, 0);
mSCRIPT_DECLARE_STRUCT_METHOD(mArcadeSocket, S32, open, arcade_open, 2, CHARP, address, U16, port);
mSCRIPT_DECLARE_STRUCT_METHOD(mArcadeSocket, S32, connect, arcade_connect, 2, CHARP, address, U16, port);
mSCRIPT_DECLARE_STRUCT_METHOD(mArcadeSocket, S32, listen, arcade_listen, 1, U32, backlog);
mSCRIPT_DECLARE_STRUCT_METHOD(mArcadeSocket, S32, send, arcade_send, 1, STR, data);
mSCRIPT_DECLARE_STRUCT_METHOD(mArcadeSocket, WSTR, recv, arcade_recv, 1, U32, cap);
mSCRIPT_DECLARE_STRUCT_METHOD(mArcadeSocket, S32, select, arcade_select, 1, S64, timeout);
mSCRIPT_DECLARE_STRUCT_METHOD(mArcadeSocket, WSTR, lastError, arcade_last_error, 0);
mSCRIPT_DEFINE_STRUCT(mArcadeSocket)
    mSCRIPT_DEFINE_INTERNAL
    mSCRIPT_DEFINE_STRUCT_DEINIT_NAMED(mArcadeSocket, close)
    mSCRIPT_DEFINE_STRUCT_METHOD(mArcadeSocket, close)
    mSCRIPT_DEFINE_STRUCT_METHOD(mArcadeSocket, valid)
    mSCRIPT_DEFINE_STRUCT_METHOD(mArcadeSocket, accept)
    mSCRIPT_DEFINE_STRUCT_METHOD(mArcadeSocket, open)
    mSCRIPT_DEFINE_STRUCT_METHOD(mArcadeSocket, connect)
    mSCRIPT_DEFINE_STRUCT_METHOD(mArcadeSocket, listen)
    mSCRIPT_DEFINE_STRUCT_METHOD(mArcadeSocket, send)
    mSCRIPT_DEFINE_STRUCT_METHOD(mArcadeSocket, recv)
    mSCRIPT_DEFINE_STRUCT_METHOD(mArcadeSocket, select)
    mSCRIPT_DEFINE_STRUCT_METHOD(mArcadeSocket, lastError)
mSCRIPT_DEFINE_END;
static void arcade_attach_socket(struct mScriptContext* context) {
    mScriptContextExportNamespace(context, "_arcade_socket", (struct mScriptKVPair[]) {
        mSCRIPT_KV_PAIR(create, &mArcadeSocketCreate_Binding), mSCRIPT_KV_SENTINEL
    });
}

static const char g_socket_shim[] =
    "do\n"
    "  local create = _arcade_socket.create\n"
    "  _arcade_socket = nil\n"
    "  _socket = nil\n"
    "  local sockets = setmetatable({}, {__mode='v'})\n"
    "  local next_socket = 0\n"
    "  local function wrap(n, raw)\n"
    "    if n < 0 then return nil, raw:lastError() end\n"
    "    return n\n"
    "  end\n"
    "  local function object(raw)\n"
    "    local s, callbacks, next_callback, closed = {}, {}, 0, false\n"
    "    local was_ready, was_error = false, nil\n"
    "    next_socket=next_socket+1\n"
    "    local id=next_socket\n"
    "    sockets[id]=s\n"
    "    function s:listen(backlog)\n"
    "      if closed then return nil,'closed' end\n"
    "      local n,e=wrap(raw:listen(backlog or 4),raw)\n"
    "      if not n then return nil,e end\n"
    "      return true\n"
    "    end\n"
    "    function s:accept()\n"
    "      if closed then return nil,'closed' end\n"
    "      local c=raw:accept()\n"
    "      if c:valid()==0 then local e=c:lastError(); c:close(); return nil,e end\n"
    "      was_ready=false\n"
    "      return object(c)\n"
    "    end\n"
    "    function s:connect(host, port)\n"
    "      if closed then return nil,'closed' end\n"
    "      local n,e=wrap(raw:connect(host,port),raw)\n"
    "      if not n then return nil,e end\n"
    "      return true\n"
    "    end\n"
    "    function s:send(data,i,j)\n"
    "      if closed then return nil,'closed' end\n"
    "      if type(data) ~= 'string' then return nil,'invalid argument' end\n"
    "      local n=#data; i=i or 1; j=j or n\n"
    "      if i<0 then i=n+i+1 end\n"
    "      if j<0 then j=n+j+1 end\n"
    "      data=data:sub(i,j)\n"
    "      return wrap(raw:send(data),raw)\n"
    "    end\n"
    "    function s:receive(n)\n"
    "      if closed then return nil,'closed' end\n"
    "      if type(n)~='number' or n<1 then return nil,'invalid argument' end\n"
    "      local data=raw:recv(n)\n"
    "      if #data==0 then return nil,raw:lastError() end\n"
    "      was_ready=false\n"
    "      return data\n"
    "    end\n"
    "    function s:hasdata()\n"
    "      if closed then return nil,'closed' end\n"
    "      local n,e=wrap(raw:select(0),raw)\n"
    "      if not n then return nil,e end\n"
    "      return n==1\n"
    "    end\n"
    "    function s:close()\n"
    "      if closed then return true end\n"
    "      closed=true; sockets[id]=nil; callbacks={}\n"
    "      raw:close(); raw=nil\n"
    "      return true\n"
    "    end\n"
    "    function s:add(event,callback)\n"
    "      if closed then return nil,'closed' end\n"
    "      next_callback=next_callback+1\n"
    "      callbacks[next_callback]={event,callback}\n"
    "      return next_callback\n"
    "    end\n"
    "    function s:remove(id) if closed then return nil,'closed' end callbacks[id]=nil; return true end\n"
    "    function s:poll()\n"
    "      if closed then return nil,'closed' end\n"
    "      local ready,err=self:hasdata()\n"
    "      local event=ready and 'received' or (err and err~='would block' and 'error')\n"
    "      local fire=(event=='received' and not was_ready) or (event=='error' and err~=was_error)\n"
    "      was_ready=event=='received'; was_error=event=='error' and err or nil\n"
    "      if fire then\n"
    "        local snapshot={}\n"
    "        for _,cb in pairs(callbacks) do snapshot[#snapshot+1]=cb end\n"
    "        for _,cb in ipairs(snapshot) do\n"
    "          if closed then break end\n"
    "          if cb[1]==event then pcall(cb[2],self,err) end\n"
    "        end\n"
    "      end\n"
    "      return true\n"
    "    end\n"
    "    return s\n"
    "  end\n"
    "  socket={}\n"
    "  function socket._live() local n=0 for _ in pairs(sockets) do n=n+1 end return n end\n"
    "  function socket.tcp() return object(create()) end\n"
    "  function socket.bind(addr,port)\n"
    "    local raw=create()\n"
    "    local n,e=wrap(raw:open(addr or '',port),raw)\n"
    "    if not n then raw:close(); return nil,e end\n"
    "    return object(raw)\n"
    "  end\n"
    "  function socket.connect(host,port)\n"
    "    local s=socket.tcp()\n"
    "    local ok,e=s:connect(host,port)\n"
    "    if not ok then s:close(); return nil,e end\n"
    "    return s\n"
    "  end\n"
    "  if callbacks and callbacks.add then\n"
    "    callbacks:add('frame',function()\n"
    "      local snapshot={}\n"
    "      for _,s in pairs(sockets) do snapshot[#snapshot+1]=s end\n"
    "      for _,s in ipairs(snapshot) do s:poll() end\n"
    "    end)\n"
    "  end\n"
    "end\n"
;

static void script_drop_synthetic_core(void) {
	if (!g_synthetic_core) return;
	struct Player* p = &g_players[0];
	if (p->core) {
		mCoreConfigDeinit(&p->core->config);
		p->core->deinit(p->core);
		free(p->core);
	}
	memset(p, 0, sizeof(*p));
	g_synthetic_core = false;
	g_platform = mPLATFORM_NONE;
}
#endif

EMSCRIPTEN_KEEPALIVE
int mgs_script_init(void) {
#ifndef ENABLE_SCRIPTING
	return -100;
#else
	if (g_script_ready) return 0;
	if (!g_count) mgs_init(1);
	struct Player* p = &g_players[0];
	if (!p->core) {
		p->core = mCoreCreate(mPLATFORM_GBA);
		if (!p->core) return -1;
		if (!p->core->init(p->core)) {
			free(p->core);
			p->core = NULL;
			return -2;
		}
		g_synthetic_core = true;
		p->core->busWrite32(p->core, 0x020000C0, 0xEAFFFFFE);
		if (p->core->setAudioBufferSize) p->core->setAudioBufferSize(p->core, 2048);
		p->core->opts.volume = 0x100;
		mCoreInitConfig(p->core, NULL);
		mCoreLoadConfig(p->core);
		p->core->setVideoBuffer(p->core, p->video, MAX_W);
		p->core->reset(p->core);
		p->core->currentVideoSize(p->core, &p->width, &p->height);
		p->platform = mPLATFORM_GBA;
		p->running = true;
		g_platform = mPLATFORM_GBA;
	}
	mScriptContextInit(&g_script_ctx);
	g_script_ready = true;
	mScriptContextAttachStdlib(&g_script_ctx);
	mScriptContextRegisterEngines(&g_script_ctx);
#ifdef USE_LUA
	/* Family Mode quota defaults (see MGS_FAMILY_* above); the engine's
	 * own defaults are wider (5M instr / 32 MiB). */
	{
		struct mScriptEngineContext* engine = script_lua_engine();
		if (engine) {
			mScriptEngineLuaSetQuota(engine, MGS_FAMILY_INSTR_LIMIT, MGS_FAMILY_MEM_LIMIT);
		}
	}
#endif
	struct VFile* vf = VFileFromConstMemory(g_sandbox_prelude, sizeof(g_sandbox_prelude) - 1);
	if (!vf) {
		mgs_script_quit();
		script_drop_synthetic_core();
		return -3;
	}
	bool loaded = mScriptContextLoadVF(&g_script_ctx, "sandbox.lua", vf);
	vf->close(vf);
	if (!loaded) {
		mgs_script_quit();
		script_drop_synthetic_core();
		return -4;
	}
	if (mgs_host_sock_available()) {
		arcade_attach_socket(&g_script_ctx);
		struct VFile* socket_vf = VFileFromConstMemory(g_socket_shim, sizeof(g_socket_shim)-1);
		if (!socket_vf) { mgs_script_quit(); script_drop_synthetic_core(); return -5; }
		bool socket_loaded = mScriptContextLoadVF(&g_script_ctx, "socket-shim.lua", socket_vf);
		socket_vf->close(socket_vf);
		if (!socket_loaded) { mgs_script_quit(); script_drop_synthetic_core(); return -6; }
	}
	mScriptContextAttachCore(&g_script_ctx, p->core);
	g_script_attached = true;
	/* Initial attach transition: natural "start" fire (pending-only; the
	 * context is fresh, so no handlers exist yet and this is a no-op — it
	 * exists for symmetry with reattach). Deferred-init scripts loaded
	 * later wake on the attach/load fires above. */
	script_fire_start();
	return 0;
#endif
}

EMSCRIPTEN_KEEPALIVE
int mgs_script_load(const uint8_t* ptr, size_t len) {
#ifndef ENABLE_SCRIPTING
	(void) ptr; (void) len;
	return -100;
#else
	if (!g_script_ready) return -1;
	if (!ptr || !len || len > 1024u * 1024u) return -2;
	struct VFile* vf = VFileMemChunk(ptr, len);
	if (!vf) return -3;
	/* A slash would cause the Lua engine to inject a require shim. */
	bool loaded = mScriptContextLoadVF(&g_script_ctx, "script.lua", vf);
	vf->close(vf);
	if (!loaded) return -4;
	/* Natural "start" fire per successful load while attached: only handlers
	 * still pending for this attach epoch run (a handler registered by this
	 * load's chunk is pending and wakes now; handlers already delivered by
	 * an earlier load or attach are NOT re-fired — exactly-once per epoch). */
	if (g_script_attached) {
		script_fire_start();
	}
	return 0;
#endif
}

/* Set the per-context quota. 0 = unlimited (explicit); values must be in
 * [0, INT_MAX]. Returns 0 on success. */
EMSCRIPTEN_KEEPALIVE
int mgs_script_set_quota(int instrLimit, int memLimit) {
#ifndef ENABLE_SCRIPTING
	(void) instrLimit; (void) memLimit;
	return -100;
#else
	if (!g_script_ready) return -1;
	if (instrLimit < 0 || memLimit < 0) return -2;
	struct mScriptEngineContext* engine = script_lua_engine();
	if (!engine) return -3;
#ifdef USE_LUA
	mScriptEngineLuaSetQuota(engine, (uint64_t) instrLimit, (size_t) memLimit);
	return 0;
#else
	return -3;
#endif
#endif
}

/* Read one quota/error statistic (MGS_STAT_* above). INT_MIN means the
 * value is unavailable (no scripting, not initialized, no Lua engine, bad
 * selector, or a value that does not fit an int). */
EMSCRIPTEN_KEEPALIVE
int mgs_script_quota_stat(int which) {
#ifndef ENABLE_SCRIPTING
	(void) which;
	return INT_MIN;
#else
	if (!g_script_ready) return INT_MIN;
	struct mScriptEngineContext* engine = script_lua_engine();
	if (!engine) return INT_MIN;
#ifdef USE_LUA
	struct mScriptLuaStats stats;
	mScriptEngineLuaGetStats(engine, &stats);
	uint64_t value;
	switch (which) {
	case MGS_STAT_INSTR_LIMIT:
		value = stats.instructionLimit;
		break;
	case MGS_STAT_INSTR_LAST:
		value = stats.instructionLast;
		break;
	case MGS_STAT_MEM_LIMIT:
		value = stats.memoryLimit;
		break;
	case MGS_STAT_MEM_USED:
		value = stats.memoryUsed;
		break;
	case MGS_STAT_MEM_PEAK:
		value = stats.memoryPeak;
		break;
	case MGS_STAT_MEM_DENIED:
		value = stats.memoryDenied;
		break;
	case MGS_STAT_ERROR_COUNT:
		value = stats.errorCount;
		break;
	case MGS_STAT_QUOTA_ERROR_COUNT:
		value = stats.quotaErrorCount;
		break;
	case MGS_STAT_LAST_ERROR_CODE:
		return stats.lastErrorCode;
	case MGS_STAT_SUPPRESSED_LOGS:
		value = stats.suppressedLogs;
		break;
	case MGS_STAT_AGGREGATE_INSTR_LAST:
		value = stats.aggregateInstructionLast;
		break;
	case MGS_STAT_LOAD_INSTR_LIMIT:
		/* Derived chunk-run budget (10x the configured limit, saturated);
		 * > INT_MAX reports INT_MIN like every other selector. */
		value = stats.loadInstructionLimit;
		break;
	case MGS_STAT_LOAD_DEADLINE_MS:
		value = stats.loadDeadlineMs;
		break;
	default:
		return INT_MIN;
	}
	if (value > (uint64_t) INT_MAX) return INT_MIN;
	return (int) value;
#else
	return INT_MIN;
#endif
#endif
}

/* Copy the last recorded script error message (NUL-terminated, at most
 * cap-1 bytes copied) into ptr. Returns the full message length in bytes
 * (a return >= cap means the message was truncated); 0 = no error
 * recorded; negative = unavailable/invalid arguments. */
EMSCRIPTEN_KEEPALIVE
int mgs_script_copy_last_error(char* ptr, size_t cap) {
#ifndef ENABLE_SCRIPTING
	(void) ptr; (void) cap;
	return -100;
#else
	if (!ptr || cap == 0) return -1;
	if (!g_script_ready) return -2;
	struct mScriptEngineContext* engine = script_lua_engine();
	if (!engine || !engine->getError) return -3;
	const char* error = engine->getError(engine);
	if (!error) {
		ptr[0] = '\0';
		return 0;
	}
	size_t len = strlen(error);
	size_t copy = len < cap - 1 ? len : cap - 1;
	memcpy(ptr, error, copy);
	ptr[copy] = '\0';
	return (int) len;
#endif
}

/* Detach the script context from the core (the "emu" global disappears;
 * frame/keys/... callbacks stop firing). Idempotent. */
EMSCRIPTEN_KEEPALIVE
int mgs_script_detach_core(void) {
#ifndef ENABLE_SCRIPTING
	return -100;
#else
	if (!g_script_ready) return -1;
	if (g_script_attached) {
		mScriptContextDetachCore(&g_script_ctx);
		g_script_attached = false;
	}
	return 0;
#endif
}

/* Attach the script context to player 0's core. An attach transition fires
 * the natural "start" fire: pending handlers (a fresh epoch after detach, or
 * handlers registered while detached) are delivered once and marked
 * delivered. Idempotent: a call while already attached does nothing and
 * fires nothing. */
EMSCRIPTEN_KEEPALIVE
int mgs_script_attach_core(void) {
#ifndef ENABLE_SCRIPTING
	return -100;
#else
	if (!g_script_ready) return -1;
	struct Player* p = &g_players[0];
	if (!p->core) return -2;
	if (!g_script_attached) {
		mScriptContextAttachCore(&g_script_ctx, p->core);
		g_script_attached = true;
		script_fire_start();
	}
	return 0;
#endif
}

/* Fire the "start" callback explicitly (host-driven wakeup): unlike the
 * natural load/attach fires, this runs EVERY "start" handler regardless of
 * pending state (pending ones are marked delivered). */
EMSCRIPTEN_KEEPALIVE
int mgs_script_fire_start(void) {
#ifndef ENABLE_SCRIPTING
	return -100;
#else
	if (!g_script_ready) return -1;
	script_fire_start_all();
	return 0;
#endif
}

/* Restart scripting with a fresh context: quit (detach + release the old
 * context, old globals/callbacks/errors all dropped) + init (synthetic or
 * real core preserved; Family Mode quota defaults re-applied; attach fires
 * "start" with no handlers yet) + load. On a successful load "start" fires
 * once more (see mgs_script_load). A load failure leaves a fresh, empty
 * context (the invalid script did not run) and returns the load error;
 * the core is untouched either way. */
EMSCRIPTEN_KEEPALIVE
int mgs_script_restart(const uint8_t* ptr, size_t len) {
#ifndef ENABLE_SCRIPTING
	(void) ptr; (void) len;
	return -100;
#else
	if (!ptr || !len || len > 1024u * 1024u) return -2;
	mgs_script_quit();
	int init = mgs_script_init();
	if (init != 0) {
		return init;
	}
	return mgs_script_load(ptr, len);
#endif
}

/* INT_MIN means missing, unsupported, out of range, or not initialized. */
EMSCRIPTEN_KEEPALIVE
int mgs_script_get_global_int(const char* name, size_t len) {
#ifndef ENABLE_SCRIPTING
	(void) name; (void) len;
	return -100;
#else
	if (!g_script_ready || !name || !len || len > 128) return INT_MIN;
	char key[129];
	memcpy(key, name, len);
	key[len] = '\0';
	/* mScriptContextGetGlobal only reads the context rootScope, which does
	 * not see globals assigned by Lua code. Ask the Lua engine directly,
	 * as mGBA's own scripting tests do (lua->getGlobal). The coerced value
	 * is a fresh reference owned by the caller. */
	struct mScriptEngineContext* engine =
		HashTableLookup(&g_script_ctx.engines, "lua");
	if (!engine || !engine->getGlobal) return INT_MIN;
	struct mScriptValue* value = engine->getGlobal(engine, key);
	if (!value) return INT_MIN;
	double number;
	if (value->type == mSCRIPT_TYPE_MS_S32) number = value->value.s32;
	else if (value->type == mSCRIPT_TYPE_MS_U32) number = value->value.u32;
	else if (value->type == mSCRIPT_TYPE_MS_S64) number = (double) value->value.s64;
	else if (value->type == mSCRIPT_TYPE_MS_U64) number = (double) value->value.u64;
	else if (value->type == mSCRIPT_TYPE_MS_F32) number = value->value.f32;
	else if (value->type == mSCRIPT_TYPE_MS_F64) number = value->value.f64;
	else {
		mScriptValueDeref(value);
		return INT_MIN;
	}
	mScriptValueDeref(value);
	if (number != number || number <= (double) INT_MIN || number > (double) INT_MAX) return INT_MIN;
	return (int) number;
#endif
}

EMSCRIPTEN_KEEPALIVE
void mgs_script_quit(void) {
#ifdef ENABLE_SCRIPTING
	if (g_script_attached) mScriptContextDetachCore(&g_script_ctx);
	g_script_attached = false;
	if (g_script_ready) mScriptContextDeinit(&g_script_ctx);
	g_script_ready = false;
#endif
}

#define FRAME_CYCLES 280896 /* GBA VIDEO_TOTAL_LENGTH; GB supplies its own value */

EMSCRIPTEN_KEEPALIVE
void mgs_run_frame(void) {
	/* Event-by-event cooperative stepping, mirroring the desktop wrapper's
	 * frame loop: advance every player by one video frame's worth of cycles,
	 * switching between players whenever one sleeps on the lockstep link (a
	 * sleeping player is skipped, and the other player's work — delivering
	 * transfer data / acking — is what wakes it).
	 *
	 * Whole-frame stepping (runFrame per player) broke the link: the master's
	 * frame — including the transfer-complete cycle — finished before ANY slave
	 * ran, so the master's completeEvent fired before the slaves acked and it
	 * received 0xFFFF for every slave slot (master showed NO LINK while the
	 * slaves saw the master's pings fine). Stepping one timing event at a time
	 * lets a player pause mid-frame and resume exactly where it left off, so
	 * all players rendezvous at the transfer before the master's completeEvent
	 * fires — the same model the desktop app uses. */
	int32_t budgets[MAX_PLAYERS];
	for (int i = 0; i < g_count; ++i) {
		budgets[i] = g_players[i].running && g_players[i].core->frameCycles
			? g_players[i].core->frameCycles(g_players[i].core)
			: FRAME_CYCLES;
		if (budgets[i] < 1) budgets[i] = FRAME_CYCLES;
	}
	g_stat_steps = 0;
	g_stat_sleeps = 0;
	g_stat_wakes = 0;
	g_stat_cycles = 0;
	bool made_progress = true;
	int steps = 0;
	while (made_progress && steps < 100000) {
		made_progress = false;
		for (int i = 0; i < g_count; ++i) {
			struct Player* p = &g_players[i];
			if (!p->running || !player_can_run(i) || budgets[i] <= 0) {
				continue;
			}
			made_progress = true;
			int32_t before = mTimingCurrentTime(p->core->timing);
			p->core->runLoop(p->core);
			int32_t delta = mTimingCurrentTime(p->core->timing) - before;
			if (delta < 1) {
				delta = 1;
			}
			budgets[i] -= delta;
			g_stat_cycles += delta;
			++steps;
		}
	}
	g_stat_steps = steps;

	/* Pack each player's latest COMPLETED frame as RGBA8888 for direct
	 * putImageData use. A player that ends the tick mid-frame keeps its last
	 * complete frame (the software renderer draws scanlines incrementally and
	 * the ROM clears the buffer in vblank, so the live buffer is only complete
	 * for the instant between finishFrame and the next vblank clear — exactly
	 * when frameCounter increments). Snapshotting on frame-counter change, like
	 * the desktop wrapper, gives tear-free output. */
	for (int i = 0; i < g_count; ++i) {
		struct Player* p = &g_players[i];
		if (!p->running) {
			continue;
		}
		uint32_t fc = p->core->frameCounter(p->core);
		if (fc == g_last_fc[i]) {
			continue;
		}
		g_last_fc[i] = fc;
		const uint32_t* v = p->video;
		uint8_t* out = p->rgba;
		for (unsigned y = 0; y < p->height; ++y) {
			for (unsigned x = 0; x < p->width; ++x) {
				uint32_t px = v[y * MAX_W + x];
				size_t j = (size_t)y * p->width + x;
			out[j * 4 + 0] = (uint8_t)(px & 0xFF);
			out[j * 4 + 1] = (uint8_t)((px >> 8) & 0xFF);
			out[j * 4 + 2] = (uint8_t)((px >> 16) & 0xFF);
			out[j * 4 + 3] = 0xFF;
		}
	}

	/* Collect this frame's produced audio NOW: after a catch-up burst the
	 * cores' 2048-frame rings would otherwise overflow before the JS pump's
	 * next mgs_get_audio call (it reads the collected streams instead). */
	collect_audio();
}
}

EMSCRIPTEN_KEEPALIVE
uint8_t* mgs_get_video(int player) {
	if (player < 0 || player >= g_count) {
		return NULL;
	}
	return g_players[player].rgba;
}

EMSCRIPTEN_KEEPALIVE
unsigned mgs_get_video_width(int player) {
	return player >= 0 && player < g_count ? g_players[player].width : 0;
}

EMSCRIPTEN_KEEPALIVE
unsigned mgs_get_video_height(int player) {
	return player >= 0 && player < g_count ? g_players[player].height : 0;
}

EMSCRIPTEN_KEEPALIVE
int mgs_get_platform(int player) {
	return player >= 0 && player < g_count ? g_players[player].platform : mPLATFORM_NONE;
}

EMSCRIPTEN_KEEPALIVE
void mgs_set_keys(int player, uint32_t keys) {
	if (player < 0 || player >= g_count || !g_players[player].running) {
		return;
	}
	/* The frontend keeps the GBA bit layout for controls. GB's input enum
	 * orders directions after A/B/Select/Start differently, so translate the
	 * shared UI mask before handing it to the SM83 core. */
	if (g_players[player].platform == mPLATFORM_GB) {
		uint32_t gb = 0;
		if (keys & KEY_A) gb |= 1u << 0;
		if (keys & KEY_B) gb |= 1u << 1;
		if (keys & KEY_SELECT) gb |= 1u << 2;
		if (keys & KEY_START) gb |= 1u << 3;
		if (keys & KEY_RIGHT) gb |= 1u << 4;
		if (keys & KEY_LEFT) gb |= 1u << 5;
		if (keys & KEY_UP) gb |= 1u << 6;
		if (keys & KEY_DOWN) gb |= 1u << 7;
		keys = gb;
	}
	g_players[player].core->setKeys(g_players[player].core, keys);
}

static int16_t g_mix[AUDIO_MAX_FRAMES * 2];
static int g_mix_frames = 0;
static int16_t g_tmp[AUDIO_MAX_FRAMES * 2];
/* Per-player collected-audio streams (interleaved stereo s16, consumed by
 * mgs_get_audio; see the long note above for why these exist). */
#define AUDIO_STREAM_FRAMES 8192 /* ~500ms at 32768 Hz; oldest half dropped when full */
static int16_t g_astream[MAX_PLAYERS][AUDIO_STREAM_FRAMES * 2];
static size_t g_astream_used[MAX_PLAYERS];   /* total frames currently buffered */
static size_t g_astream_head[MAX_PLAYERS];   /* consumed offset into the buffer */

/* Drains each core's produced audio into its per-player stream. Runs after
 * every stepped frame (see the collection note above for why per-frame). */
static void collect_audio_player(int i) {
	struct Player* p = &g_players[i];
	if (!p->running) {
		return;
	}
	struct mAudioBuffer* buf = p->core->getAudioBuffer(p->core);
	if (!buf) {
		return;
	}
	/* Occupied region of the stream is [head, head + used). */
	size_t read;
	while ((read = mAudioBufferRead(buf, g_tmp, AUDIO_MAX_FRAMES)) > 0) {
		if (g_astream_head[i] + g_astream_used[i] + read > AUDIO_STREAM_FRAMES) {
			size_t drop = g_astream_head[i] + g_astream_used[i] + read - AUDIO_STREAM_FRAMES;
			if (drop > g_astream_used[i]) {
				drop = g_astream_used[i];
			}
			const size_t kept = g_astream_used[i] - drop;
			if (kept > 0) {
				memmove(g_astream[i], g_astream[i] + (g_astream_head[i] + drop) * 2, kept * 2 * sizeof(int16_t));
			}
			g_astream_head[i] = 0;
			g_astream_used[i] = kept;
		}
		memcpy(g_astream[i] + (g_astream_head[i] + g_astream_used[i]) * 2, g_tmp, read * 2 * sizeof(int16_t));
		g_astream_used[i] += read;
	}
}

static void collect_audio(void) {
	for (int i = 0; i < g_count; ++i) {
		collect_audio_player(i);
	}
}

static void reset_audio_streams(void) {
	memset(g_astream_used, 0, sizeof(g_astream_used));
	memset(g_astream_head, 0, sizeof(g_astream_head));
}
/* Audio routing, mirroring the desktop Audio menu: 0 = mute, 1-4 = that
 * player's whole mix (music + SFX together — the core can't split them),
 * 5 = blend all players (default, so in-browser play hears everyone). */
static int g_audio_source = 5;

static inline int16_t clamp16(int32_t v) {
	if (v > 32767) {
		return 32767;
	}
	if (v < -32768) {
		return -32768;
	}
	return (int16_t) v;
}

EMSCRIPTEN_KEEPALIVE
void mgs_set_audio_source(int n) {
	g_audio_source = n;
}

EMSCRIPTEN_KEEPALIVE
int16_t* mgs_get_audio(void) {
	g_mix_frames = 0;
	if (g_audio_source == 0) {
		/* Muted: nothing is handed to the JS pump. Streams still collect
		 * (mgs_run_frame) and self-bound via their oldest-aware cap. */
		return g_mix;
	}
	if (g_audio_source >= 1 && g_audio_source <= 4) {
		/* Single player's whole mix. */
		int i = g_audio_source - 1;
		if (i >= g_count || !g_players[i].running) {
			return g_mix;
		}
		size_t used = g_astream_used[i] - g_astream_head[i];
		if (used == 0) {
			return g_mix;
		}
		if (used > AUDIO_MAX_FRAMES) {
			used = AUDIO_MAX_FRAMES; /* g_mix capacity; leftover is NOT dropped */
		}
		memcpy(g_mix, g_astream[i] + g_astream_head[i] * 2, used * 2 * sizeof(int16_t));
		g_astream_head[i] += used;
		g_mix_frames = (int) used;
		return g_mix;
	}
	/* Mix all players (default). Every consumed player advances by the SAME
	 * number of frames so the mix stays time-aligned across cores, even after
	 * a player slept through part of a catch-up burst. */
	int running = 0;
	size_t best = AUDIO_MAX_FRAMES;
	for (int i = 0; i < g_count; ++i) {
		struct Player* p = &g_players[i];
		if (!p->running) {
			continue;
		}
		++running;
		size_t used = g_astream_used[i] - g_astream_head[i];
		if (used < best) {
			best = used;
		}
	}
	if (running == 0 || best == 0) {
		return g_mix;
	}
	/* First running player seeds the mix; the rest sum in (with clamp). */
	bool seeded = false;
	for (int i = 0; i < g_count; ++i) {
		struct Player* p = &g_players[i];
		if (!p->running) {
			continue;
		}
		const int16_t* src = g_astream[i] + g_astream_head[i] * 2;
		if (!seeded) {
			memcpy(g_mix, src, best * 2 * sizeof(int16_t));
			seeded = true;
		} else {
			for (size_t j = 0; j < best * 2; ++j) {
				g_mix[j] = clamp16((int32_t) g_mix[j] + src[j]);
			}
		}
		g_astream_head[i] += best;
	}
	g_mix_frames = (int) best;
	return g_mix;
}

EMSCRIPTEN_KEEPALIVE
int mgs_audio_frames(void) {
	return g_mix_frames;
}

EMSCRIPTEN_KEEPALIVE
unsigned mgs_get_audio_rate(void) {
	if (g_audio_source >= 1 && g_audio_source <= 4) {
		int i = g_audio_source - 1;
		if (i < g_count && g_players[i].running && g_players[i].core->audioSampleRate) {
			return g_players[i].core->audioSampleRate(g_players[i].core);
		}
	}
	/* A mixed stream can only have one advertised rate. All players currently
	 * share a ROM/platform; keep the historical GBA rate as the safe fallback. */
	return 32768;
}

static uint8_t* g_state = NULL;
static size_t g_state_size = 0;

EMSCRIPTEN_KEEPALIVE
size_t mgs_save_state(int player) {
	free(g_state);
	g_state = NULL;
	g_state_size = 0;
	if (player < 0 || player >= g_count || !g_players[player].running) {
		return 0;
	}
	struct Player* p = &g_players[player];
	size_t sz = p->core->stateSize(p->core);
	if (sz == 0) {
		return 0;
	}
	g_state = malloc(sz);
	if (!g_state) {
		return 0;
	}
	if (!p->core->saveState(p->core, g_state)) {
		free(g_state);
		g_state = NULL;
		return 0;
	}
	g_state_size = sz;
	return sz;
}

EMSCRIPTEN_KEEPALIVE
uint8_t* mgs_state_ptr(void) {
	return g_state;
}

EMSCRIPTEN_KEEPALIVE
int mgs_load_state(int player) {
	if (!g_state || g_state_size == 0) {
		return -1;
	}
	if (player < 0 || player >= g_count || !g_players[player].running) {
		return -2;
	}
	return g_players[player].core->loadState(g_players[player].core, g_state) ? 0 : -3;
}

/* JS-side save management: load a state blob owned by JS into one player.
 * The frontend keeps one state per player (quick-save all), so it malls a
 * buffer, copies the bytes in, and hands them over — no shared global. */
EMSCRIPTEN_KEEPALIVE
int mgs_load_state_bytes(int player, const uint8_t* data, size_t size) {
	if (player < 0 || player >= g_count || !g_players[player].running) {
		return -2;
	}
	if (!data || size == 0) {
		return -1;
	}
	return g_players[player].core->loadState(g_players[player].core, data) ? 0 : -3;
}

/* Battery save (SRAM/flash) import/export, straight from the core — the same
 * primitives the desktop wrapper uses (gba.rs export_save/import_save: core
 * vtable savedataClone/savedataRestore). Returned bytes are a raw .sav file
 * (RetroArch's per-core .srm for GBA games is byte-identical data). Buffer is
 * owned here like the save-state global: capture returns the size, the next
 * pointer read for export is fetched via mgs_save_ptr(). */
static uint8_t* g_savbuf = NULL;
static size_t g_savbuf_size = 0;

EMSCRIPTEN_KEEPALIVE
size_t mgs_export_save(int player) {
	free(g_savbuf);
	g_savbuf = NULL;
	g_savbuf_size = 0;
	if (player < 0 || player >= g_count || !g_players[player].running) {
		return 0;
	}
	struct Player* p = &g_players[player];
	if (!p->core->savedataClone) {
		return 0;
	}
	void* sram = NULL;
	size_t sz = p->core->savedataClone(p->core, &sram);
	if (sz == 0 || !sram) {
		return 0;
	}
	g_savbuf = malloc(sz);
	if (!g_savbuf) {
		free(sram);
		return 0;
	}
	memcpy(g_savbuf, sram, sz);
	free(sram);
	g_savbuf_size = sz;
	return sz;
}

EMSCRIPTEN_KEEPALIVE
uint8_t* mgs_save_ptr(void) {
	return g_savbuf;
}

/* Feed raw .sav/.srm battery bytes into one player. Snapped against the
 * core's type-tagged savedata, so RetroArch .srm and mGBA .sav both load.
 * Returns 0 on success (same rc convention as mgs_load_state_bytes). */
EMSCRIPTEN_KEEPALIVE
int mgs_import_save(int player, const uint8_t* data, size_t size) {
	if (player < 0 || player >= g_count || !g_players[player].running) {
		return -2;
	}
	if (!data || size == 0) {
		return -1;
	}
	struct Player* p = &g_players[player];
	if (!p->core->savedataRestore) {
		return -3;
	}
	/* Copy first: savedataRestore may load a save whose next-of-kin owns the
	 * buffer (JS keeps its own copy either way, but a copy makes ownership
	 * unambiguous and matches the desktop path's file-backed semantics). */
	uint8_t* copy = malloc(size);
	if (!copy) {
		return -4;
	}
	memcpy(copy, data, size);
	int ok = p->core->savedataRestore(p->core, copy, size, 1);
	free(copy);
	return ok ? 0 : -5;
}

/* After a state-set import, the lockstep coordinator's per-player event
 * queues and asleep flags come back with the restored cores (mid-link saves
 * carry them in the driver state), and if they're left in place the games
 * freeze or corrupt their first handshake rounds. The desktop wrapper resets
 * every driver after loading states (EmulationManager::load_state_set);
 * mirror that here so browser imports behave identically. Call AFTER all
 * players' states are loaded. */
EMSCRIPTEN_KEEPALIVE
void mgs_reset_sio(void) {
	if (!g_has_coord) {
		return;
	}
	for (int i = 0; i < g_count; ++i) {
		if (g_drivers[i].d.p && g_drivers[i].d.reset) {
			g_drivers[i].d.reset(&g_drivers[i].d);
		}
	}
}

/* Turn the Four Swords link assist (and its deadlock kick) on or off.
 *
 * The assist pokes the game's private link state every ~2 s while the games sit
 * in the link-screen mode. It has never moved them off the linking screen in any
 * model, and sessions that run with it show the emulated game fetching from
 * unmapped memory (Out of bounds ROM 0x0D000000, Bad BIOS 0x00000000, Bad memory
 * 0xffffeXXX), so the frontend leaves it OFF unless explicitly asked for it with
 * `?fsassist=1`. See GBASIOLockstepCoordinatorSetFSSuppressed. */
EMSCRIPTEN_KEEPALIVE
void mgs_set_fs_assist(int enabled) {
	if (!g_has_coord) {
		return;
	}
	GBASIOLockstepCoordinatorSetFSSuppressed(&g_coord, !enabled);
}

/* Stepping stats for the most recent mgs_run_frame: loop iterations, lockstep
 * sleep/wake counts (transfer rendezvous activity), and emulated cycles. */
EMSCRIPTEN_KEEPALIVE
void mgs_get_stats(int out[4]) {
	out[0] = g_stat_steps;
	out[1] = g_stat_sleeps;
	out[2] = g_stat_wakes;
	out[3] = (int) g_stat_cycles;
}

EMSCRIPTEN_KEEPALIVE
void mgs_gb_test_transfer(int player, unsigned value, int fast) {
	if (!g_has_gb_coord || g_platform != mPLATFORM_GB || player < 0 || player >= MAX_GBS ||
			player >= g_count || !g_players[player].running) {
		return;
	}
	/* A GB transfer is initiated only after both ends have enabled their
	 * serial clocks.  The old probe enabled one node, which correctly left the
	 * coordinator idle and made the smoke test look like a broken link.  Drive
	 * both nodes here, just as two real games do during a link transaction. */
	for (int i = 0; i < MAX_GBS; ++i) {
		if (i >= g_count || !g_players[i].running) {
			continue;
		}
		struct GB* gb = (struct GB*) g_players[i].core->board;
		uint8_t tx = (uint8_t)(i == player ? value : (value ^ 0xFF));
		gb->memory.io[GB_REG_SB] = tx;
		GBSIOWriteSB(&gb->sio, tx);
		uint8_t sc = (uint8_t) (0x81 | (fast ? 0x02 : 0x00));
		gb->memory.io[GB_REG_SC] = sc;
		GBSIOWriteSC(&gb->sio, sc);
	}
}

EMSCRIPTEN_KEEPALIVE
unsigned mgs_gb_read_sb(int player) {
	if (g_platform != mPLATFORM_GB || player < 0 || player >= g_count || !g_players[player].running) {
		return 0xFF;
	}
	struct GB* gb = (struct GB*) g_players[player].core->board;
	return gb->memory.io[GB_REG_SB];
}

EMSCRIPTEN_KEEPALIVE
unsigned mgs_gb_read_sc(int player) {
	if (g_platform != mPLATFORM_GB || player < 0 || player >= g_count || !g_players[player].running) {
		return 0xFF;
	}
	struct GB* gb = (struct GB*) g_players[player].core->board;
	return gb->memory.io[GB_REG_SC];
}

EMSCRIPTEN_KEEPALIVE
void mgs_quit(void) {
	mgs_script_quit();
	for (int i = 0; i < g_count; ++i) {
		struct Player* p = &g_players[i];
		if (p->core) {
			if (p->running
#ifdef ENABLE_SCRIPTING
				&& !(i == 0 && g_synthetic_core)
#endif
			) {
				p->core->unloadROM(p->core);
			}
#ifdef ENABLE_SCRIPTING
			if (i == 0 && g_synthetic_core) mCoreConfigDeinit(&p->core->config);
#endif
			p->core->deinit(p->core);
			free(p->core);
			p->core = NULL;
			p->running = false;
		}
	}
	/* Cores are torn down first: their SIO drivers call back into the
	 * coordinator during teardown, so it must outlive them. */
	if (g_has_coord) {
		GBASIOLockstepCoordinatorDeinit(&g_coord);
		g_has_coord = false;
	}
	deinit_gb_coord();
	free(g_state);
	g_state = NULL;
	g_state_size = 0;
	g_count = 0;
	g_platform = mPLATFORM_NONE;
#ifdef ENABLE_SCRIPTING
	g_synthetic_core = false;
#endif
}
