/* Copyright (c) 2013-2022 Jeffrey Pfau
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#include <mgba/internal/script/lua.h>

#include <mgba/internal/script/socket.h>
#include <mgba/script/context.h>
#include <mgba/script/macros.h>
#include <mgba/script/types.h>
#include <mgba-util/string.h>

#include <lualib.h>
#include <lauxlib.h>

#include <ctype.h>
#include <string.h>
#include <time.h>
#ifndef _WIN32
#include <sys/time.h>
#endif

#ifdef _WIN32
#include <windows.h>
#endif

#define MAX_KEY_SIZE 128
#define LUA_NAME "lua"

#define mSCRIPT_TYPE_MS_LUA_FUNC (&mSTLuaFunc)

static struct mScriptEngineContext* _luaCreate(struct mScriptEngine2*, struct mScriptContext*);

static void _luaDestroy(struct mScriptEngineContext*);
static bool _luaIsScript(struct mScriptEngineContext*, const char*, struct VFile*);
static struct mScriptValue* _luaGetGlobal(struct mScriptEngineContext*, const char* name);
static bool _luaSetGlobal(struct mScriptEngineContext*, const char* name, struct mScriptValue*);
static struct mScriptValue* _luaRootScope(struct mScriptEngineContext*);
static bool _luaLoad(struct mScriptEngineContext*, const char*, struct VFile*);
static bool _luaRun(struct mScriptEngineContext*);
static const char* _luaGetError(struct mScriptEngineContext*);
static void _luaNewMetatable(lua_State*, const char*, const luaL_Reg*);
static const char* _luaTolstring(lua_State*, int, size_t*);

static bool _luaCall(struct mScriptFrame*, void* context);

static void _freeFrame(struct mScriptList* frame);
static void _autofreeFrame(struct mScriptContext* context, struct mScriptList* frame);

struct mScriptEngineContextLua;
static bool _luaPushFrame(struct mScriptEngineContextLua*, lua_State*, struct mScriptList*);
static bool _luaPopFrame(struct mScriptEngineContextLua*, lua_State*, struct mScriptList*);
static bool _luaInvoke(struct mScriptEngineContextLua*, struct mScriptFrame*, int funcRef);

static struct mScriptValue* _luaCoerce(struct mScriptEngineContextLua* luaContext, lua_State*, bool pop);
static bool _luaWrap(struct mScriptEngineContextLua* luaContext, lua_State*, struct mScriptValue*);

static void _luaDeref(struct mScriptValue*);

static int _luaThunk(lua_State* lua);
static int _luaGetObject(lua_State* lua);
static int _luaSetObject(lua_State* lua);
static int _luaGcObject(lua_State* lua);
static int _luaGetTable(lua_State* lua);
static int _luaLenTable(lua_State* lua);
static int _luaPairsTable(lua_State* lua);
static int _luaGetList(lua_State* lua);
static int _luaLenList(lua_State* lua);

static int _luaRequireShim(lua_State* lua);
static int _luaPrintShim(lua_State* lua);
static int _luaInvokeProtected(lua_State* lua);

static const char* _socketLuaSource =
	"socket = {\n"
	"  ERRORS = {},\n"
	"  tcp = function() return socket._create(_socket.create(), socket._tcpMT) end,\n"
	"  bind = function(address, port)\n"
	"    local s = socket.tcp()\n"
	"    local ok, err = s:bind(address, port)\n"
	"    if ok then return s end\n"
	"    return ok, err\n"
	"  end,\n"
	"  connect = function(address, port)\n"
	"    local s = socket.tcp()\n"
	"    local ok, err = s:connect(address, port)\n"
	"    if ok then return s end\n"
	"    return ok, err\n"
	"  end,\n"
	"  _create = function(sock, mt) return setmetatable({\n"
	"    _s = sock,\n"
	"    _callbacks = {},\n"
	"    _nextCallback = 1,\n"
	"  }, mt) end,\n"
	"  _wrap = function(status)\n"
	"    if status == 0 then return 1 end\n"
	"    return nil, socket.ERRORS[status] or ('error#' .. status)\n"
	"  end,\n"
	"  _mt = {\n"
	"    __index = {\n"
	"      close = function(self)\n"
	"        if self._onframecb then\n"
	"          callbacks:remove(self._onframecb)\n"
	"          self._onframecb = nil\n"
	"        end\n"
	"        self._callbacks = {}\n"
	"        return self._s:close()\n"
	"      end,\n"
	"      add = function(self, event, callback)\n"
	"        if not self._callbacks[event] then self._callbacks[event] = {} end\n"
	"        local cbid = self._nextCallback\n"
	"        self._nextCallback = cbid + 1\n"
	"        self._callbacks[event][cbid] = callback\n"
	"        return cbid\n"
	"      end,\n"
	"      remove = function(self, cbid)\n"
	"        for _, group in pairs(self._callbacks) do\n"
	"          if group[cbid] then\n"
	"            group[cbid] = nil\n"
	"          end\n"
	"        end\n"
	"      end,\n"
	"      _dispatch = function(self, event, ...)\n"
	"        if not self._callbacks[event] then return end\n"
	"        for k, cb in pairs(self._callbacks[event]) do\n"
	"          if cb then\n"
	"            local ok, ret = pcall(cb, self, ...)\n"
	"            if not ok then console:error(ret) end\n"
	"          end\n"
	"        end\n"
	"      end,\n"
	"    },\n"
	"  },\n"
	"  _tcpMT = {\n"
	"    __index = {\n"
	"      _hook = function(self, status)\n"
	"        if status == 0 then\n"
	"          self._onframecb = callbacks:add('frame', function() self:poll() end)\n"
	"        end\n"
	"        return socket._wrap(status)\n"
	"      end,\n"
	"      bind = function(self, address, port)\n"
	"        return socket._wrap(self._s:open(address or '', port))\n"
	"      end,\n"
	"      connect = function(self, address, port)\n"
	"        local status = self._s:connect(address, port)\n"
	"        return self:_hook(status)\n"
	"      end,\n"
	"      listen = function(self, backlog)\n"
	"        local status = self._s:listen(backlog or 1)\n"
	"        return self:_hook(status)\n"
	"      end,\n"
	"      accept = function(self)\n"
	"        local client = self._s:accept()\n"
	"        if client.error ~= 0 then\n"
	"          client:close()\n"
	"          return socket._wrap(client.error)\n"
	"        end\n"
	"        local sock = socket._create(client, socket._tcpMT)\n"
	"        sock:_hook(0)\n"
	"        return sock\n"
	"      end,\n"
	"      send = function(self, data, i, j)\n"
	"        local result = self._s:send(string.sub(data, i or 1, j))\n"
	"        if result < 0 then return socket._wrap(self._s.error) end\n"
	"        if i then return result + i - 1 end\n"
	"        return result\n"
	"      end,\n"
	// TODO: This does not match the API for LuaSocket's receive() implementation
	"      receive = function(self, maxBytes)\n"
	"        local result = self._s:recv(maxBytes)\n"
	"        if (not result or #result == 0) and self._s.error ~= 0 then\n"
	"          return socket._wrap(self._s.error)\n"
	"        elseif not result or #result == 0 then\n"
	"          return nil, 'disconnected'\n"
	"        end\n"
	"        return result or ''\n"
	"      end,\n"
	"      hasdata = function(self)\n"
	"        local status = self._s:select(0)\n"
	"        if status < 0 then\n"
	"          return socket._wrap(self._s.error)\n"
	"        end\n"
	"        return status > 0\n"
	"      end,\n"
	"      poll = function(self)\n"
	"        local status, err = self:hasdata()\n"
	"        if err then\n"
	"          self:_dispatch('error', err)\n"
	"        elseif status then\n"
	"          self:_dispatch('received')\n"
	"        end\n"
	"      end,\n"
	"    },\n"
	"  },\n"
	"  _errMT = {\n"
	"    __index = function (tbl, key)\n"
	"      return rawget(tbl, C.SOCKERR[key])\n"
	"    end,\n"
	"  },\n"
	"}\n"
	"setmetatable(socket._tcpMT.__index, socket._mt)\n"
	"setmetatable(socket.ERRORS, socket._errMT)\n";

static const struct _mScriptSocketError {
	enum mSocketErrorCode err;
	const char* message;
} _mScriptSocketErrors[] = {
	{ mSCRIPT_SOCKERR_UNKNOWN_ERROR, "unknown error" },
	{ mSCRIPT_SOCKERR_OK, NULL },
	{ mSCRIPT_SOCKERR_AGAIN, "temporary failure" },
	{ mSCRIPT_SOCKERR_ADDRESS_IN_USE, "address in use" },
	{ mSCRIPT_SOCKERR_DENIED, "access denied" },
	{ mSCRIPT_SOCKERR_UNSUPPORTED, "unsupported" },
	{ mSCRIPT_SOCKERR_CONNECTION_REFUSED, "connection refused" },
	{ mSCRIPT_SOCKERR_NETWORK_UNREACHABLE, "network unreachable" },
	{ mSCRIPT_SOCKERR_TIMEOUT, "timeout" },
	{ mSCRIPT_SOCKERR_FAILED, "failed" },
	{ mSCRIPT_SOCKERR_NOT_FOUND, "not found" },
	{ mSCRIPT_SOCKERR_NO_DATA, "no data" },
	{ mSCRIPT_SOCKERR_OUT_OF_MEMORY, "out of memory" },
};
static const int _mScriptSocketNumErrors = sizeof(_mScriptSocketErrors) / sizeof(struct _mScriptSocketError);

#if LUA_VERSION_NUM < 503
#define lua_pushinteger lua_pushnumber

static int _luaPairs(lua_State* lua) {
	luaL_checkany(lua, 1);
	if (luaL_getmetafield(lua, 1, "__pairs") == LUA_TNIL) {
		lua_getglobal(lua, "next");
		lua_pushvalue(lua, 1);
		lua_pushnil(lua);
	} else {
		lua_pushvalue(lua, 1);
		lua_call(lua, 1, 3);
	}
	return 3;
}

static int _luaIpairsIter(lua_State* lua) {
	lua_Integer i = luaL_checkinteger(lua, 2) + 1;
	lua_pushinteger(lua, i);
	lua_pushvalue(lua, -1);
	lua_gettable(lua, 1);
	return (lua_type(lua, -1) == LUA_TNIL) ? 1 : 2;
}

static int _luaIpairs(lua_State* lua) {
	luaL_checkany(lua, 1);
	lua_pushcfunction(lua, _luaIpairsIter);
	lua_pushvalue(lua, 1);
	lua_pushinteger(lua, 0);
	return 3;
}
#endif

#ifndef LUA_OK
#define LUA_OK 0
#endif

#if LUA_VERSION_NUM < 502
#define luaL_traceback(L, M, S, level) lua_pushstring(L, S)
#define lua_pushglobaltable(L) lua_pushvalue(L, LUA_GLOBALSINDEX)
#endif

const struct mScriptType mSTLuaFunc;

mSCRIPT_DECLARE_DOC_STRUCT(LUA_NAME, socket);
mSCRIPT_DECLARE_DOC_STRUCT_METHOD(LUA_NAME, socket, S64, add, 2, STR, event, LUA_FUNC, callback);
mSCRIPT_DECLARE_DOC_STRUCT_VOID_METHOD(LUA_NAME, socket, remove, 1, S64, cbid);
mSCRIPT_DECLARE_DOC_STRUCT_METHOD(LUA_NAME, socket, S32, bind, 2, STR, address, U16, port);
mSCRIPT_DECLARE_DOC_STRUCT_METHOD(LUA_NAME, socket, S32, connect, 2, STR, address, U16, port);
mSCRIPT_DECLARE_DOC_STRUCT_METHOD_WITH_DEFAULTS(LUA_NAME, socket, S32, listen, 1, S32, backlog);
mSCRIPT_DECLARE_DOC_STRUCT_METHOD(LUA_NAME, socket, DS(socket), accept, 0);
mSCRIPT_DECLARE_DOC_STRUCT_METHOD_WITH_DEFAULTS(LUA_NAME, socket, S32, send, 3, STR, data, S64, i, S64, j);
mSCRIPT_DECLARE_DOC_STRUCT_METHOD(LUA_NAME, socket, STR, receive, 1, S64, maxBytes);
mSCRIPT_DECLARE_DOC_STRUCT_METHOD(LUA_NAME, socket, BOOL, hasdata, 0);
mSCRIPT_DECLARE_DOC_STRUCT_VOID_METHOD(LUA_NAME, socket, poll, 0);

mSCRIPT_DEFINE_DOC_STRUCT(LUA_NAME, socket)
	mSCRIPT_DEFINE_CLASS_DOCSTRING(
		"An instance of a TCP socket. Most of these functions will return two values if an error occurs; "
		"the first value is `nil` and the second value is an error string from socket.ERRORS"
	)
	mSCRIPT_DEFINE_DOCSTRING(
		"Add a callback for a named event. The returned id can be used to remove it later. "
		"Events get checked once per frame but can be checked manually using " LUA_NAME "::struct::socket.poll. "
		"The following callbacks are defined:\n\n"
		"- **received**: New data has been received and can be read\n"
		"- **error**: An error has occurred on the socket\n"
	)
	mSCRIPT_DEFINE_DOC_STRUCT_METHOD(LUA_NAME, socket, add)
	mSCRIPT_DEFINE_DOCSTRING("Remove a callback with the previously returned id")
	mSCRIPT_DEFINE_DOC_STRUCT_METHOD(LUA_NAME, socket, remove)
	mSCRIPT_DEFINE_DOCSTRING("Creates a new socket for an incoming connection from a listening server socket")
	mSCRIPT_DEFINE_DOC_STRUCT_METHOD(LUA_NAME, socket, accept)
	mSCRIPT_DEFINE_DOCSTRING("Bind the socket to a specific interface and port. Use `nil` for `address` to bind to all interfaces")
	mSCRIPT_DEFINE_DOC_STRUCT_METHOD(LUA_NAME, socket, bind)
	mSCRIPT_DEFINE_DOCSTRING(
		"Opens a TCP connection to the specified address and port.\n\n"
		"**Caution:** This is a blocking call. The emulator will not respond until "
		"the connection either succeeds or fails"
	)
	mSCRIPT_DEFINE_DOC_STRUCT_METHOD(LUA_NAME, socket, connect)
	mSCRIPT_DEFINE_DOCSTRING(
		"Begins listening for incoming connections. The socket must have first been "
		"bound with the " LUA_NAME "::struct::socket.bind function"
	)
	mSCRIPT_DEFINE_DOC_STRUCT_METHOD(LUA_NAME, socket, listen)
	mSCRIPT_DEFINE_DOCSTRING(
		"Writes a string to the socket. If `i` and `j` are provided, they have the same semantics "
		"as the parameters to `string.sub` to write a substring. Returns the last index written"
	)
	mSCRIPT_DEFINE_DOC_STRUCT_METHOD(LUA_NAME, socket, send)
	mSCRIPT_DEFINE_DOCSTRING(
		"Read up to `maxBytes` bytes from the socket and return them. "
		"If the socket has been disconnected or an error occurs, it will return `nil, error` instead"
	)
	mSCRIPT_DEFINE_DOC_STRUCT_METHOD(LUA_NAME, socket, receive)
	mSCRIPT_DEFINE_DOCSTRING("Check if a socket has data ready to receive, and return true if so")
	mSCRIPT_DEFINE_DOC_STRUCT_METHOD(LUA_NAME, socket, hasdata)
	mSCRIPT_DEFINE_DOCSTRING("Manually check for events on this socket and dispatch associated callbacks")
	mSCRIPT_DEFINE_DOC_STRUCT_METHOD(LUA_NAME, socket, poll)
mSCRIPT_DEFINE_END;

mSCRIPT_DEFINE_DOC_STRUCT_BINDING_DEFAULTS(LUA_NAME, socket, listen)
	mSCRIPT_S32(1),
mSCRIPT_DEFINE_DEFAULTS_END;

mSCRIPT_DEFINE_DOC_STRUCT_BINDING_DEFAULTS(LUA_NAME, socket, send)
	mSCRIPT_NO_DEFAULT,
	mSCRIPT_S64(0),
	mSCRIPT_S64(0),
mSCRIPT_DEFINE_DEFAULTS_END;

mSCRIPT_DEFINE_DOC_FUNCTION(LUA_NAME, socket_tcp, DS(socket), 0);
mSCRIPT_DEFINE_DOC_FUNCTION(LUA_NAME, socket_bind, DS(socket), 2, STR, address, U16, port);
mSCRIPT_DEFINE_DOC_FUNCTION(LUA_NAME, socket_connect, DS(socket), 2, STR, address, U16, port);

const struct mScriptType mSTLuaFunc = {
	.base = mSCRIPT_TYPE_FUNCTION,
	.size = 0,
	.name = LUA_NAME "::function",
	.details = {
		.function = {
			.parameters = {
				.variable = true
			},
			.returnType = {
				.variable = true
			}
		}
	},
	.alloc = NULL,
	.free = _luaDeref,
	.hash = NULL,
	.equal = NULL,
	.cast = NULL,
};

struct mScriptEngineContextLua {
	struct mScriptEngineContext d;
	lua_State* lua;
	int func;
	int require;
	char* lastError;
	/* Family Mode quota state (see include/mgba/internal/script/lua.h) */
	uint64_t instructionLimit; /* 0 = unlimited */
	uint64_t invocationLimit;  /* EFFECTIVE limit of the current external invocation: 10x instructionLimit for a load chunk run, = instructionLimit otherwise (derived at every external entry; 0 = unlimited) */
	uint64_t instructionCount; /* approx. instructions in the current external invocation */
	uint64_t instructionLast;  /* approx. instructions in the last completed external invocation */
	uint64_t aggregateInstructionCount; /* approx. instructions charged to the current callback batch */
	uint64_t aggregateInstructionLast;  /* approx. instructions charged to the last completed callback batch */
	size_t memoryLimit;        /* 0 = unlimited */
	size_t memoryUsed;
	size_t memoryPeak;
	size_t memoryDenied;       /* allocations rejected by the cap */
	uint64_t errorCount;
	uint64_t quotaErrorCount;
	uint64_t suppressedLogs;
	char* lastLoggedError;     /* previous error message, for consecutive-duplicate suppression */
	int lastErrorCode;
	bool quotaExceeded;        /* sticky within an external invocation */
	bool memQuotaExceeded;     /* an allocation was denied by the cap in this invocation */
	bool quotaCounted;         /* this invocation's quota error was already counted */
	int invokeDepth;           /* _luaInvoke nesting depth (0 = external invocation) */
	int batchDepth;            /* mScriptEngineLuaBegin/EndCallbackBatch nesting (0 = no batch) */
	bool invocationIsLoad;     /* the current external invocation is a load chunk run (set at its entry; lets SetQuota re-derive invocationLimit mid-invocation) */
	bool loadRunPending;       /* _luaRun marked the next _luaInvoke entry as a load chunk run (consumed at that entry, never left set) */
	int64_t deadlineUs;        /* wall-clock deadline of the current external invocation (0 = unarmed) */
	int64_t batchDeadlineUs;   /* wall-clock deadline of the current callback batch (0 = unarmed) */
	uint32_t timeTripCalls;     /* _luaQuotaTimeTrip calls since the last real clock read (FIX3b throttle; pre-armed at every external entry so the first checkpoint of an invocation reads) */
	uint64_t timeTripInstrMark;/* instructionCount at the last real clock read (FIX3b throttle anchor; only ever set to the current counter, so the unsigned window diff never wraps) */
	uint64_t invocationSerial; /* FIX6: bumped at every external _luaInvoke entry (where instructionCount resets); gmatch iterators amortize their full first-iteration charge per invocation with it */
};

struct mScriptEngineContextLuaRef {
	struct mScriptEngineContextLua* context;
	int ref;
};

static struct mScriptEngineLua {
	struct mScriptEngine2 d;
} _engineLua = {
	.d = {
		.name = LUA_NAME,
		.init = NULL,
		.deinit = NULL,
		.create = _luaCreate
	}
};

struct mScriptEngine2* const mSCRIPT_ENGINE_LUA = &_engineLua.d;

static const luaL_Reg _mSTStruct[] = {
	{ "__index", _luaGetObject },
	{ "__newindex", _luaSetObject },
	{ "__gc", _luaGcObject },
	{ NULL, NULL }
};

static const luaL_Reg _mSTTable[] = {
	{ "__index", _luaGetTable },
	{ "__len", _luaLenTable },
	{ "__pairs", _luaPairsTable },
	{ "__gc", _luaGcObject },
	{ NULL, NULL }
};

static const luaL_Reg _mSTList[] = {
	{ "__index", _luaGetList },
	{ "__len", _luaLenList },
	{ "__gc", _luaGcObject },
	{ NULL, NULL }
};

/* ---- Family Mode quota machinery ----
 * Allocator, instruction-budget hook, wall-clock deadlines, the callback-batch
 * aggregate and anti-bypass wrappers. The Lua state is created with
 * lua_newstate(_luaQuotaAlloc, ctx) so all Lua-side allocations are tracked
 * and capped; a count hook approximates executed VM instructions per external
 * invocation; the allocator charges C work (bytes/16) for allocations made
 * inside an invocation so Lua loops driving heavy C functions cannot bypass
 * the CPU budget; pcall/xpcall/coroutine wrappers make a quota error
 * uncatchable so scripts cannot loop through it.
 *
 * Two limits govern the CPU budget (full rationale in lua.h):
 *   - instructionLimit (configured, set by SetQuota/defaults): the budget
 *     of every per-invocation check EXCEPT a load chunk run, and of every
 *     batch-aggregate check and batch deadline, without exception;
 *   - invocationLimit (effective, derived at each external entry):
 *     instructionLimit, or 10x instructionLimit when this external
 *     invocation is a load's chunk run (_luaRun's mark). Every
 *     per-invocation ceiling — the count hook, the allocator charge, the
 *     heavy-C wrapper charges and the pattern estimator's ~2x cap and
 *     remaining budget — compares against the EFFECTIVE limit.
 * The two are zero together (a configured 0 is unlimited for both), so
 * "is a limit armed" gates read either; they explicitly read the
 * configured one. The load chunk run's wall-clock budget is
 * clamp(configured/10000, 50, 500) ms; every other invocation's is
 * clamp(configured/100000, 5, 50) ms; the batch deadline is the frame
 * shape anchored at batch start. */

/* Bytes of allocation growth (or freed block size) that make the allocator
 * check the wall-clock deadline. Small allocations rely on the work charge
 * and the count hook instead; the clock read would dominate their cost. */
#define _LUAQ_DEADLINE_CHECK_BYTES (64u * 1024u)

/* FIX3b clock-read throttle for the heavy-C wrapper checkpoint. The count
 * hook meets the clock only every mSCRIPT_LUA_HOOK_INTERVAL (10k)
 * instructions and the allocator only on >= 64 KiB operations, but
 * _luaQuotaTimeTrip used to read it at EVERY wrapper entry and exit —
 * two reads per call. In the socket E2E's byte-wise verify loop
 * (data:byte(i) twice per byte over 64 KiB: 131072 wrapper calls, 262144
 * clock reads per frame) that platform cost dominated the frame: the
 * loop charges only ~0.7M instructions, far inside the default 5M
 * budget, yet the frame measured 52-55 ms against the 50 ms deadline
 * (32 ms with the quota disabled — i.e. ~20 ms of pure clock reads, the
 * wasm clock_gettime crossing into JS/performance.now; single-read
 * loops measured 35 ms armed vs 16 ms off). Between two real reads the
 * checkpoint therefore only counts: it reads the clock once >= 256
 * calls have accumulated since the last real read OR >= 4096 charged
 * units have advanced since it — a heavy pre-charged call crosses the
 * instruction arm in its own post-check. Residual overshoot between
 * two real reads: at most 255 light wrapper calls or < 4096 charged
 * units past an already-tripped deadline before the next read catches
 * it; the hook and allocator checkpoints are unchanged, and the
 * counters are pre-armed at every external invocation entry so the
 * first checkpoint of each invocation always reads. No budget number
 * changes — this throttles only the frequency of this one checkpoint's
 * clock read. */
#define _LUAQ_TIME_TRIP_CALLS 256u
#define _LUAQ_TIME_TRIP_INSTR 4096u

/* One byte of charged C work == 1/16 "instruction". The divisor trades
 * accuracy for overhead: at 16 bytes per unit, memset/memcpy-style C work is
 * charged within a small constant factor of what the same data movement would
 * cost as VM instructions. */
#define _LUAQ_WORK_CHARGE_DIVISOR 16u

/* Wall-clock budget derived from the instruction limit, in milliseconds:
 * clamp(limit/100000, 5, 50) — 200k -> 5 ms (floor), 5M -> 50 ms (ceiling).
 * A limit of 0 (unlimited) disables the deadline entirely. */
static uint64_t _luaQuotaDeadlineBudgetMs(uint64_t instructionLimit) {
	uint64_t ms = instructionLimit / 100000;
	if (ms < 5) {
		ms = 5;
	}
	if (ms > 50) {
		ms = 50;
	}
	return ms;
}

/* Load chunk-run budget (see the block comment in lua.h): the effective
 * instruction limit of a load chunk run is 10x the configured limit,
 * saturating — the configured limit can be up to INT_MAX through the
 * bridge while the engine counts in uint64_t, so the multiply must never
 * wrap. A configured limit of 0 stays 0 (unlimited, explicit). */
static uint64_t _luaQuotaLoadInstructionLimit(uint64_t instructionLimit) {
	if (!instructionLimit) {
		return 0;
	}
	return instructionLimit > UINT64_MAX / 10 ? UINT64_MAX : instructionLimit * 10;
}

/* Load chunk-run wall-clock budget, in milliseconds:
 * clamp(limit/10000, 50, 500) — 200k -> 50 ms (floor), 5M -> 500 ms
 * (ceiling for every configured limit >= 5M). Derived from the
 * CONFIGURED limit; 0 (unlimited) disables the load deadline entirely,
 * which the stats reporting handles by special-casing 0 (the clamp alone
 * would floor it to 50). */
static uint64_t _luaQuotaLoadDeadlineBudgetMs(uint64_t instructionLimit) {
	uint64_t ms = instructionLimit / 10000;
	if (ms < 50) {
		ms = 50;
	}
	if (ms > 500) {
		ms = 500;
	}
	return ms;
}

/* Monotonic clock in microseconds. Emscripten implements clock_gettime
 * (CLOCK_MONOTONIC is performance.now-backed); Windows uses QPC. */
static int64_t _luaQuotaNowUs(void) {
#ifdef _WIN32
	static LARGE_INTEGER frequency;
	LARGE_INTEGER counter;
	if (!frequency.QuadPart) {
		QueryPerformanceFrequency(&frequency);
	}
	QueryPerformanceCounter(&counter);
	return (int64_t) (counter.QuadPart * 1000000 / frequency.QuadPart);
#elif defined(CLOCK_MONOTONIC)
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (int64_t) ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
#else
	struct timeval tv;
	gettimeofday(&tv, NULL);
	return (int64_t) tv.tv_sec * 1000000 + tv.tv_usec;
#endif
}

/* Charge `charge` units of C work against the per-invocation and (when a
 * callback batch is open) the batch-aggregate budgets. Counters always
 * advance — with limit 0 they just count. Returns true while within budget;
 * false means the caller must trip (deny or raise MGS_QUOTA).
 *
 * The per-invocation check uses the EFFECTIVE limit (invocationLimit —
 * 10x the configured limit inside a load chunk run, the configured limit
 * otherwise; both are 0 exactly when the configured limit is 0, so the
 * unlimited gate below is safe); the batch-aggregate check keeps the
 * CONFIGURED limit — a load run with a batch open must not buy extra
 * aggregate headroom (see lua.h). */
static bool _luaQuotaCharge(struct mScriptEngineContextLua* luaContext, uint64_t charge) {
	luaContext->instructionCount += charge;
	if (luaContext->batchDepth > 0) {
		luaContext->aggregateInstructionCount += charge;
	}
	if (!luaContext->invocationLimit) {
		return true;
	}
	if (luaContext->instructionCount >= luaContext->invocationLimit) {
		return false;
	}
	if (luaContext->batchDepth > 0 && luaContext->aggregateInstructionCount >= luaContext->instructionLimit) {
		return false;
	}
	return true;
}

/* True when an armed wall-clock deadline (the current invocation's or the
 * open batch's) has passed. Never trips with limit 0 (no deadline is
 * armed). The gate reads the CONFIGURED limit: a deadline (frame-shape or
 * load-shape) is armed exactly when it is nonzero — the effective
 * invocationLimit is zero together with it, so this is an "armed" gate,
 * not a budget comparison. */
static bool _luaQuotaDeadlineTripped(struct mScriptEngineContextLua* luaContext) {
	if (!luaContext->instructionLimit) {
		return false;
	}
	int64_t now = 0;
	if (luaContext->deadlineUs) {
		now = _luaQuotaNowUs();
		if (now >= luaContext->deadlineUs) {
			return true;
		}
	}
	if (luaContext->batchDepth > 0 && luaContext->batchDeadlineUs) {
		if (!now) {
			now = _luaQuotaNowUs();
		}
		if (now >= luaContext->batchDeadlineUs) {
			return true;
		}
	}
	return false;
}

/* Raise the pinned quota error stored in the registry under `key` (see
 * _luaCreate). The pinned string object is fetched with a plain registry
 * lookup — no allocation — which matters because the allocator denies
 * growth after a trip, and Lua creates a fresh string for every push of a
 * >40-byte literal (long strings are not deduplicated). */
static int _luaQuotaRaise(lua_State* lua, const char* key) {
	lua_getfield(lua, LUA_REGISTRYINDEX, key);
	return lua_error(lua); /* the pinned string is the error object */
}

static void* _luaQuotaAlloc(void* ud, void* ptr, size_t osize, size_t nsize) {
	struct mScriptEngineContextLua* luaContext = ud;
	if (nsize == 0) {
		/* free(ptr) (ptr may be NULL, which is a no-op). osize is the real
		 * block size when ptr != NULL. */
		if (ptr) {
			if (luaContext->memoryUsed >= osize) {
				luaContext->memoryUsed -= osize;
			} else {
				luaContext->memoryUsed = 0; /* accounting bug guard; should not happen */
			}
			/* Frees are always allowed, but a big one is a checkpoint for the
			 * wall-clock deadline: a loop of allocate-heavy-C-then-free (the
			 * string.rep + collectgarbage probe) meets the clock here even
			 * though each individual allocation was within the charge budget. */
			if (luaContext->invokeDepth > 0 && osize >= _LUAQ_DEADLINE_CHECK_BYTES
			    && luaContext->instructionLimit && _luaQuotaDeadlineTripped(luaContext)) {
				luaContext->quotaExceeded = true; /* sticky; the free still completes */
			}
			free(ptr);
		}
		return NULL;
	}
	size_t growth; /* bytes the request adds, for the cap check */
	int64_t delta; /* signed change, for accounting */
	if (ptr) {
		/* realloc: osize is the real old block size */
		if (nsize > osize) {
			growth = nsize - osize;
			delta = (int64_t) growth;
		} else {
			growth = 0;
			delta = -(int64_t) (osize - nsize);
		}
	} else {
		/* new allocation: osize is a type tag, NOT a size */
		growth = nsize;
		delta = (int64_t) nsize;
	}
	if (luaContext->invokeDepth > 0 && growth > 0) {
		/* CPU work budget (only inside external invocations; host-side setup
		 * — openlibs, compile, coerce, close — is never charged or denied).
		 * Every allocation/growth is C work proportional to its bytes. */
		if (luaContext->quotaExceeded) {
			/* Sticky trip: deny further growth (frees and shrinks still pass)
			 * so heavy C cannot keep working after the quota fired. */
			return NULL;
		}
		uint64_t charge = ((uint64_t) growth + _LUAQ_WORK_CHARGE_DIVISOR - 1) / _LUAQ_WORK_CHARGE_DIVISOR;
		if (!_luaQuotaCharge(luaContext, charge)) {
			/* The charge exhausts the per-invocation or batch budget: deny the
			 * request. LUA_ERRMEM is Lua's only signal for a failed allocation;
			 * _luaRecordError re-labels it as a quota-instructions error. The
			 * old block stays valid (lua_Alloc contract). */
			luaContext->quotaExceeded = true;
			return NULL;
		}
		if (growth >= _LUAQ_DEADLINE_CHECK_BYTES && luaContext->instructionLimit
		    && _luaQuotaDeadlineTripped(luaContext)) {
			luaContext->quotaExceeded = true;
			return NULL;
		}
	}
	if (luaContext->memoryLimit) {
		/* Overflow-safe room computation: memoryUsed only ever grows through
		 * this path, so the invariant memoryUsed <= memoryLimit holds unless
		 * a limit was lowered below current usage, in which case room = 0
		 * and only shrinking is allowed. */
		size_t room = luaContext->memoryUsed <= luaContext->memoryLimit ?
			luaContext->memoryLimit - luaContext->memoryUsed : 0;
		if (growth > room) {
			++luaContext->memoryDenied;
			luaContext->memQuotaExceeded = true;
			/* Returning NULL denies the request; for a realloc the old block
			 * remains valid, which is the lua_Alloc contract. */
			return NULL;
		}
	}
	void* nptr = ptr ? realloc(ptr, nsize) : malloc(nsize);
	if (!nptr) {
		/* Real allocation failure (not a quota denial): old block untouched */
		return NULL;
	}
	if (delta >= 0) {
		luaContext->memoryUsed += (size_t) delta;
	} else if (luaContext->memoryUsed >= (size_t) -delta) {
		luaContext->memoryUsed -= (size_t) -delta;
	}
	if (luaContext->memoryUsed > luaContext->memoryPeak) {
		luaContext->memoryPeak = luaContext->memoryUsed;
	}
	return nptr;
}

static void _luaQuotaHook(lua_State* lua, lua_Debug* ar) {
	UNUSED(ar);
	/* The registry is shared by every thread of one lua_State, so hooks on
	 * coroutine threads find the engine context through the same key. */
	lua_pushliteral(lua, "mQCtx");
	lua_rawget(lua, LUA_REGISTRYINDEX);
	if (lua_type(lua, -1) != LUA_TLIGHTUSERDATA) {
		lua_pop(lua, 1);
		return; /* cannot happen (key is permanent); defensive */
	}
	struct mScriptEngineContextLua* luaContext = lua_touserdata(lua, -1);
	lua_pop(lua, 1);
	/* Host-side setup (openlibs, preludes, compilation) runs outside any
	 * external invocation: not counted, never trips. */
	if (luaContext->invokeDepth == 0) {
		return;
	}
	/* Approximation: the count hook fires every mSCRIPT_LUA_HOOK_INTERVAL VM
	 * instructions of the current thread. C functions are not counted here;
	 * the allocator/wrapper work charges cover those. Both the per-invocation
	 * and the open batch's aggregate counters advance. */
	luaContext->instructionCount += mSCRIPT_LUA_HOOK_INTERVAL;
	if (luaContext->batchDepth > 0) {
		luaContext->aggregateInstructionCount += mSCRIPT_LUA_HOOK_INTERVAL;
	}
	if (!luaContext->invocationLimit) {
		return; /* limit 0: count only (invocationLimit is 0 exactly when the configured limit is) */
	}
	if (luaContext->quotaExceeded) {
		/* A trip happened elsewhere (allocator/wrapper denial); propagate it
		 * into VM execution instead of letting the loop continue. */
		_luaQuotaRaise(lua, "mQMsgInstr");
		return;
	}
	if (luaContext->instructionCount >= luaContext->invocationLimit
	    || (luaContext->batchDepth > 0 && luaContext->aggregateInstructionCount >= luaContext->instructionLimit)) {
		luaContext->quotaExceeded = true;
		_luaQuotaRaise(lua, "mQMsgInstr");
		return;
	}
	if (_luaQuotaDeadlineTripped(luaContext)) {
		luaContext->quotaExceeded = true;
		_luaQuotaRaise(lua, "mQMsgTime");
	}
}

static void _luaQuotaHookThread(struct mScriptEngineContextLua* luaContext, lua_State* co) {
	UNUSED(luaContext);
	if (co) {
		/* The hook is installed unconditionally — including while the quota
		 * is disabled (limit 0, where it only counts) — so a SetQuota(0) ->
		 * create coroutine -> re-enable sequence cannot leave a thread
		 * running unhooked. Lua 5.4's lua_newthread already inherits hooks
		 * from the creating thread; setting it explicitly keeps the guarantee
		 * independent of inheritance details and keeps the interval in sync. */
		lua_sethook(co, _luaQuotaHook, LUA_MASKCOUNT, mSCRIPT_LUA_HOOK_INTERVAL);
	}
}

/* ---- Pattern-matching work estimator ----
 *
 * Lua's pattern matcher is backtracking C work that neither allocates
 * nor runs VM instructions, so neither the allocator charge nor the
 * count hook sees it (the re-review probe: string.find('^a*a*…*c$')
 * over 'aaa…ab' ran >15 s per call with the quota never firing, and a
 * plain-find loop over a 4 MiB subject ran 871 ms per frame). The
 * find/match/gmatch/gsub wrappers below parse the pattern into items
 * and estimate the worst-case number of match attempts BEFORE
 * delegating, so a catastrophic shape is rejected up front. The model
 * (documented in full in mgba-splitscreen/web/LUA_BRIDGE.md):
 *
 *   charge = base + term (+ analysis plen*128 + scanCharge, FIX6),
 *   base = n_eff/16 + plen/16 + 1
 *
 * where n_eff is the effective subject (from the init offset for
 * find/match, mirroring lstrlib's posrelatI; the whole subject for
 * gsub/gmatch), the analysis charge pays for the estimator's own CPU
 * and the scan charge (extraScans * nEff/2, pre-checked inside the
 * analyzer) for its subject scans. The term comes from a segment
 * analysis of the parsed
 * items: for every byte c the run of consecutive quantified items that
 * can all consume c is tracked, and every time such a run is CLOSED by
 * a failing suffix — a mandatory item or a '+' that cannot consume c
 * ('+' must consume one byte of its own class), a %b, a backreference,
 * a %f frontier (FIX5: the zero-width assertion fails at almost every
 * partition endpoint, exactly like a failing literal — the matcher
 * enumerates every split of the preceding quantified segment before
 * giving up; it was transparent before and ^a*a*%f[%z] over
 * 'a'*4000..'b' ran 155-194 ms per call at zero work-charge), the '$'
 * anchor, or the end-of-pattern flush when a mandatory item
 * still follows the run's last quantified item — the closing registers
 * one dangerous-segment INSTANCE: a snapshot of the run's intersection
 * bitmap and quantified-item count (the strongest count kept when
 * several bytes of the SAME segment close together — [ab]*[ab]*c is
 * one instance, not two). Closings do NOT deduplicate across events:
 * a repeated (a*a*c) registers one instance per repetition, because
 * each repetition's failing suffix enumerates its own partition tree —
 * k sequential segments with count E over runs of R attempt up to
 * ~binomial(R+E,E)^k splits (the FIX4 re-review probe:
 * ^(a*a*c)^5a*a*d over (a^12c)^5a^12b ran 544 ms per call at zero
 * charge because the old per-byte peak/dedup collapsed the six
 * identical sequential segments into one ~546-attempt term). The term
 * also carries the literal-scan shape of the pattern's gate item (see
 * below, FIX6/FIX8). FIX9: the two shapes COMPOSE as a product, not a
 * max — term = max(segmentTerm * W, F * W), where segmentTerm is the
 * dangerous-partitions term (instances or suffix candidates; the linear
 * R/16 candidate term is not multiplied) and W the expanded per-attempt
 * width: every partition attempt walks up to W item steps of suffix
 * before failing, so charging partitions alone let ^a*a*..a^500..b over
 * an 'a' run sized to fit the partition term burn partitions x suffix
 * steps (1025 ms/frame, 19.9 s at load; the frontier-closer variant
 * ^a*a*..a^500..%f[%z]b measured 568 ms — same product). No
 * suffix-position tracking: the full W multiplies even when the suffix
 * sits before the segment or behind a frontier that fails first —
 * conservative by design, one dimension, no new cap. FIX10: the
 * attempt width of that product is max(W, balanceScanWidth), where
 * balanceScanWidth (B) is subject-derived — the longest span a %b
 * matchbalance scan can walk in THIS subject (see
 * _luaQBalanceSeqWidth). W alone prices a %b item at its 4 pattern
 * bytes, but the scan walks the balanced CONTENT, which the balance
 * term cannot see (it only runs over open/close bytes): ^a*a*%b()z
 * over a^450 '(' c^400000 ')' charged partitions 101,926 x balance
 * runs 4 x W 9 = 3,669,336 (fits the frame budget) while the 451
 * splits that reach '(' each rescanned the 400,002-byte span —
 * 119 ms/frame, the count-3 segment 484 ms, a load-scaled shape
 * 823 ms, gmatch's first iteration 492 ms (all measured pre-FIX10 on
 * this machine). B = 400,002 there, so the product charges
 * 407,704 x 400,002 and the precharge rejects before delegating.
 * B is the exact maximum scan span, not nEff: a legitimate
 * ^a*a*%b() over a^10 '(' c^40 ')' plus 100,000 trailing bytes has
 * B = 42 and passes exactly (nEff - firstOpen would reject it), and
 * a gmatch over repeated small balanced blocks keeps B at the block
 * span. The literal term stays F * W, and a B/16 linear floor (one
 * scan, /16 like the other linear terms) applies after the
 * product/max, never multiplied by it. The gmatch per-iteration
 * term carries the same max(W, B) product factor, with its balance
 * floor max(Rb, B)/16 applied after the product. FIX11: FIX10
 * claimed the balance run term already prices the candidate-start
 * dimension, so F * B would double-count — false when no segment
 * exists and the open runs are broken by the gate byte: a%b()z over
 * ("a(" x1400) c^900000 (")" x1400) charged 1,947,910 total (the
 * run term sees 1400 isolated '(' runs and one 1400-long ')' run,
 * binomial(1402,2) = 982,101; the literal term F * W = 9,800; the
 * B/16 floor one scan) fitting both budgets, while each of the
 * 1400 candidate starts rescanned a ~904,199-byte span — 813 ms
 * per frame, 818 ms at load, 812 ms for a gmatch first iteration,
 * measured pre-FIX11 on this machine. Whenever every start is
 * tried (startsFactor: unanchored find/match/gsub, always gmatch)
 * and the pattern has a %b item a start can reach, a starts floor
 * F * B/16 now applies after the product/literal max (F the same
 * candidate-start count the literal term uses — gate-charset count,
 * or nEff when a blocker/no gate leaves every start a candidate;
 * /16 like the other linear scan terms, never multiplied by the
 * segment product): 1400 x 904,199/16 = 79,117,412 on the probe,
 * rejected in the precharge at both budgets. Anchored patterns try
 * one start and keep the B/16 floor only. Audits: gmatch carries
 * the floor in c1 (the first iteration of every invocation pays
 * it, and the starts a later iteration scans are a suffix of the
 * starts c1 already priced — iterator positions only advance, so
 * the per-iteration c2 keeps its one-scan max(Rb, B)/16 floor);
 * small balanced blocks keep B at the block span, so repeated
 * a(c^40)z / (c^40) blocks pay a floor proportional to the block,
 * not the subject (proof ac5/ac6); a capture-%b backreference
 * re-compares at most B further bytes per start, memcmp-cheap
 * against the matchbalance loop the /16 prices. FIX12: the FIX11
 * audit's last claim — sequential %b items' successful spans
 * within one attempt are disjoint and a failing scan ends the
 * attempt, so one B per start stands — is exactly backwards:
 * disjointness bounds the SUM of the spans by the subject, not
 * by the largest single span. "a" .. ("%b()a" x500) .. "z" over
 * ("a(c^1045)") x1000 charged 3,935,913 total (literal F * W =
 * 2,502,000; base/analysis/scan 1,433,913; the FIX11 floor
 * F * B/16 = 65,437 with B = 1047, one block) fitting the frame
 * budget, while every start traversed up to 500 sequential
 * blocks: 271 ms/frame and 267 ms for a gmatch first iteration
 * measured pre-FIX12 on this machine; a load-scaled shape
 * (128-byte blocks x8000, 1000 items) charged 41,744,569 fitting
 * the load budget and burned 734 ms at load. The per-attempt
 * balance width is therefore the sequential sum
 * S = min(nEff, sum over %b ITEMS of Bi), Bi the exact span of
 * that item's pair (occurrences count, distinct pairs still
 * scanned once each — no new subject scans): successful spans
 * are disjoint and a failing scan walks at most to the subject
 * end, so one attempt's %b scans total at most nEff, which is
 * what the min() prices; S >= B always, with equality for a
 * single %b item, so every FIX10/FIX11 charge is unchanged
 * there. S replaces B in every width dimension: the starts
 * floor is F * S/16 (probe: 1000 x 523,500/16 = 32,718,750,
 * total 34,152,663, rejected at frame budget; load shape
 * 8000 x 127,000/16 = 63,500,000, rejected at load), the
 * segment product's attempt width is wf = max(W, S) for both
 * firstTerm and the gmatch itTerm (every partition path walks
 * the sequential items, not one span), the anchored/bare
 * linear floor is S/16, and the gmatch per-iteration balance
 * floor is max(Rb, S)/16. A capture containing sequential %b
 * items re-compares at most its capture length per start,
 * whose invisible part is bounded by S the same way (W adds
 * the mandatory minimum), memcmp-cheap against the priced
 * scan. Conservative side, documented: S counts every %b item
 * in the pattern whether or not a given attempt reaches it
 * (no reachability tracking, like W), and Bi is the pair's
 * longest span in the subject, so items whose actual spans
 * are short still pay the pair maximum — repeated small
 * blocks keep Bi at the block span and pass exactly
 * (proof ad5, ac5/ac6). Audit
 * (capture-%b + backreference): a backreference to a capture
 * containing %b re-compares up to the capture length, whose
 * invisible part is bounded by B (W already adds the capture's
 * mandatory minimum, %b contributing 2), so scan + compare is at
 * most ~2B per reaching split against a charge of partitions x B
 * with partitions >= reaching splits — and scan/memcmp bytes run
 * far faster than the recursive item steps W is calibrated on; the
 * scaled fitting pin (proof ab4) and the backref containment
 * (ab6) pin both sides. FIX13: that audit priced ONE compare
 * per reaching split/start, but a REPEATED backreference
 * compares once per OCCURRENCE: "(a%b())" .. ("%1" x600) .. "z"
 * over ("a(c^664)") x1200 charged 4,614,725 total (literal
 * F * W = 3,609,600 with W = 1208 + 600 x 3, the capture's
 * mandatory minimum; base 50,101 + analysis 154,624 + scan
 * 800,400; the FIX12 floor F * S/16 = 49,950 at S = 666, one
 * span) fitting the frame budget, while every start captured
 * a 667-byte block and memcmp-compared it up to 600 times
 * against the following identical blocks: 155-184 ms/frame
 * (152.7 ms measured pre-FIX13 on this machine, probe before
 * the fix; gmatch first iteration the same, a sequential
 * k = 2 capture "(a%b()%b())" .. ("%1" x300) 96.1 ms at a
 * fitting 3,465,750, a load-scaled shape fitting the load
 * budget at 46,615,493 and burning 640 ms at load). W now
 * charges a backreference whose capture CONTAINS %b (directly,
 * nested, or through an inner backreference) at the capture's
 * subject-bounded length per occurrence instead of its
 * minimum: min(nEff, fixed parts + sum of Bi over the %b
 * items inside the capture) — the exact Bi of each item's
 * pair, occurrences summed, distinct pairs still scanned
 * once each (no new subject scans, scan charge unchanged;
 * the >8-pairs / alloc-failure fallback bound prices every
 * item, an uncomputed width falls back to nEff). Probe:
 * capture length 1 + 666 = 667, W = 1208 + 600 x 667 =
 * 401,408, literal 481,689,600, total 482,694,725, rejected
 * pre-delegation at both budgets. The min(nEff, ...) cap is
 * the capture-in-subject bound itself (a capture cannot be
 * longer than the subject), so a many-%b capture over a
 * small subject still passes (proof ae5); small repeated
 * blocks keep Bi at the block span, so the per-occurrence
 * charge stays proportional to the block, not the subject
 * (ae5). Captures without %b keep the FIX8/FIX9 bounded-max /
 * variable-minimum charge exactly, and patterns without a
 * backreference keep W = plenEff.
 *
 * The term from instances: one cached subject scan per DISTINCT
 * (bitmap, count) shape computes runSum — the sum over every subject
 * run R of binomial(R+E, E), E = the count + 1 when every start
 * position is tried (unanchored find/match/gsub, and always for
 * gmatch) and +1 again when a backreference multiplies the attempts —
 * and maxRun, the longest run of the bitmap. firstTerm = the largest
 * instance's runSum multiplied by binomial(maxRun+count, count) for
 * every OTHER instance (the gmatch per-iteration term multiplies that
 * factor over ALL instances — one start's backtracking). Why the
 * run-sum carries the starts/backref factors once and every further
 * sequential segment only its per-run partition count: summing
 * binomial(runRest+E, E) over the starts inside one run is exactly
 * that run's binomial(run+E+1, E+1) term of the run-sum (hockey
 * stick), so the starts/backref dimension is fully accounted in ONE
 * segment's run-sum, while each additional sequential segment
 * contributes its own per-run partition count — multiplying full
 * run-sums per instance would cube legitimate repeated-segment
 * patterns over many-run subjects (a date pattern over a large text).
 * A single-instance pattern keeps the run-sum term (xW since FIX9).
 * Calibrated against native Lua: anchored a*a*c over an 'a' run of
 * 4000 makes ~binomial(4002,2) = 8M attempts (~45 ms native); since
 * FIX9 the segment term carries the xW factor (x5 for a*a*c), so the
 * default 5M budget rejects R > ~1413 before delegating; the
 * reviewer's 12-star probe (R=48) is astronomically over. Runs without
 * a failing suffix are linear (R/16, tracked as per-byte peaks — also
 * the whole model when a pattern closes no dangerous segment; a
 * LEADING frontier keeps the word pattern %f[%a]%a+ linear: nothing
 * closes its trailing segment); EVERY pattern with a start factor is
 * additionally charged the literal-scan shape (FIX6: the old model
 * gated it on "no quantified items", which a can-empty quantifier
 * prefix escaped — "b*" .. a^5000 .. "b" over a^100000 closed only
 * its tiny b* segment (runSum 0 over an all-'a' subject) while every
 * start recursively compared ~5000 literal items, 2.85 s per frame /
 * 11.4 s at load): literalTerm = F * W where F = subject
 * bytes in the charset of the GATE item — the first MANDATORY CHAR
 * item (quant 0 or '+') after skipping leading captures, %f frontiers
 * and can-empty quantified CHAR items ('*', '-', '?'), which match
 * empty and so do not gate candidate starts; a leading blocker (%b,
 * backreference, '$') or no gate item at all means every start is a
 * candidate and F = nEff. W (FIX8/FIX9) = plenEff + the bounded
 * (maximum) length of every backreference item's capture — or, since
 * FIX9, its mandatory MINIMUM length when the capture is variable
 * (FIX13: a variable capture containing %b charges its
 * subject-bounded length min(nEff, fixed + sum of Bi inside the
 * capture) per backreference occurrence instead of the minimum —
 * see above)
 * (a quantified item inside it): (b*..a^295..)%1x147b over a^80000
 * added 0 for the variable capture and F*plen = 47.52M fit the load
 * budget while every %1 compared the mandatory 295 bytes (1128 ms at
 * load); W = 594 + 147*295 = 43,959 now rejects it in the precharge —
 * saturating (a
 * backreference memcmp-compares its whole capture at every start, so
 * the pattern bytes understate the per-attempt compare width: the
 * re-review probe "("..a^295..")"..("%1"):rep(147).."b" over a^80000
 * has plen 592 — F*592 fits the 50M load budget — but measured
 * 1124 ms at load; W = 592 + 147*295 = 43,957 charges F*W = 3.5e9
 * and the precharge rejects; see _luaQExpandedWidth). FIX6 charged
 * this term at /4, which
 * contained the probe above (125M) but not a shape SCALED TO THE
 * BUDGET: F*plen just under 4x the budget charges just under the
 * budget and then burns F*plen recursive item steps — measured
 * 120-177 ms per frame and 1469 ms at load in the FIX7 re-review
 * (deadlines 50/500 ms). FIX7 therefore charges /1: the recursive
 * matcher does ~1 item step per charged unit (5e8 steps = 2.85 s,
 * ~175M steps/s), so a full 5M frame budget buys ~5M steps (~28 ms)
 * and a full 50M load budget ~285 ms — inside both deadlines; /2
 * would still buy ~10M steps (~57 ms) per frame, past the deadline.
 * The probe shape now charges 500.3M. Plain find keeps F * #needle/16
 * (lmemfind; the same honest full-width conservative worst case —
 * FIX5 removed the old min(plen,64), which a 10001-byte needle over a
 * homogeneous subject escaped at 344-372 ms per call); %b items get
 * their own term
 * because an unanchored %b() over '((((…' is O(n^2), multiplying into
 * firstTerm like another segment, and since FIX10 their content span
 * B widens the segment product to max(W, B) (above). Estimator cost
 * stays bounded: at
 * most _LUAQ_CAND_MAX distinct dangerous shapes are ever scanned (a
 * 9th distinct shape saturates — conservative, like the candidate
 * overflow) and repeated identical instances hit the shape cache, so
 * no per-instance rescans; the instance list itself is capped at
 * _LUAQ_INST_MAX and saturates beyond; every subject scan the
 * analysis runs is charged (FIX6: extraScans * nEff/2 for the scans
 * beyond the one the base nEff/16 charge covers, PRE-CHECKED so a
 * budget that cannot pay for the scans runs none at all), the
 * effective subject is capped at _LUAQ_PATTERN_SUBJECT_MAX (FIX6: 1
 * MiB — over the cap the call is rejected before any analysis), the
 * bitmap AND is 64-bit-word-wise with a superset skip (FIX6: repeated
 * complement-set/class items whose intersection equals the item do
 * no AND work), and %class bitsets are cached per parse (FIX6: at
 * most 11 class letters computed per parse, memcpy after). Segment
 * runs are tracked per
 * byte (not just the single best) so a dangerous run on ANY byte is
 * caught.
 *
 * The estimate is a conservative upper bound: some legitimate calls
 * whose actual match would be fast are rejected (an unanchored
 * quantifier pattern over a long homogeneous run with a failing
 * suffix; since FIX6 also a long needle-shaped pattern behind a
 * can-empty prefix, a gmatch whose first iteration of a frame pays
 * the full scan estimate, or a pattern call over a >1 MiB subject;
 * since FIX10 also a segment pattern whose %b span B is large even
 * when few partitions actually reach the %b item, or with more
 * than 8 distinct %b pairs, whose B falls back to nEff-firstOpen).
 * Plain find (plain=true), anchored patterns and short runs
 * are the cheap paths. Analysis only runs while a limit is armed
 * (limit 0 keeps unlimited mode unlimited); while armed, patterns
 * longer than _LUAQ_PATTERN_MAX bytes are rejected outright instead of
 * analyzed (documented cap: parsing and the segment scan are O(plen)
 * each and a runaway pattern must not buy unbounded wrapper CPU — the
 * entry deadline checkpoint bounds the rest), and subjects over
 * _LUAQ_PATTERN_SUBJECT_MAX are rejected the same way.
 */

/* Longest pattern analyzed before delegating (see the block comment). */
#define _LUAQ_PATTERN_MAX 16384u

/* FIX6: longest EFFECTIVE SUBJECT a pattern call (find/match/gsub, gmatch
 * creation, a lazy gmatch iteration) may analyze while a limit is armed.
 * Over the cap the call is rejected with the quota work error BEFORE any
 * analysis or subject scan — a documented Family Mode cap exactly like the
 * 16384-byte pattern cap: the estimator's subject scans (per-shape run
 * sums, candidate runs, %b runs, the literal gate count) are each O(nEff),
 * at most ~18 of them run per analysis, and an 8-shape pattern over an
 * unanchored z^8M subject must not buy 246 ms of estimator scans per call.
 * Plain find is EXEMPT (lmemfind plus the F*plen/16 charge — the 4 MiB
 * plain-find fidelity probe keeps passing); an init offset that brings the
 * effective subject under the cap passes. Limit 0 / host paths never check
 * the cap (unlimited stays unlimited). */
#define _LUAQ_PATTERN_SUBJECT_MAX (1024u * 1024u)

/* Analysis charge per pattern byte (FIX5; FIX6 raised 64 to 128 — the
 * charset-shape re-review: the 16384-byte patterns built of a repeated
 * complement-set item (rep("[^a]*",3276).."[^a]") and of a repeated
 * %class item measured the ESTIMATOR at 67 / 60 ms per call while
 * plen*64 charged 1,048,576 — the 32-byte AND per byte per item (and
 * the 256-iteration ctype class build per %class item) outrun the charge
 * even after the FIX5 generation tracking; the AND is 64-bit-word-wise with
 * a superset skip and the class bitsets are cached per parse now, and the
 * charge that pays for them is plen*128). The estimator's own CPU — parse
 * (O(plen)) plus the segment scan (O(items x 256)) plus the subject scans
 * (charged separately, see the scan charge) — is proportional to the
 * pattern length, so every analysis path charges plen*128 units for the
 * estimator itself: a normal 30-byte pattern pays 3840 (noise), a pattern
 * at the 16384-byte cap pays 2,097,152 (~42% of the default frame budget —
 * a loop of such finds is cut at ~2 per frame). The charge is checked
 * BEFORE the analysis runs, so a budget that cannot pay for the estimator
 * never burns its CPU; plain find never analyzes and pays no analysis
 * charge (its subject candidate scan is covered by base nEff/16). */
#define _LUAQ_ANALYSIS_CHARGE_PER_BYTE 128u

/* Saturation marker for estimates: far above any limit this fork can
 * arm, small enough that additions cannot overflow uint64_t. Charges
 * are additionally capped at ~2x the limit in _luaQuotaPrecharge. */
#define _LUAQ_TERM_SAT (UINT64_MAX / 4)

/* plenEff * _LUAQ_ANALYSIS_CHARGE_PER_BYTE (see the constant's comment
 * above), saturating defensively — the callers already reject patterns
 * over _LUAQ_PATTERN_MAX, so the multiply cannot overflow in practice;
 * a saturated value just trips. */
static uint64_t _luaQAnalysisCharge(size_t plenEff) {
	if ((uint64_t) plenEff > _LUAQ_TERM_SAT / _LUAQ_ANALYSIS_CHARGE_PER_BYTE) {
		return _LUAQ_TERM_SAT;
	}
	return (uint64_t) plenEff * _LUAQ_ANALYSIS_CHARGE_PER_BYTE;
}

/* Distinct segment-intersection candidates evaluated — also the cap of
 * the dangerous-shape cache and of one closing event's snapshot list
 * (more distinct shapes than this means a contrived pattern: the
 * saturated term — conservative, and it bounds the estimator's subject
 * scans). */
#define _LUAQ_CAND_MAX 8

/* Dangerous-segment instances registered by one analysis (see the
 * block comment). A pattern longer than _LUAQ_PATTERN_MAX bytes has at
 * most _LUAQ_PATTERN_MAX items, so a genuine pattern cannot approach
 * this; beyond the cap the term saturates (conservative, like the
 * candidate overflow). */
#define _LUAQ_INST_MAX 1024

/* FIX10: distinct %b (open, close) pairs whose exact balance-scan
 * width is computed (one charged subject scan per pair). More
 * distinct pairs than this is a contrived pattern: the width falls
 * back to the conservative nEff - firstOpenPos bound in one scan
 * (see _luaQBalanceSeqWidth) instead of saturating, so a legitimate
 * many-pair pattern over a small subject still passes. */
#define _LUAQ_BAL_PAIRS_MAX 8

/* FIX8: open-capture frame bound for the expanded-width walk. 64
 * frames live on the C stack (the wasm stack is 1 MiB and the
 * analyzer already uses ~32 KiB of it — 64 frames add ~1 KiB). Lua
 * itself errors with "too many captures" past 32 total captures
 * (LUA_MAXCAPTURES in lstrlib), so no legitimate pattern is affected:
 * a deeper stack is a malformed/abusive pattern. Beyond the bound the
 * walk returns a saturated W (_LUAQ_TERM_SAT), and the saturated
 * width makes the precharge reject with the QUOTA error before any
 * delegation runs — stock's own "too many captures" error does NOT
 * surface on that path. */
#define _LUAQ_CAP_FRAMES_MAX 64

/* Conversion specifiers of Lua's string.format (lstrlib's switch); a
 * parsed width/precision only counts toward the charge when the spec
 * ends in one of these. */
static const char _luaQFormatConvs[] = "cdiouxXeEfFgGaAqs";

enum {
	_LUAQ_IT_CHAR = 0,   /* single-char matcher (literal, '.', %class, [set]) with optional quantifier */
	_LUAQ_IT_BALANCED,   /* %bxy: mandatory, blocks every run */
	_LUAQ_IT_FRONTIER,   /* %f[set]: mandatory, blocks every run (FIX5: a failing zero-width suffix, not transparent) */
	_LUAQ_IT_BACKREF,    /* %1-%9: mandatory, blocks every run */
	_LUAQ_IT_CAP_OPEN,   /* '(' / '()': transparent */
	_LUAQ_IT_CAP_CLOSE,  /* ')': transparent */
	_LUAQ_IT_ANCHOR_END  /* '$' as the last byte: mandatory */
};

struct _luaQItem {
	uint8_t kind;    /* _LUAQ_IT_* */
	uint8_t quant;   /* 0 (mandatory), '*', '+', '-', '?' */
	uint8_t bits[32]; /* 256-bit charset (kind CHAR: the bytes it consumes) */
	uint8_t aux;     /* FIX8: _LUAQ_IT_BACKREF — the digit '1'..'9' (its
	                 * capture number); _LUAQ_IT_CAP_OPEN — 1 for the '()'
	                 * position capture (which consumes a capture number
	                 * but is not a valid backref target); FIX10:
	                 * _LUAQ_IT_BALANCED — the %b open byte; 0 otherwise */
	uint8_t aux2;    /* FIX10: _LUAQ_IT_BALANCED — the %b close byte;
	                 * 0 otherwise */
};

/* FIX6 per-parse cache of %class bitsets. _luaQAddClassBits used to loop
 * 256 ctype tests for EVERY %class item — a cap-length pattern of
 * repeated %class items parses thousands of them and the class builds
 * alone (hundreds of thousands of ctype calls) measured ~half of the
 * 60 ms the estimator cost per call on that shape. The cache computes each
 * of the 11 lower-case class letters at most once per parse (memcpy after,
 * the upper-case letter is the 32-byte complement) and lives on the
 * analyzer's stack, threaded through _luaQParsePattern/_luaQParseSet: no
 * global state, so locale and thread behavior are unchanged. */
struct _luaQClassCache {
	bool have[11];       /* classBits[i] computed in this parse */
	uint8_t classBits[11][32];
};

/* Index of a LOWER-CASE class letter in the cache (a c d g l p s u w x z;
 * the lstrlib class set), or -1 when `lower` is not a class letter. */
static int _luaQClassIndex(int lower) {
	switch (lower) {
	case 'a': return 0;
	case 'c': return 1;
	case 'd': return 2;
	case 'g': return 3;
	case 'l': return 4;
	case 'p': return 5;
	case 's': return 6;
	case 'u': return 7;
	case 'w': return 8;
	case 'x': return 9;
	case 'z': return 10;
	default: return -1;
	}
}

/* Set the charset bits of the %x class letter `cls` (lstrlib
 * match_class semantics) into `bits`, through the per-parse cache (see
 * struct _luaQClassCache). Returns false when `cls` is not a class letter —
 * the escape is then a literal byte, like lstrlib's default `cl == c`. */
static bool _luaQAddClassBits(uint8_t* bits, int cls, struct _luaQClassCache* cache) {
	int lower = tolower(cls);
	int idx = _luaQClassIndex(lower);
	bool upper;
	if (idx < 0) {
		return false;
	}
	upper = isupper(cls) != 0;
	if (!cache->have[idx]) {
		int c;
		memset(cache->classBits[idx], 0, 32);
		for (c = 0; c < 256; ++c) {
			bool m;
			switch (lower) {
			case 'a': m = isalpha(c) != 0; break;
			case 'c': m = iscntrl(c) != 0; break;
			case 'd': m = isdigit(c) != 0; break;
			case 'g': m = isgraph(c) != 0; break;
			case 'l': m = islower(c) != 0; break;
			case 'p': m = ispunct(c) != 0; break;
			case 's': m = isspace(c) != 0; break;
			case 'u': m = isupper(c) != 0; break;
			case 'w': m = isalnum(c) != 0; break;
			case 'x': m = isxdigit(c) != 0; break;
			default: m = (c == 0); break; /* 'z' (deprecated): the NUL byte */
			}
			if (m) {
				cache->classBits[idx][c >> 3] |= (uint8_t) (1u << (c & 7));
			}
		}
		cache->have[idx] = true;
	}
	{
		/* OR into `bits`, never assign: _luaQParseSet accumulates set
		 * elements into the same bitmap ([a%d] must keep both), exactly
		 * like the pre-cache loop did. The upper-case class is the
		 * complement of the cached lower-case bitset. */
		int w;
		for (w = 0; w < 32; ++w) {
			bits[w] |= upper ? (uint8_t) ~cache->classBits[idx][w]
			                 : cache->classBits[idx][w];
		}
	}
	return true;
}

/* Parse the [...] set starting at p[*pos] (the '[' is at *pos) into
 * `bits` and advance *pos past the ']'. Mirrors lstrlib's
 * classend/matchbracketclass: optional '^' complement; ']' as the
 * first body byte is a literal; a range is two raw literal bytes
 * around '-' (never after a %class, never chained, never with ']' as
 * its end — exactly lstrlib's (*(p+1)=='-') && (p+2 < ec) check); %classes
 * and %escapes inside. Returns false on a malformed (unterminated)
 * set — callers stop parsing but keep the items gathered so far, so
 * the delegation still produces the original's own error. */
static bool _luaQParseSet(const char* p, size_t plen, size_t* pos, uint8_t* bits, struct _luaQClassCache* cache) {
	size_t j = *pos + 1; /* first body byte */
	size_t scan = j;
	size_t setEnd;
	bool negate = false;
	unsigned c;
	memset(bits, 0, 32);
	if (j < plen && p[j] == '^') {
		negate = true;
		++j;
		++scan;
	}
	/* Find the closing ']' first (classend): at least one element is
	 * consumed before ']' can close, and %x pairs are stepped over. */
	do {
		if (scan >= plen) {
			return false;
		}
		if (p[scan] == '%' && scan + 1 < plen) {
			scan += 2;
		} else {
			++scan;
		}
	} while (scan < plen && p[scan] != ']');
	if (scan >= plen) {
		return false;
	}
	setEnd = scan;
	/* Elements (matchbracketclass). A '%' inside the body always has
	 * its escape byte inside too (the scan above stepped over pairs),
	 * and a range end is a raw byte (never unescaped), like lstrlib. */
	while (j < setEnd) {
		if (p[j] == '%') {
			unsigned char e = (unsigned char) p[j + 1];
			if (!_luaQAddClassBits(bits, e, cache)) {
				bits[e >> 3] |= (uint8_t) (1u << (e & 7));
			}
			j += 2;
		} else if (j + 1 < setEnd && p[j + 1] == '-' && j + 2 < setEnd) {
			unsigned lo = (unsigned char) p[j];
			unsigned hi = (unsigned char) p[j + 2];
			for (c = lo; c <= hi; ++c) {
				bits[c >> 3] |= (uint8_t) (1u << (c & 7));
			}
			j += 3;
		} else {
			unsigned char e = (unsigned char) p[j];
			bits[e >> 3] |= (uint8_t) (1u << (e & 7));
			++j;
		}
	}
	if (negate) {
		for (c = 0; c < 32; ++c) {
			bits[c] = (uint8_t) ~bits[c];
		}
	}
	*pos = setEnd + 1;
	return true;
}

/* Parse the pattern into `items` (capacity plen; every item consumes at
 * least one pattern byte). Tolerant of malformed patterns: parsing
 * stops at the first malformed construct and the items so far are kept
 * (see _luaQParseSet) — the caller delegates and the original raises
 * its own malformed-pattern error. `anchor` consumes a leading '^'
 * (find/match/gsub strip it like lstrlib; gmatch passes false so '^'
 * parses as the literal item it is there). `balanceBits` accumulates
 * every %b open/close byte. `cache` is the per-parse class-bitset cache
 * (FIX6 — initialized here, used by every %class in the pattern). Returns
 * the item count. */
static size_t _luaQParsePattern(const char* p, size_t plen, bool anchor, struct _luaQItem* items, bool* hasBackref, uint8_t* balanceBits, struct _luaQClassCache* cache) {
	size_t i = 0;
	size_t n = 0;
	memset(balanceBits, 0, 32);
	memset(cache, 0, sizeof(*cache));
	*hasBackref = false;
	if (anchor && plen > 0 && p[0] == '^') {
		i = 1;
	}
	while (i < plen) {
		struct _luaQItem item;
		bool isChar = false; /* a single-char matcher: may carry a quantifier */
		unsigned char c = (unsigned char) p[i];
		memset(&item, 0, sizeof(item));
		if (c == '(') {
			item.kind = _LUAQ_IT_CAP_OPEN;
			/* FIX8: '()' is a position capture — it consumes a capture
			 * number (numbering is by opening order) but is not a valid
			 * backref target; aux records the shape for the width walk. */
			item.aux = (i + 1 < plen && p[i + 1] == ')') ? 1 : 0; /* '()' position capture */
			i += item.aux ? 2 : 1;
		} else if (c == ')') {
			item.kind = _LUAQ_IT_CAP_CLOSE;
			++i;
		} else if (c == '$' && i + 1 == plen) {
			item.kind = _LUAQ_IT_ANCHOR_END; /* only the last byte anchors (lstrlib) */
			++i;
		} else if (c == '%') {
			if (i + 1 >= plen) {
				break; /* malformed: ends with '%' */
			}
			unsigned char esc = (unsigned char) p[i + 1];
			if (esc == 'b') {
				if (i + 3 >= plen) {
					break; /* malformed: %b without two bytes */
				}
				item.kind = _LUAQ_IT_BALANCED;
				item.aux = (unsigned char) p[i + 2]; /* FIX10: open byte */
				item.aux2 = (unsigned char) p[i + 3]; /* FIX10: close byte */
				balanceBits[(unsigned char) p[i + 2] >> 3] |= (uint8_t) (1u << ((unsigned char) p[i + 2] & 7));
				balanceBits[(unsigned char) p[i + 3] >> 3] |= (uint8_t) (1u << ((unsigned char) p[i + 3] & 7));
				i += 4;
			} else if (esc == 'f') {
				if (i + 2 >= plen || p[i + 2] != '[') {
					break; /* malformed: %f without a set */
				}
				size_t pos = i + 2;
				if (!_luaQParseSet(p, plen, &pos, item.bits, cache)) {
					break;
				}
				item.kind = _LUAQ_IT_FRONTIER;
				i = pos;
			} else if (esc >= '1' && esc <= '9') {
				item.kind = _LUAQ_IT_BACKREF;
				item.aux = esc; /* FIX8: the digit, for the width walk */
				*hasBackref = true;
				i += 2;
			} else {
				/* %class or %escaped literal: a single-char matcher */
				item.kind = _LUAQ_IT_CHAR;
				if (!_luaQAddClassBits(item.bits, esc, cache)) {
					item.bits[esc >> 3] |= (uint8_t) (1u << (esc & 7));
				}
				i += 2;
				isChar = true;
			}
		} else if (c == '[') {
			size_t pos = i;
			if (!_luaQParseSet(p, plen, &pos, item.bits, cache)) {
				break;
			}
			item.kind = _LUAQ_IT_CHAR;
			i = pos;
			isChar = true;
		} else {
			/* literal byte, '.', or a quantifier byte with nothing to
			 * quantify — itself a literal, which a following quantifier
			 * may then quantify (lstrlib's default case) */
			item.kind = _LUAQ_IT_CHAR;
			if (c == '.') {
				memset(item.bits, 0xFF, 32);
			} else {
				item.bits[c >> 3] |= (uint8_t) (1u << (c & 7));
			}
			++i;
			isChar = true;
		}
		if (isChar && i < plen) {
			unsigned char q = (unsigned char) p[i];
			if (q == '*' || q == '+' || q == '-' || q == '?') {
				item.quant = q;
				++i;
			}
		}
		items[n++] = item;
	}
	return n;
}

/* Saturating add for the FIX8 width walk: nested capture expansion can
 * double per level, so every length addition saturates at
 * _LUAQ_TERM_SAT instead of overflowing uint64_t. */
static void _luaQAddSat(uint64_t* acc, uint64_t v) {
	if (*acc > _LUAQ_TERM_SAT - v) {
		*acc = _LUAQ_TERM_SAT;
	} else {
		*acc += v;
	}
}

/* FIX10: one distinct %b (open, close) pair of a parsed pattern.
 * FIX12: `count` is how many %b ITEMS of the pattern use this pair
 * (occurrences, not just distinct pairs — the sequential width
 * sums Bi per item) and `width` the pair's exact Bi, filled in by
 * _luaQBalanceSeqWidth. FIX13: defined before the expanded-width
 * walk, which prices a %b-containing capture from the same Bi. */
struct _luaQBalPair {
	uint8_t open;
	uint8_t close;
	uint32_t count;
	uint64_t width;
};

/* FIX13: the Bi one %b item (open, close) is priced at in a
 * capture's subject-bounded length: the pair's exact width when
 * the balance scan computed it, the conservative fallback bound
 * (more than _LUAQ_BAL_PAIRS_MAX pairs / alloc failure — the
 * pair may not even be stored), and nEff when no width was
 * computed at all (saturated / scan-tripped branches, whose
 * terms already dominate; a capture cannot exceed the subject,
 * so nEff is always a sound bound). */
static uint64_t _luaQBalItemWidth(const struct _luaQItem* it, const struct _luaQBalPair* pairs, size_t npairs, uint64_t fallbackWidth, size_t nEff) {
	size_t k;
	for (k = 0; k < npairs; ++k) {
		if (pairs[k].open == it->aux && pairs[k].close == it->aux2) {
			return pairs[k].width ? pairs[k].width : (uint64_t) nEff;
		}
	}
	return fallbackWidth ? fallbackWidth : (uint64_t) nEff;
}

/* FIX8/FIX9: one open-capture frame of the expanded-width walk.
 * `lenMax` is the capture's bounded (maximum) content length so far
 * (valid only while not variable), `lenMin` its mandatory (minimum)
 * content length — always tracked, since FIX9 charges a variable
 * capture's backreferences at the minimum — both saturating.
 * FIX13: `lenBal` is the capture's subject-bounded content length
 * so far (fixed/bounded parts at their maximum, each %b item at
 * its pair's Bi, a quantified CHAR at its minimum — the run
 * partitions price the rest — saturating, capped at nEff when
 * charged) and `hasBal` marks a capture containing %b directly,
 * nested, or through an inner backreference; a backreference to
 * a hasBal capture charges min(nEff, lenBal) per occurrence
 * instead of the minimum. `variable` marks unbounded content (a
 * quantified item, %b, or a backreference to an unbounded/invalid
 * target), and `slot` is the
 * backref-record slot: 0 = none (a capture number > 9, which no %1-%9
 * can reference), else the 1-based capture number clamped to 1..9. A
 * '()' position capture never gets a frame at all (it pushes none —
 * see _luaQExpandedWidth — so it can never be recorded as a backref
 * target). */
struct _luaQCapFrame {
	uint64_t lenMax;
	uint64_t lenMin;
	uint64_t lenBal; /* FIX13: subject-bounded length (see above) */
	bool variable;
	bool hasBal;     /* FIX13: capture contains %b (see above) */
	uint8_t slot;
};

/* FIX8/FIX9: the EXPANDED per-attempt width the literal term charges
 * (and, since FIX9, the width factor of the dangerous-segment term).
 * The pattern bytes alone understate what one match attempt compares
 * when a backreference re-matches its capture — the matcher
 * memcmp-compares the whole captured text at every %k item, so one
 * attempt walks plenEff item bytes PLUS, per backreference item, the
 * bounded (maximum) length of its capture, or the mandatory (minimum)
 * length when the capture is variable (FIX9) — FIX13: or, when the
 * capture contains %b, its subject-bounded length (below):
 *
 *   W = plenEff + sum over every backreference item of (contains %b ?
 *       min(nEff, subject-bounded capture length)
 *       : bounded ? maximum : minimum) capture length, saturating
 *       at _LUAQ_TERM_SAT.
 *
 * (The FIX8 re-review probe: "("..a^295..")"..("%1"):rep(147).."b"
 * over a^80000 has plen 592 — F*592 = 47.4M fits the 50M load budget —
 * while the matcher memcmp-compares up to 295 bytes per %1 at every
 * start, 1124 ms at load; W = 592 + 147*295 = 43,957 charges F*W =
 * 3.5e9 and the precharge rejects before the matcher runs.)
 *
 * (The FIX9 re-review probe: "(b*"..a^295..")"..("%1"):rep(147).."b"
 * over a^80000 — the capture is VARIABLE (b*), so FIX8 added 0 and
 * F*plen = 47,520,000 fit the 50M load budget, while the capture's
 * mandatory a^295 content made every %1 compare 295 bytes at every
 * start, 1128 ms at load; the minimum length 295 charges
 * W = 594 + 147*295 = 43,959, F*W = 3,516,720,000.)
 *
 * (The FIX13 re-review probe: "(a%b())" .. ("%1" x600) .. "z" over
 * ("a(c^664)") x1200 — the capture is VARIABLE (%b), so FIX9 added
 * its minimum 3 per %1 and the total 4,614,725 fit the frame
 * budget, while every start captured a 667-byte block and compared
 * it up to 600 times, 152.7 ms/frame measured pre-FIX13; the
 * subject-bounded capture length 1 + Bi 666 = 667 charges
 * W = 1208 + 600*667 = 401,408, F*W = 481,689,600. One compare
 * per start was the FIX10-FIX12 audit's unit; a repeated
 * backreference compares per OCCURRENCE, so the charge is per
 * occurrence too. `pairs`/`npairs`/`fallbackWidth`/`nEff` carry
 * the Bi the balance scan already computed — no new subject
 * scans; see _luaQBalItemWidth for the fallback bounds.)
 *
 * The walk is O(items) and runs ONLY when the parse saw a
 * backreference (no-backref patterns keep W = plenEff exactly); it is
 * covered by the plen*128 analysis charge. Capture-length semantics
 * (captures numbered by opening order, Lua semantics; every frame
 * tracks a maximum, a mandatory minimum and — FIX13 — a
 * subject-bounded length lenBal with a hasBal flag, saturating):
 *  - CHAR quant 0: min+1, max+1, lenBal+1. '?': min+0, max+1,
 *    lenBal+1. '+': min+1, lenBal+1 and VARIABLE. '*', '-': min+0,
 *    lenBal+0 and VARIABLE (a quantified run's excess over its
 *    minimum is priced by the segment partitions, not lenBal).
 *  - %b: min+2 (open+close), lenBal+Bi (the exact span of its
 *    pair in this subject), hasBal and VARIABLE. Sequential %b
 *    items inside one capture sum their Bi (k = 2:
 *    "(a%b()%b())" lenBal = 1 + Bi1 + Bi2). %f frontier and '$':
 *    zero width.
 *  - '()' position capture: consumes a capture number, contributes 0,
 *    pushes NO frame (the parser consumed both parens, so no CAP_CLOSE
 *    item follows — a pushed frame would never pop and would
 *    desynchronize the stack), and is not a valid backref target
 *    (stock's match_capture never matches a position capture).
 *  - Backreference %k with capture k already CLOSED: adds to W
 *    capture k's subject-bounded length min(nEff, lenBal) when it
 *    contains %b (FIX13, per occurrence — never less than its
 *    minimum, Bi can be 1 when no open byte exists and the capture
 *    then never matches), else its maximum (bounded) or minimum
 *    (variable, FIX9); its minimum adds to the enclosing capture's
 *    minimum, its maximum to the enclosing maximum when bounded (a
 *    variable target marks the enclosing capture VARIABLE), and
 *    its lenBal/hasBal propagate to the enclosing capture (so
 *    "(a%b())(%1)%2" prices %2 at the same 667: capture2 contains
 *    %b through the inner backreference). Nested captures: on
 *    close the child's minimum and lenBal always add to the
 *    parent's, hasBal propagates, its maximum adds to the parent
 *    maximum when bounded, child VARIABLE => parent VARIABLE —
 *    ((a^25)%2) has capture1 length 50, capture2 length 25, and
 *    the inner %2 adds 25 to W; ((b*a^20)%2) has capture1 minimum
 *    40, capture2 minimum 20, and the inner %2 adds 20 to W;
 *    ((a%b()))%2 over a 667-byte block adds 667 per %2.
 *  - %k with capture k a position capture, unclosed or unknown: adds
 *    0 to W and marks the enclosing capture VARIABLE — invalid/
 *    unfinished backrefs error cheaply in stock Lua on first reach;
 *    the estimator delegates and fidelity keeps stock's own
 *    "invalid capture index %N" / "unfinished capture" error.
 *  - Only captures 1-9 can be backref targets (%1-%9), but outer
 *    frames still accumulate inner content; sequential captures each
 *    get their own number. All length additions saturate.
 * More than _LUAQ_CAP_FRAMES_MAX nested open captures saturates W
 * outright (see the constant's comment). */
static uint64_t _luaQExpandedWidth(const struct _luaQItem* items, size_t n, size_t plenEff, const struct _luaQBalPair* pairs, size_t npairs, uint64_t fallbackWidth, size_t nEff) {
	struct _luaQCapFrame frames[_LUAQ_CAP_FRAMES_MAX];
	uint64_t closedMax[9]; /* closed captures by 1-based number: bounded maximum */
	uint64_t closedMin[9]; /* mandatory minimum (FIX9: charged when variable) */
	uint64_t closedBal[9]; /* FIX13: subject-bounded length (charged when hasBal) */
	bool closedBounded[9];
	bool closedHasBal[9]; /* FIX13: capture contains %b */
	bool closedKnown[9]; /* capture number closed at all (position captures never) */
	size_t depth = 0;
	size_t opened = 0; /* capture numbers are assigned by opening order */
	uint64_t w = (uint64_t) plenEff;
	int i;
	memset(closedMax, 0, sizeof(closedMax));
	memset(closedMin, 0, sizeof(closedMin));
	memset(closedBal, 0, sizeof(closedBal));
	memset(closedBounded, 0, sizeof(closedBounded));
	memset(closedHasBal, 0, sizeof(closedHasBal));
	memset(closedKnown, 0, sizeof(closedKnown));
	for (i = 0; i < (int) n; ++i) {
		const struct _luaQItem* it = &items[i];
		switch (it->kind) {
		case _LUAQ_IT_CHAR:
			if (!depth) {
				break; /* top level: the item's bytes are already in plenEff */
			}
			if (it->quant == 0) {
				_luaQAddSat(&frames[depth - 1].lenMin, 1);
				_luaQAddSat(&frames[depth - 1].lenBal, 1);
				if (!frames[depth - 1].variable) {
					_luaQAddSat(&frames[depth - 1].lenMax, 1);
				}
			} else if (it->quant == '?') {
				/* can match empty: maximum (and lenBal) only */
				_luaQAddSat(&frames[depth - 1].lenBal, 1);
				if (!frames[depth - 1].variable) {
					_luaQAddSat(&frames[depth - 1].lenMax, 1);
				}
			} else if (it->quant == '+') {
				/* must consume one: minimum 1, unbounded above */
				_luaQAddSat(&frames[depth - 1].lenMin, 1);
				_luaQAddSat(&frames[depth - 1].lenBal, 1);
				frames[depth - 1].variable = true;
			} else {
				frames[depth - 1].variable = true; /* '*' / '-': unbounded */
			}
			break;
		case _LUAQ_IT_BALANCED:
			if (depth) {
				/* %bxy matches at least the open and close bytes;
				 * FIX13: its subject-bounded span is Bi, summed
				 * per %b item inside the capture */
				_luaQAddSat(&frames[depth - 1].lenMin, 2);
				_luaQAddSat(&frames[depth - 1].lenBal,
					_luaQBalItemWidth(it, pairs, npairs, fallbackWidth, nEff));
				frames[depth - 1].hasBal = true;
				frames[depth - 1].variable = true; /* unbounded above */
			}
			break;
		case _LUAQ_IT_FRONTIER:
		case _LUAQ_IT_ANCHOR_END:
			break; /* zero width */
		case _LUAQ_IT_BACKREF: {
			unsigned k = (unsigned) (it->aux - '1');
			if (k < 9 && closedKnown[k]) {
				/* FIX13: a capture containing %b charges its
				 * subject-bounded length min(nEff, lenBal) per
				 * backreference occurrence — the compare at
				 * every start is up to that wide, and a repeated
				 * backreference repeats the compare (the FIX9
				 * minimum, %b contributing 2, priced one compare
				 * per start however many %k items followed).
				 * Never less than the minimum. FIX9: any other
				 * variable capture charges its mandatory
				 * minimum — the compare at every start is at
				 * least that wide, whatever the quantified items
				 * inside it consumed */
				if (closedHasBal[k]) {
					uint64_t bal = closedBal[k] > closedMin[k] ? closedBal[k] : closedMin[k];
					_luaQAddSat(&w, bal > (uint64_t) nEff ? (uint64_t) nEff : bal);
				} else {
					_luaQAddSat(&w, closedBounded[k] ? closedMax[k] : closedMin[k]);
				}
				if (depth) {
					_luaQAddSat(&frames[depth - 1].lenMin, closedMin[k]);
					_luaQAddSat(&frames[depth - 1].lenBal, closedBal[k]);
					if (closedHasBal[k]) {
						frames[depth - 1].hasBal = true;
					}
					if (closedBounded[k]) {
						if (!frames[depth - 1].variable) {
							_luaQAddSat(&frames[depth - 1].lenMax, closedMax[k]);
						}
					} else {
						frames[depth - 1].variable = true;
					}
				}
			} else if (depth) {
				/* position / unclosed / unknown target: adds 0 and
				 * marks the enclosing capture VARIABLE (see the
				 * function comment) */
				frames[depth - 1].variable = true;
			}
			break;
		}
		case _LUAQ_IT_CAP_OPEN: {
			size_t number = ++opened;
			if (it->aux) {
				/* '()' position capture: the parser consumed BOTH
				 * parens, so no CAP_CLOSE item ever follows — it
				 * must push NO frame. A pushed frame here never
				 * pops and desynchronizes the stack: the next ')'
				 * would pop the position frame instead of the real
				 * enclosing capture, which then never closes, and
				 * every backreference to it would add 0 — the audit
				 * probe ((a^295)())%1x147b escaped exactly that way
				 * (plen 596, true W = 596 + 147*295 = 43,961,
				 * F*W = 3,516,880,000, but the desynced walk kept
				 * W = plen and 80,000*596 fit the 50M load budget).
				 * It consumes a capture number (numbering is by
				 * opening order), contributes 0, and is never a
				 * valid backref target. */
				break;
			}
			if (depth >= _LUAQ_CAP_FRAMES_MAX) {
				return _LUAQ_TERM_SAT;
			}
			frames[depth].lenMax = 0;
			frames[depth].lenMin = 0;
			frames[depth].lenBal = 0;
			frames[depth].variable = false;
			frames[depth].hasBal = false;
			/* numbers > 9 cannot be referenced by %1-%9 */
			frames[depth].slot = (number <= 9) ? (uint8_t) number : 0;
			++depth;
			break;
		}
		case _LUAQ_IT_CAP_CLOSE:
			if (!depth) {
				break; /* unmatched ')': delegated stock error */
			}
			--depth;
			if (frames[depth].slot) {
				closedKnown[frames[depth].slot - 1] = true;
				closedBounded[frames[depth].slot - 1] = !frames[depth].variable;
				closedHasBal[frames[depth].slot - 1] = frames[depth].hasBal;
				closedMax[frames[depth].slot - 1] = frames[depth].lenMax;
				closedMin[frames[depth].slot - 1] = frames[depth].lenMin;
				closedBal[frames[depth].slot - 1] = frames[depth].lenBal;
			}
			if (depth) {
				/* nested captures: the child's minimum always adds
				 * to the parent minimum (FIX9 — ((b*a^295)) keeps
				 * minimum 295 for capture1); its maximum adds to
				 * the parent maximum when bounded, child VARIABLE
				 * => parent VARIABLE */
				_luaQAddSat(&frames[depth - 1].lenMin, frames[depth].lenMin);
				_luaQAddSat(&frames[depth - 1].lenBal, frames[depth].lenBal);
				if (frames[depth].hasBal) {
					frames[depth - 1].hasBal = true;
				}
				if (frames[depth].variable) {
					frames[depth - 1].variable = true;
				} else if (!frames[depth - 1].variable) {
					_luaQAddSat(&frames[depth - 1].lenMax, frames[depth].lenMax);
				}
			}
			break;
		default:
			break;
		}
	}
	return w;
}

/* C(n, k) saturated at _LUAQ_TERM_SAT. The loop keeps res an exact
 * binomial (C(n,k+1) = C(n,k)*(n-k)/(k+1) divides exactly), so bailing
 * early is sound: after the min-transform k <= n/2 the values only
 * grow, and a product that would overflow uint64_t is astronomically
 * above any limit this fork can arm anyway. */
static uint64_t _luaQBinomial(uint64_t n, uint64_t k) {
	uint64_t res = 1;
	uint64_t i;
	if (k > n) {
		return 0;
	}
	if (k > n - k) {
		k = n - k;
	}
	if (k > 64) {
		/* n and k both above 64: C(n, k) >= C(130, 65), far past saturation */
		return _LUAQ_TERM_SAT;
	}
	for (i = 0; i < k; ++i) {
		if (res > UINT64_MAX / (n - i)) {
			return _LUAQ_TERM_SAT; /* res*(n-i) would overflow uint64_t */
		}
		res = res * (n - i) / (i + 1);
		if (res > _LUAQ_TERM_SAT) {
			return _LUAQ_TERM_SAT;
		}
	}
	return res;
}

/* Longest run of subject bytes set in `bits`, stopping the whole scan
 * as soon as a run exceeds `limit` (the caller already knows such a run
 * puts the estimate past the budget). *over reports that early exit. */
static size_t _luaQLongestRun(const uint8_t* bits, const char* subject, size_t len, size_t limit, bool* over) {
	size_t best = 0;
	size_t run = 0;
	size_t i;
	*over = false;
	for (i = 0; i < len; ++i) {
		unsigned char c = (unsigned char) subject[i];
		if (bits[c >> 3] & (1u << (c & 7))) {
			++run;
			if (run > limit) {
				*over = true;
				return run;
			}
			if (run > best) {
				best = run;
			}
		} else {
			run = 0;
		}
	}
	return best;
}

/* Saturating multiply for combining segment terms (sequential dangerous
 * segments multiply each other's attempts, they do not add). */
static uint64_t _luaQMulSat(uint64_t a, uint64_t b) {
	if (a && b > _LUAQ_TERM_SAT / a) {
		return _LUAQ_TERM_SAT;
	}
	return a * b;
}

/* Sum of binomial(run+E, E) over every maximal subject run of bytes set
 * in `bits` (coordinator fix: the longest run alone underestimates a
 * subject made of many medium runs — every start inside every run
 * backtracks, e.g. '%d+x' over repeated digit runs). Stops once the sum
 * exceeds `remaining`; *maxRun reports the longest run seen (the gmatch
 * per-iteration term is priced from it). */
static uint64_t _luaQRunTermSum(const uint8_t* bits, const char* subject, size_t len, uint64_t e, uint64_t remaining, size_t* maxRun, bool* over) {
	uint64_t acc = 0;
	size_t run = 0;
	size_t i;
	*maxRun = 0;
	*over = false;
	for (i = 0; i <= len; ++i) {
		bool in = i < len && (bits[(unsigned char) subject[i] >> 3] & (1u << ((unsigned char) subject[i] & 7))) != 0;
		if (in) {
			++run;
			continue;
		}
		if (run) {
			uint64_t t;
			if (run > *maxRun) {
				*maxRun = run;
			}
			t = _luaQBinomial(run + e, e);
			if (t > remaining || acc > remaining - t) {
				*over = true;
				return _LUAQ_TERM_SAT;
			}
			acc += t;
			run = 0;
		}
	}
	return acc;
}

/* Count of subject bytes set in `bits`, stopping once past `limit`. */
static uint64_t _luaQCountInSet(const uint8_t* bits, const char* subject, size_t len, uint64_t limit, bool* over) {
	uint64_t count = 0;
	size_t i;
	*over = false;
	for (i = 0; i < len; ++i) {
		unsigned char c = (unsigned char) subject[i];
		if (bits[c >> 3] & (1u << (c & 7))) {
			++count;
			if (count > limit) {
				*over = true;
				return count;
			}
		}
	}
	return count;
}

/* FIX10/FIX12: sequential balance width
 * S = min(nEff, sum over %b ITEMS of Bi), Bi the longest span (in
 * subject bytes) a matchbalance scan for that item's (open, close)
 * pair can walk in this subject. FIX10 priced one span B = max Bi;
 * FIX12 sums per item occurrence, because sequential items walk
 * disjoint spans within one attempt — disjointness bounds their
 * total by nEff (the min), not by the largest single span (the
 * FIX11 audit error: "a" .. ("%b()a" x500) .. "z" over repeated
 * 1048-byte blocks charged one 1047-byte span per start while each
 * start walked up to 500 of them, 271 ms/frame at a fitting
 * charge). lstrlib's matchbalance starting at an open byte walks
 * until the balance returns to zero or the subject ends, so the
 * content between the delimiters — invisible to the balance run
 * term, which only sees open/close runs — is exactly Bi. Computed
 * exactly per DISTINCT pair, one subject scan per pair (charged in
 * the analyzer's scan pre-check; occurrences reuse the pair's Bi,
 * so FIX12 adds no subject scans):
 *  - open != close: a stack pass. A close matching the stack top
 *    gives that open's span (standard parenthesis matching with
 *    unmatched closes ignored is precisely matchbalance's stopping
 *    point for every open); opens left unmatched scan to the end of
 *    the subject, the earliest of them the longest. The stack is one
 *    heap array of nEff uint32_t positions reused across pairs
 *    (nEff is capped at 1 MiB while a limit is armed, so at most
 *    4 MiB; the analyzer already heap-allocates `items`).
 *  - open == close: matchbalance stops at the NEXT occurrence of
 *    the byte, so Bi is the largest gap between consecutive
 *    occurrences, or to the end after the last one.
 *  - more than _LUAQ_BAL_PAIRS_MAX distinct pairs, a subject too
 *    large for uint32_t positions, or a failed stack allocation:
 *    every item's Bi falls back to the conservative bound
 *    nEff - firstOpenPos in one scan (every scan starts at or after
 *    the first open byte and walks at most to the end), so
 *    S = min(nEff, totalItems * bound). Documented conservative
 *    worst case, like the other caps; it never saturates, so a
 *    many-pair pattern over a small subject still passes.
 *    FIX13: the bound is also stored in every stored pair's
 *    `width` and surfaced through *fallbackWidth (0 on the exact
 *    path), so the expanded-width walk prices a %b-containing
 *    capture's items at the same bound — including items whose
 *    pair was never stored past the cap.
 * No open byte in the subject: matchbalance fails on its first
 * byte check, Bi = 1 per item and S = min(nEff, totalItems). The
 * result is at least 1 and at most nEff (1 when nEff is 0), and
 * S >= B with equality for a single %b item. */
static uint64_t _luaQBalanceSeqWidth(const char* subject, size_t nEff, struct _luaQBalPair* pairs, size_t npairs, bool pairOverflow, uint32_t totalItems, const uint8_t* openBits, uint64_t* fallbackWidth) {
	uint64_t cap = nEff ? (uint64_t) nEff : 1;
	uint64_t seq = 0;
	uint32_t* stack = NULL;
	bool fallback = pairOverflow || nEff > UINT32_MAX;
	size_t k;
	*fallbackWidth = 0;
	if (!fallback) {
		bool needStack = false;
		for (k = 0; k < npairs; ++k) {
			if (pairs[k].open != pairs[k].close) {
				needStack = true;
				break;
			}
		}
		if (needStack && nEff) {
			stack = malloc(nEff * sizeof(*stack));
			if (!stack) {
				fallback = true; /* conservative fallback, same bound as pair overflow */
			}
		}
	}
	if (fallback) {
		uint64_t bound = 1;
		size_t i;
		for (i = 0; i < nEff; ++i) {
			unsigned char c = (unsigned char) subject[i];
			if (openBits[c >> 3] & (1u << (c & 7))) {
				bound = (uint64_t) (nEff - i);
				break;
			}
		}
		/* FIX13: every stored pair prices at the bound, and
		 * unstored pairs (past the cap) read it from
		 * *fallbackWidth in the expanded-width walk */
		*fallbackWidth = bound;
		for (k = 0; k < npairs; ++k) {
			pairs[k].width = bound;
		}
		/* S = min(cap, totalItems * bound), overflow-safe */
		if (totalItems && bound > cap / totalItems) {
			return cap;
		}
		seq = (uint64_t) totalItems * bound;
		return seq ? seq : 1;
	}
	for (k = 0; k < npairs; ++k) {
		uint64_t best = 0;
		size_t i;
		if (pairs[k].open == pairs[k].close) {
			size_t prev = 0;
			bool havePrev = false;
			for (i = 0; i < nEff; ++i) {
				if ((unsigned char) subject[i] == pairs[k].open) {
					if (havePrev && (uint64_t) (i - prev + 1) > best) {
						best = (uint64_t) (i - prev + 1);
					}
					prev = i;
					havePrev = true;
				}
			}
			if (havePrev && (uint64_t) (nEff - prev) > best) {
				best = (uint64_t) (nEff - prev);
			}
		} else {
			size_t depth = 0;
			for (i = 0; i < nEff; ++i) {
				unsigned char c = (unsigned char) subject[i];
				if (c == pairs[k].open) {
					stack[depth++] = (uint32_t) i;
				} else if (c == pairs[k].close && depth) {
					uint64_t span = (uint64_t) (i - stack[--depth] + 1);
					if (span > best) {
						best = span;
					}
				}
			}
			if (depth) {
				/* unmatched opens scan to the end; stack[0] is
				 * the earliest, hence the longest such scan */
				uint64_t span = (uint64_t) (nEff - stack[0]);
				if (span > best) {
					best = span;
				}
			}
		}
		pairs[k].width = best ? best : 1;
		/* seq += count * Bi, capped at cap (disjoint spans within
		 * one attempt total at most nEff) */
		if (seq < cap) {
			uint64_t room = cap - seq;
			if (pairs[k].count > room / pairs[k].width) {
				seq = cap;
			} else {
				seq += (uint64_t) pairs[k].count * pairs[k].width;
			}
		}
	}
	free(stack);
	return seq ? seq : 1;
}

/* One distinct dangerous-segment SHAPE (FIX4): a closing snapshot
 * (intersection bitmap, quantified-item count) plus the cached subject
 * scan results filled in after the segment scan — runSum (sum over
 * subject runs of binomial(run+E, E)) and maxRun. At most
 * _LUAQ_CAND_MAX distinct shapes are ever scanned, which bounds the
 * estimator's subject work; repeated identical instances reuse the
 * cached entry instead of rescanning. */
struct _luaQInstShape {
	uint8_t bits[32];
	uint16_t count;
	uint64_t runSum;
	size_t maxRun;
	bool over;
};

/* Per-closing-event snapshot list, deduplicated by bitmap (see
 * _luaQEventSnapAdd). */
struct _luaQEventSnap {
	uint8_t bits[32];
	uint16_t cnt;
};

/* Merge one closing snapshot (bits, cnt) into the current closing
 * event's list: a bitmap already present keeps only the strongest
 * count — one segment seen from several of its bytes is ONE instance
 * ([ab]*[ab]*c closes 'a' and 'b' with the same intersection; a
 * stronger count for the same bitmap dominates the weaker shape's
 * partitions, so dropping it stays conservative). More than
 * _LUAQ_CAND_MAX distinct bitmaps within ONE event necessarily means
 * more than _LUAQ_CAND_MAX distinct (bitmap, count) shapes — the same
 * contrived-pattern saturation — and returns false. */
static bool _luaQEventSnapAdd(struct _luaQEventSnap* snaps, size_t* nsp, const uint8_t* bits, uint16_t cnt) {
	size_t k;
	for (k = 0; k < *nsp; ++k) {
		if (memcmp(snaps[k].bits, bits, 32) == 0) {
			if (cnt > snaps[k].cnt) {
				snaps[k].cnt = cnt;
			}
			return true;
		}
	}
	if (*nsp >= _LUAQ_CAND_MAX) {
		return false;
	}
	memcpy(snaps[*nsp].bits, bits, 32);
	snaps[*nsp].cnt = cnt;
	++*nsp;
	return true;
}

/* Register one closing event's deduplicated snapshots as instances:
 * each (bitmap, count) is looked up in / added to the shape cache
 * (bounded by _LUAQ_CAND_MAX — the 9th distinct dangerous shape
 * saturates), and one instance (a shape index) is appended per
 * snapshot, with NO deduplication across closing events: a repeated
 * (a*a*c) registers one instance per repetition. Returns false when
 * the shape or instance cap is hit (the term saturates, conservative,
 * like the candidate overflow). */
static bool _luaQInstRegister(struct _luaQInstShape* shapes, size_t* nshapes, uint8_t* insts, size_t* ninst, const struct _luaQEventSnap* snaps, size_t nsp) {
	size_t k;
	size_t s;
	for (k = 0; k < nsp; ++k) {
		for (s = 0; s < *nshapes; ++s) {
			if (shapes[s].count == snaps[k].cnt && memcmp(shapes[s].bits, snaps[k].bits, 32) == 0) {
				break;
			}
		}
		if (s == *nshapes) {
			if (*nshapes >= _LUAQ_CAND_MAX) {
				return false;
			}
			shapes[*nshapes].count = snaps[k].cnt;
			memcpy(shapes[*nshapes].bits, snaps[k].bits, 32);
			++*nshapes;
		}
		if (*ninst >= _LUAQ_INST_MAX) {
			return false;
		}
		insts[(*ninst)++] = (uint8_t) s;
	}
	return true;
}

/* Full estimate for one pattern call: parse, segment analysis, subject
 * scans. `nEff` is the effective subject length; `startsFactor` is
 * true when every start position can be tried (unanchored
 * find/match/gsub, and always for gmatch); `anchor` strips a leading
 * '^' first (never for gmatch, where it is a literal item).
 *
 * Outputs (uncapped, saturated at _LUAQ_TERM_SAT):
 *  - *term: the backtracking term for this call (find/match/gsub, and
 *    the first gmatch iteration);
 *  - *iterTerm (optional; gmatch): the per-iteration term without the
 *    starts/backreference factors — binomial(R+count, count) for the
 *    failing-suffix candidates, R/16 otherwise, and max(Rb, S)/16
 *    for %b (FIX10: Rb the longest open/close run; FIX12: S =
 *    min(nEff, sum of Bi over %b items), the sequential balance
 *    width — B = max Bi before; the floor applies after the
 *    product); since FIX9 the dangerous-partitions shapes
 *    (instances, suffix candidates) carry the attempt-width
 *    factor, like *term — xW, widened since FIX10 to x max(W, B)
 *    and since FIX12 to x max(W, S);
 *  - *scanCharge (optional; FIX6): the estimator's own subject-scan
 *    cost — extraScans*nEff/2, the scans beyond the one the base
 *    nEff/16 charge already covers — surfaced separately because it is
 *    paid where the ANALYSIS runs (find/match/gsub fold it into their
 *    precharge, gmatch pays it at creation, the lazy path at its first
 *    armed iteration), never per iteration. Zero when no scans ran
 *    (saturated or pre-check-tripped branches).
 * Returns false only when the item array cannot be allocated: the
 * caller delegates uncharged (fail-open — the deadline still bounds
 * the delegated call and any loop driving it is hook-counted). */
static bool _luaQuotaAnalyzePattern(const char* subject, size_t nEff, const char* p, size_t plen, bool anchor, bool startsFactor, uint64_t remaining, uint64_t* term, uint64_t* iterTerm, uint64_t* scanCharge) {
	struct _luaQItem* items = NULL;
	struct _luaQClassCache classCache;
	size_t n = 0;
	bool hasBackref = false;
	uint8_t balanceBits[32];
	size_t plenEff = plen;
	const char* pEff = p;
	uint64_t firstTerm = 0;
	uint64_t itTerm = 0;
	/* Per-byte segment state: the current run (count), its intersection
	 * (inter), the run's best snapshot (peak/peakInter/peakLastQuant)
	 * and the current segment's last quantified item (segLastQuant —
	 * reset at every close, used by the end-of-pattern flush). FIX5
	 * bitmap-scan state: interGen[c] is bumped whenever inter[c] content
	 * changes (a count==1 restart memcpy, or an AND that actually
	 * changes a byte — an all-ones item is a no-op), peakInterGen[c] is
	 * the generation of the peakInter[c] snapshot, so beating the peak
	 * with an UNCHANGED intersection skips the 32-byte memcpy (repeated
	 * .* items used to memcpy every byte of peakInter on every item —
	 * most of the ~31 ms the 16384-byte cap pattern cost the estimator
	 * per call). One bump per (item, byte) at most, so a uint16_t
	 * generation cannot wrap (<= _LUAQ_PATTERN_MAX items).
	 * FIX4
	 * instance state: the shape cache, the instance list (shape
	 * indices) and the per-closing-event snapshot list are bounded
	 * stack arrays (~1.7 KiB together), so the only heap allocation
	 * remains `items`, freed at the single exit — nothing else needs
	 * freeing on any path. Per-byte state is ~32 KiB on the C stack;
	 * the wasm stack is 1 MiB. */
	uint16_t count[256];
	uint16_t peak[256];
	int peakLastQuant[256];
	int segLastQuant[256];
	uint8_t inter[256][32];
	uint8_t peakInter[256][32];
	uint16_t interGen[256];
	uint16_t peakInterGen[256];
	bool hasMandAfter[_LUAQ_PATTERN_MAX + 1];
	struct _luaQInstShape shapes[_LUAQ_CAND_MAX];
	uint8_t insts[_LUAQ_INST_MAX];
	struct _luaQEventSnap evSnaps[_LUAQ_CAND_MAX];
	size_t nshapes = 0;
	size_t ninst = 0;
	size_t nevSnap = 0;
	bool saturated = false;
	/* FIX6 pre-scan state: everything the scan-charge pre-check must
	 * know BEFORE any subject scan runs — the no-instance candidate
	 * list (gathered from the per-byte peaks, never touching the
	 * subject), whether %b items exist, and the literal gate item
	 * (below). candOverflow marks > _LUAQ_CAND_MAX distinct peak
	 * shapes on that path; scanTrip marks a scan charge the budget
	 * cannot pay (the terms saturate and NO subject scan runs at
	 * all); scanChargeVal is surfaced through *scanCharge. */
	bool candOverflow = false;
	bool suffixCand = false; /* FIX9: no-instance path took the suffix product */
	bool hasBalance = false;
	/* FIX10/FIX12 balance width state: the distinct %b pairs with
	 * their occurrence counts (known from the parse, before any
	 * subject scan, so the scan pre-check can count the width
	 * scans), the total %b item count (the pair-overflow fallback
	 * sums over items, not stored pairs), their open-byte set for
	 * the conservative fallback, the computed sequential width
	 * S = min(nEff, sum of Bi over items) itself and the gmatch
	 * per-iteration balance floor max(Rb, S)/16 (applied AFTER the
	 * partitions product, never multiplied by it). */
	struct _luaQBalPair balPairs[_LUAQ_BAL_PAIRS_MAX];
	size_t nBalPairs = 0;
	uint32_t balItemCount = 0;
	bool balPairOverflow = false;
	uint8_t balanceOpenBits[32];
	uint64_t balanceSeqWidth = 0;
	uint64_t balanceFallbackWidth = 0; /* FIX13: fallback Bi bound, 0 = exact */
	uint64_t balanceIterFloor = 0;
	bool scanTrip = false;
	uint64_t scanChargeVal = 0;
	size_t ncands = 0;
	size_t gateIdx = 0;
	struct {
		uint16_t cnt;
		int lastQuant;
		uint8_t bits[32];
	} cands[_LUAQ_CAND_MAX];
	int c;
	int i;

	if (anchor && plenEff > 0 && pEff[0] == '^') {
		++pEff;
		--plenEff;
	}
	if (plenEff > _LUAQ_PATTERN_MAX) {
		/* Callers reject this shape before analyzing; defensive here */
		*term = _LUAQ_TERM_SAT;
		if (iterTerm) {
			*iterTerm = _LUAQ_TERM_SAT;
		}
		if (scanCharge) {
			*scanCharge = 0;
		}
		return true;
	}
	if (plenEff) {
		items = malloc(plenEff * sizeof(*items));
		if (!items) {
			if (scanCharge) {
				*scanCharge = 0;
			}
			return false;
		}
		n = _luaQParsePattern(pEff, plenEff, false, items, &hasBackref, balanceBits, &classCache);
	} else {
		memset(balanceBits, 0, 32);
	}

	for (c = 0; c < 256; ++c) {
		count[c] = 0;
		peak[c] = 0;
		peakLastQuant[c] = -1;
		segLastQuant[c] = -1;
		interGen[c] = 0;
		peakInterGen[c] = 0;
	}
	/* hasMandAfter[j]: a mandatory item exists at an index > j (the
	 * failing-suffix test — computed before the segment scan because
	 * the end-of-pattern flush needs it while closing the surviving
	 * segments). FIX5: a %f frontier counts as mandatory — it is a
	 * failing zero-width suffix exactly like %b/backreference/'$', so
	 * the flush and the peak/linear suffix test below must see it. */
	{
		bool acc = false;
		for (i = (int) n - 1; i >= 0; --i) {
			const struct _luaQItem* it = &items[i];
			hasMandAfter[i] = acc;
			acc = acc
				|| (it->kind == _LUAQ_IT_CHAR && (it->quant == 0 || it->quant == '+'))
				|| it->kind == _LUAQ_IT_BALANCED
				|| it->kind == _LUAQ_IT_FRONTIER
				|| it->kind == _LUAQ_IT_BACKREF
				|| it->kind == _LUAQ_IT_ANCHOR_END;
		}
	}
	/* Segment scan. For each byte c, count[c] tracks the quantified
	 * items since the last reset that can all consume c; inter[c] is
	 * the AND of their charsets (only items that can consume c join —
	 * an 'a*b*a*' pattern must not intersect 'a*' with 'b*'). Resets:
	 * a mandatory item (or '+', which must consume a non-c byte)
	 * splits the runs of every byte it cannot consume; %b, backrefs,
	 * the '$' anchor and %f frontiers block everything (FIX5: %f fails
	 * at almost every partition endpoint, so a segment closed only by
	 * a frontier is dangerous exactly like one closed by a failing
	 * literal — a leading frontier like %f[%a]%a+ keeps its trailing
	 * segment linear because nothing ever closes it); captures are
	 * transparent.
	 *
	 * FIX5 bitmap-scan cost: the all-ones test is computed once per
	 * item, the 32-byte AND is skipped for all-ones items (a no-op for
	 * every byte), and the peakInter snapshot memcpy happens only when
	 * inter[c] changed since the last snapshot (generation counters —
	 * see the state block above). Same instances, peaks and terms for
	 * every pattern; the cap pattern rep(".*",8192) drops from ~31 ms
	 * to ~6.5 ms per call measured in proof w7 (parse plus the
	 * 8192x256 count/peak bookkeeping dominate what remains).
	 *
	 * FIX4: every reset of a byte with count[c] > 0 is a CLOSING EVENT
	 * — the segment was closed by a failing suffix — and contributes a
	 * snapshot to the event list (deduplicated by bitmap within the
	 * event, the strongest count kept). The event is registered as
	 * instances right after the closing item: one instance per
	 * snapshot, with NO dedup across events, so (a*a*c) repeated
	 * registers one instance per repetition. Once a cap saturates the
	 * term, registration stops (the resets keep the scan state
	 * consistent); the saturated term below dominates everything the
	 * scan could still add. */
	for (i = 0; i < (int) n; ++i) {
		const struct _luaQItem* it = &items[i];
		switch (it->kind) {
		case _LUAQ_IT_CHAR: {
			bool canEmpty = it->quant == '*' || it->quant == '-' || it->quant == '?';
			if (canEmpty || it->quant == '+') {
				/* FIX5: an all-ones charset ('.', [%z\1-\255], %A-style
				 * complements that cover everything) ANDs inter[c] to
				 * itself for every c — the AND loop is skipped entirely
				 * (computed once per item, not per byte). */
				bool allOnes = true;
				int w;
				for (w = 0; w < 32; ++w) {
					if (it->bits[w] != 0xFF) {
						allOnes = false;
						break;
					}
				}
				for (c = 0; c < 256; ++c) {
					if (it->bits[c >> 3] & (1u << (c & 7))) {
						++count[c];
						if (count[c] == 1) {
							memcpy(inter[c], it->bits, 32);
							++interGen[c];
						} else if (!allOnes) {
							/* FIX5: bump the generation only when a
							 * byte actually changes, so an unchanged
							 * intersection never forces a peak-snapshot
							 * memcpy below. FIX6: the AND runs on 64-bit
							 * words (memcpy loads/stores -- the arrays are
							 * byte-aligned, so a cast load would be
							 * non-portable) with a fused superset skip: a
							 * word whose current value has no bits outside
							 * the item is already the AND result and is
							 * left untouched, so repeated complement-set
							 * or class items whose intersection equals
							 * the item perform no AND work at all (the
							 * 32-byte AND per byte per item measured
							 * 67 / 60 ms per analysis on the 16384-byte
							 * charset cap patterns of the FIX6 re-review
							 * (one built of 3276 repeated complement-set
							 * items, one of thousands of repeated class
							 * items). Semantics identical to the old byte
							 * loop: nv != cur exactly when cur & ~item
							 * != 0. */
							bool changed = false;
							for (w = 0; w < 4; ++w) {
								uint64_t cur;
								uint64_t itemW;
								memcpy(&cur, inter[c] + (w << 3), 8);
								memcpy(&itemW, it->bits + (w << 3), 8);
								if (cur & ~itemW) {
									uint64_t nv = cur & itemW;
									memcpy(inter[c] + (w << 3), &nv, 8);
									changed = true;
								}
							}
							if (changed) {
								++interGen[c];
							}
						}
						segLastQuant[c] = i;
						if (count[c] > peak[c]) {
							peak[c] = count[c];
							peakLastQuant[c] = i;
							/* FIX5: snapshot only when inter[c] changed
							 * since the last snapshot (the generation
							 * stored with it) — repeated .* beating
							 * peak every item with an unchanged
							 * intersection no longer memcpys 32 bytes
							 * per byte per item. */
							if (interGen[c] != peakInterGen[c]) {
								memcpy(peakInter[c], inter[c], 32);
								peakInterGen[c] = interGen[c];
							}
						}
					} else if (it->quant == '+') {
						/* '+' must consume a non-c byte: closes c's
						 * segment (before joining the segment of the
						 * bytes it can consume) */
						if (!saturated && count[c] > 0
						    && !_luaQEventSnapAdd(evSnaps, &nevSnap, inter[c], count[c])) {
							saturated = true;
						}
						count[c] = 0;
						segLastQuant[c] = -1;
					}
					/* canEmpty items leave non-member runs intact
					 * (they can match empty) */
				}
			} else {
				/* mandatory single-char: closes every byte it cannot
				 * consume (the counts of its own bytes stay — the
				 * segment continues through it) */
				for (c = 0; c < 256; ++c) {
					if (!(it->bits[c >> 3] & (1u << (c & 7)))) {
						if (!saturated && count[c] > 0
						    && !_luaQEventSnapAdd(evSnaps, &nevSnap, inter[c], count[c])) {
							saturated = true;
						}
						count[c] = 0;
						segLastQuant[c] = -1;
					}
				}
			}
			break;
		}
		case _LUAQ_IT_BALANCED:
		case _LUAQ_IT_FRONTIER:
		case _LUAQ_IT_BACKREF:
		case _LUAQ_IT_ANCHOR_END:
			/* mandatory blockers: close every open segment. FIX5: %f
			 * joins this arm — the frontier is a zero-width assertion
			 * that FAILS at almost every partition endpoint, so the
			 * matcher enumerates every split of the preceding
			 * quantified segment before giving up, exactly like
			 * %b/backreference/'$'; keeping it transparent let
			 * ^a*a*%f[%z] over 'a'*4000..'b' run 155-194 ms per call
			 * uncharged. */
			for (c = 0; c < 256; ++c) {
				if (!saturated && count[c] > 0
				    && !_luaQEventSnapAdd(evSnaps, &nevSnap, inter[c], count[c])) {
					saturated = true;
				}
				count[c] = 0;
				segLastQuant[c] = -1;
			}
			break;
		default:
			/* captures are transparent */
			break;
		}
		if (!saturated && nevSnap) {
			if (!_luaQInstRegister(shapes, &nshapes, insts, &ninst, evSnaps, nevSnap)) {
				saturated = true;
			}
		}
		nevSnap = 0;
	}
	/* End-of-pattern flush: segments still open whose last quantified
	 * item has a mandatory item after it have the same failing-suffix
	 * shape — their closer can consume their bytes, so no mid-pattern
	 * reset ever closed them (e.g. '(a*)(b*)a': the final 'a' consumes
	 * 'a', yet the a* segment's partitions all end at it). Trailing
	 * segments with nothing mandatory after them stay linear. */
	for (c = 0; c < 256; ++c) {
		if (count[c] > 0 && segLastQuant[c] >= 0 && segLastQuant[c] < (int) n
		    && hasMandAfter[segLastQuant[c]]) {
			if (!saturated
			    && !_luaQEventSnapAdd(evSnaps, &nevSnap, inter[c], count[c])) {
				saturated = true;
			}
			count[c] = 0;
		}
	}
	if (!saturated && nevSnap) {
		if (!_luaQInstRegister(shapes, &nshapes, insts, &ninst, evSnaps, nevSnap)) {
			saturated = true;
		}
	}
	/* FIX6 pre-scan setup: the no-instance candidate list, the literal
	 * gate item and the %b presence are all known WITHOUT touching the
	 * subject, so the number of subject scans the term computation
	 * below would run (distinct-shape run-sum scans + candidate linear/
	 * suffix scans + the %b run scan + the literal gate count scan) is
	 * known up front. The scan charge — extraScans * nEff/2, the scans
	 * beyond the one the base nEff/16 charge already covers; measured
	 * 64M scan byte-checks = 246 ms, ~0.38 budget units per check at
	 * the 5M/50 ms default, so /2 is the conservative round number — is
	 * PRE-CHECKED against `remaining` before any of them runs: a budget
	 * that cannot pay for the estimator's own scans gets saturated
	 * terms and NO subject scan at all (a saturated registration branch
	 * runs no scans either; neither surfaces a scan charge). Otherwise
	 * the charge is surfaced through *scanCharge and paid by the caller
	 * where the analysis ran. */
	{
		for (c = 0; c < 256; ++c) {
			size_t pos;
			bool dup = false;
			if (!peak[c]) {
				continue;
			}
			for (pos = 0; pos < ncands; ++pos) {
				if (memcmp(cands[pos].bits, peakInter[c], 32) == 0) {
					/* Same intersection from another byte: keep the
					 * strongest shape (coordinator fix — keeping the
					 * first byte's count underestimates when a later
					 * byte's segment is longer, e.g. '[ab]*b[ab]*[ab]*c'
					 * peaks at 2 for 'a' but 3 for 'b'). */
					bool newSuffix = peakLastQuant[c] >= 0 && peakLastQuant[c] < (int) n && hasMandAfter[peakLastQuant[c]];
					bool oldSuffix = cands[pos].lastQuant >= 0 && cands[pos].lastQuant < (int) n && hasMandAfter[cands[pos].lastQuant];
					if (peak[c] > cands[pos].cnt || (peak[c] == cands[pos].cnt && newSuffix && !oldSuffix)) {
						cands[pos].cnt = peak[c];
						cands[pos].lastQuant = peakLastQuant[c];
					}
					dup = true;
					break;
				}
			}
			if (dup) {
				continue;
			}
			if (ncands < _LUAQ_CAND_MAX) {
				/* keep the list ordered by count (descending) so the
				 * highest-exponent shapes are always evaluated */
				pos = ncands;
				while (pos > 0 && cands[pos - 1].cnt < peak[c]) {
					cands[pos] = cands[pos - 1];
					--pos;
				}
				cands[pos].cnt = peak[c];
				cands[pos].lastQuant = peakLastQuant[c];
				memcpy(cands[pos].bits, peakInter[c], 32);
				++ncands;
			} else {
				candOverflow = true;
			}
		}
	}
	/* FIX6 literal gate: the first item that can gate candidate starts.
	 * Leading captures, %f frontiers and CAN-EMPTY quantified CHAR items
	 * ('*', '-', '?') are skipped — they can match empty, so they do
	 * not gate where a match may begin; this is exactly the escape of
	 * the FIX6 re-review (a long literal run behind a leading "b*"
	 * recursively compared ~5000 items at every start while the literal
	 * scan — then still gated on qmax==0 — never fired). The gate is
	 * the first MANDATORY CHAR item (quant 0 or '+'); hitting a blocker
	 * (%b, a backreference, the '$' anchor) or running out of items
	 * first leaves gateIdx == n: every start is a candidate (F = nEff,
	 * no scan). */
	gateIdx = n;
	{
		size_t fi = 0;
		while (fi < n) {
			const struct _luaQItem* git = &items[fi];
			if (git->kind == _LUAQ_IT_CAP_OPEN || git->kind == _LUAQ_IT_CAP_CLOSE
			    || git->kind == _LUAQ_IT_FRONTIER
			    || (git->kind == _LUAQ_IT_CHAR && (git->quant == '*' || git->quant == '-' || git->quant == '?'))) {
				++fi;
				continue;
			}
			if (git->kind == _LUAQ_IT_CHAR) {
				gateIdx = fi; /* quant 0 or '+': the first mandatory CHAR item */
			}
			break; /* the gate item, or a blocker: %b / backref / '$' */
		}
	}
	{
		int w;
		for (w = 0; w < 32; ++w) {
			if (balanceBits[w]) {
				hasBalance = true;
				break;
			}
		}
	}
	/* FIX10/FIX12: collect the distinct %b pairs, their occurrence
	 * counts, the total item count and the open-byte set from the
	 * parsed items (no subject access — the scan pre-check below
	 * counts one width scan per distinct pair, or one fallback
	 * scan past _LUAQ_BAL_PAIRS_MAX pairs; occurrences add no
	 * scans). */
	memset(balanceOpenBits, 0, 32);
	if (hasBalance) {
		size_t fi;
		for (fi = 0; fi < n; ++fi) {
			const struct _luaQItem* bit = &items[fi];
			size_t k;
			if (bit->kind != _LUAQ_IT_BALANCED) {
				continue;
			}
			balanceOpenBits[bit->aux >> 3] |= (uint8_t) (1u << (bit->aux & 7));
			++balItemCount;
			for (k = 0; k < nBalPairs; ++k) {
				if (balPairs[k].open == bit->aux && balPairs[k].close == bit->aux2) {
					break;
				}
			}
			if (k < nBalPairs) {
				++balPairs[k].count;
			} else if (nBalPairs < _LUAQ_BAL_PAIRS_MAX) {
				balPairs[nBalPairs].open = bit->aux;
				balPairs[nBalPairs].close = bit->aux2;
				balPairs[nBalPairs].count = 1;
				balPairs[nBalPairs].width = 0;
				++nBalPairs;
			} else {
				balPairOverflow = true;
			}
		}
	}
	if (!saturated) {
		size_t scans = 0;
		if (ninst > 0) {
			scans = nshapes; /* one cached run-sum scan per distinct shape */
		} else if (!candOverflow) {
			scans = ncands; /* one linear/suffix scan per candidate */
		}
		if (hasBalance) {
			/* the balance run scan, plus FIX10's width scans: one
			 * per distinct %b pair, or one conservative-fallback
			 * scan when the pair cap overflowed */
			scans += 1 + (balPairOverflow ? 1 : nBalPairs);
		}
		if (startsFactor && gateIdx < n) {
			++scans; /* the literal gate count scan */
		}
		if (scans) {
			/* one scan is already covered by the base nEff/16 charge */
			scanChargeVal = (uint64_t) (scans - 1) * (uint64_t) nEff / 2;
		}
		if (scanChargeVal > remaining) {
			/* the budget cannot pay for the estimator's own scans:
			 * saturate the terms, run NO subject scan at all and
			 * surface no scan charge (nothing ran) — the precharge
			 * trips on the saturated term */
			scanTrip = true;
			scanChargeVal = 0;
		}
	}

	/* Term computation (FIX4). With dangerous-segment instances
	 * registered, sequential dangerous segments multiply per INSTANCE:
	 * the largest instance's run-sum — which alone carries the starts/
	 * backreference factors and the sum over every subject run (see
	 * the block comment for why the factors apply once) — times
	 * binomial(maxRun+count, count) for every other instance; the
	 * gmatch per-iteration term applies the partition factor to every
	 * instance. Products saturate and stop early once past `remaining`
	 * (the precharge trips regardless of the exact value); a cap hit
	 * during registration (event, shape or instance) saturates. FIX6:
	 * a scan-charge pre-check trip saturates the same way, and the
	 * candidate overflow moved into the chain (the gathering ran
	 * above, before any scan). */
	if (saturated || scanTrip) {
		firstTerm = _LUAQ_TERM_SAT;
		itTerm = _LUAQ_TERM_SAT;
	} else if (ninst > 0) {
		size_t s;
		size_t maxi = 0;
		size_t t;
		for (s = 0; s < nshapes; ++s) {
			/* one cached scan per distinct shape: E = the count plus
			 * this call shape's starts/backref factors */
			uint64_t e = shapes[s].count + (startsFactor ? 1 : 0) + (hasBackref ? 1 : 0);
			shapes[s].runSum = _luaQRunTermSum(shapes[s].bits, subject, nEff, e, remaining, &shapes[s].maxRun, &shapes[s].over);
		}
		for (t = 1; t < ninst; ++t) {
			if (shapes[insts[t]].runSum > shapes[insts[maxi]].runSum) {
				maxi = t;
			}
		}
		firstTerm = shapes[insts[maxi]].runSum;
		if (!firstTerm) {
			firstTerm = 1; /* zero run-sums floor at 1, like the old product's t?1:1 */
		}
		for (t = 0; t < ninst && firstTerm <= remaining; ++t) {
			uint64_t f;
			if (t == maxi) {
				continue;
			}
			f = _luaQBinomial((uint64_t) shapes[insts[t]].maxRun + shapes[insts[t]].count, shapes[insts[t]].count);
			firstTerm = _luaQMulSat(firstTerm, f ? f : 1);
		}
		/* gmatch per-iteration: one start's backtracking — the
		 * partition factor of EVERY instance, no starts/backref
		 * factor */
		itTerm = 1;
		for (t = 0; t < ninst && itTerm <= remaining; ++t) {
			uint64_t f = _luaQBinomial((uint64_t) shapes[insts[t]].maxRun + shapes[insts[t]].count, shapes[insts[t]].count);
			itTerm = _luaQMulSat(itTerm, f ? f : 1);
		}
	} else if (candOverflow) {
		/* > _LUAQ_CAND_MAX distinct peak shapes: a contrived pattern —
		 * the saturated term, conservative, like the previous model's
		 * candidate overflow; the gathering above ran no subject scan
		 * for them. */
		firstTerm = _LUAQ_TERM_SAT;
		itTerm = _LUAQ_TERM_SAT;
	} else {
	/* Candidates (the no-instance path): bytes with a nonzero peak,
	 * deduplicated by their segment intersection (identical bitmaps
	 * share one subject scan), at most _LUAQ_CAND_MAX distinct shapes
	 * (a contrived pattern with more gets the saturated term —
	 * conservative). Reaching here means no dangerous segment was ever
	 * closed: every "suffix candidate" of the previous model would
	 * have registered an instance (a mid-pattern closing or the
	 * end-of-pattern flush is exactly that condition), so this block
	 * degenerates to the linear R/16 charges — the suffix/product
	 * branch is kept as the belt-and-braces mirror of the old
	 * semantics. */
	{
		size_t k;
		/* Sequential dangerous segments multiply each other's
		 * attempts ('a*a*cb*b*d' over a^n c b^n partitions both
		 * runs), so suffix-candidate terms combine as a product,
		 * not a max (coordinator fix). Linear candidates only
		 * matter when no suffix candidate exists. */
		uint64_t prodTerm = 1;
		uint64_t prodIter = 1;
		uint64_t linTerm = 0;
		uint64_t linIter = 0;
		for (k = 0; k < ncands; ++k) {
			bool suffix = cands[k].lastQuant >= 0 && cands[k].lastQuant < (int) n && hasMandAfter[cands[k].lastQuant];
			if (suffix) {
				suffixCand = true;
				/* catastrophic shape: partitions of every run among
				 * the E backtracking choices, summed over runs */
				uint64_t e = cands[k].cnt + (startsFactor ? 1 : 0) + (hasBackref ? 1 : 0);
				bool over;
				size_t maxRun = 0;
				uint64_t t = _luaQRunTermSum(cands[k].bits, subject, nEff, e, remaining, &maxRun, &over);
				prodTerm = over ? _LUAQ_TERM_SAT : _luaQMulSat(prodTerm, t ? t : 1);
				/* gmatch per-iteration: one start's backtracking
				 * (no starts/backref factor) */
				t = over ? _LUAQ_TERM_SAT : _luaQBinomial(maxRun + cands[k].cnt, cands[k].cnt);
				prodIter = _luaQMulSat(prodIter, t ? t : 1);
			} else {
				/* linear: one pass over the run (R/16). The limit is
				 * clamped to the subject length (a run cannot be
				 * longer, and size_t is 32-bit on wasm). */
				uint64_t linLimit = remaining > _LUAQ_TERM_SAT / 16 - 16 ? (uint64_t) nEff : remaining * 16 + 16;
				if (linLimit > (uint64_t) nEff) {
					linLimit = nEff;
				}
				bool over;
				size_t run = _luaQLongestRun(cands[k].bits, subject, nEff, (size_t) linLimit, &over);
				uint64_t t = over ? _LUAQ_TERM_SAT : (uint64_t) run / 16;
				if (t > linTerm) {
					linTerm = t;
				}
				if (t > linIter) {
					linIter = t;
				}
			}
		}
		firstTerm = suffixCand ? prodTerm : linTerm;
		itTerm = suffixCand ? prodIter : linIter;
	}
	}

	/* %b balanced items: an unanchored %b() over '((((…' is O(n^2) —
	 * every start rescans to the end of the subject. The presence check
	 * is hoisted above the term computation (the scan pre-check counts
	 * the balance scan); saturated / scan-tripped branches and the
	 * no-instance candidate-overflow branch (whose terms are already
	 * saturated) skip it — nothing a scan could still add is below any
	 * limit, and no scan charge was surfaced for a scan that does not
	 * run. With instances registered the gathering's overflow flag is
	 * irrelevant (the candidates path is not taken). */
	if (hasBalance && !saturated && !scanTrip && !(ninst == 0 && candOverflow)) {
		uint64_t eb = 1 + (startsFactor ? 1 : 0);
		bool over;
		size_t rb = 0;
		uint64_t t;
		/* FIX10/FIX12: S = min(nEff, sum of Bi over %b items), the
		 * sequential balance width (the content the balance run
		 * term cannot see; B = max Bi before FIX12). Computed even
		 * when the run term below overflows — the saturated term
		 * dominates either way, and the width scans were already
		 * counted and paid in the scan pre-check. */
		balanceSeqWidth = _luaQBalanceSeqWidth(subject, nEff, balPairs, nBalPairs, balPairOverflow, balItemCount, balanceOpenBits, &balanceFallbackWidth);
		t = _luaQRunTermSum(balanceBits, subject, nEff, eb, remaining, &rb, &over);
		if (over) {
			firstTerm = _LUAQ_TERM_SAT;
		} else if (firstTerm > 1) {
			/* a balance scan sequential with a dangerous segment
			 * multiplies its attempts, like another segment */
			firstTerm = _luaQMulSat(firstTerm, t ? t : 1);
		} else if (t > firstTerm) {
			firstTerm = t;
		}
		/* per-iteration: one start's balance scans are linear in
		 * the spans they walk — FIX10 priced that span as
		 * max(Rb, B)/16 (Rb, the longest open/close run, alone
		 * missed the content: a gmatch %b() over '(c^400000)'
		 * charged 0 per iteration); FIX12 prices the sequential
		 * sum max(Rb, S)/16, one iteration walking every %b item
		 * in sequence. Stored as a floor and applied AFTER the
		 * partitions product below: merging it into itTerm here
		 * would multiply a linear scan by the attempt width (a
		 * b*b*%b() gmatch whose segment run-sum is 0 would charge
		 * S/16 x S per iteration for one linear scan sequence). */
		balanceIterFloor = over ? _LUAQ_TERM_SAT
			: ((uint64_t) rb > balanceSeqWidth ? (uint64_t) rb : balanceSeqWidth) / 16;
	}

	/* FIX6: the literal-scan term now applies to EVERY pattern, not
	 * just quantifier-free ones (the old qmax==0 gate let a long
	 * literal run behind a can-empty quantifier escape the charge:
	 * "b*" .. rep("a",5000) .. "b" over rep("a",100000) closed only its
	 * tiny b* segment — runSum 0 over an all-'a' subject, a 3-unit
	 * term — while every start recursively compared ~5000 literal
	 * items: 2.85 s per frame, 11.4 s at load, measured). FIX6 charged
	 * F * plenEff/4 (125M for the probe shape — containing both
	 * budgets), but the FIX7 re-review scaled the shape TO the budget:
	 * F*plen just under 4x the budget charges just under the budget
	 * and burns F*plen recursive item steps, 120-177 ms per frame /
	 * 1469 ms at load against 50/500 ms deadlines. The divisor is
	 * therefore 1, not the plain-find 16 and not 2: the matcher does
	 * ~1 item step per charged unit (5e8 steps = 2.85 s in the probe,
	 * ~175M steps/s), so the most work a fitting charge can buy is
	 * ~5M steps (~28 ms) in a frame and ~50M (~285 ms) at load —
	 * inside both deadlines, which the proof's scaled scenario y
	 * pins (b?/b-/(b*) variants, frame and load, find/match/gsub).
	 * FIX8 charges the EXPANDED width W instead of plenEff: a
	 * backreference re-matches its whole capture at every start, so
	 * the pattern bytes understate the per-attempt compare width —
	 * the re-review probe "("..a^295..")"..("%1"):rep(147).."b" over
	 * a^80000 has plen 592 (F*plen = 47.4M fits the 50M load budget)
	 * while the matcher memcmp-compares up to 295 bytes per %1 at
	 * every start, 1124 ms at load; W = plenEff + 147*295 = 43,957
	 * charges F*W = 3.5e9 and the precharge rejects before the
	 * matcher runs (see _luaQExpandedWidth for the bounded capture
	 * length semantics; no-backref patterns keep W = plenEff
	 * exactly, so every FIX7 charge is unchanged).
	 * F = subject bytes in the GATE item's charset (the gate search
	 * above); with no gate item every start is a candidate and
	 * F = nEff with no scan. The candidate count stops at
	 * fcap = remaining/W + 1, so a non-overflowing f keeps f * W <=
	 * remaining + W — the charge saturates instead of overflowing
	 * (the same arithmetic guards the plain-find branch at /16;
	 * W >= 1 here because a gate item exists and W >= plenEff).
	 * Anchored patterns (startsFactor false) keep the W/16
	 * single-attempt floor and pay no scan charge.
	 * Conservative worst case: a long needle-shaped pattern that
	 * would actually match with a modest F can be rejected (the
	 * fidelity fixtures pin the passing side; see LUA_BRIDGE.md).
	 *
	 * FIX9: the dangerous-segment term is MULTIPLIED by W before the
	 * literal max — partitions x attempt width, not max(partitions,
	 * starts x width). Every partition of a dangerous segment walks
	 * up to W suffix item steps before failing: ^a*a*..a^500..b over
	 * an 'a' run sized so binomial(R+2,2) fits the budget (frame
	 * R=2000: 2,003,001 < 5M; load R=9000: 40,513,501 < 50M) burned
	 * partitions x ~500 steps — 1025 ms/frame, 19.9 s at load —
	 * while the anchored literal term was only the W/16 floor; the
	 * frontier-closer variant ^a*a*..a^500..%f[%z]b measured 568 ms
	 * (same product). The product charges 2,003,001 x 505 =
	 * 1,011,515,505 and 40,513,501 x 505 = 20,459,318,005. Only the
	 * dangerous-partitions shapes carry the factor (instances, or
	 * suffix candidates on the no-instance path; the linear R/16
	 * candidate term is not partitions and starts x width is the
	 * literal term's job; a %b term merged into an instance term
	 * rides the product, conservative). No suffix-position tracking:
	 * the full W multiplies even when the literal run precedes the
	 * segment or sits behind a frontier that fails before it is
	 * walked — one conservative dimension instead of another
	 * estimator axis. The calibrated shapes survive because the
	 * literal term dominates them (y1/y2: the b* instance runSum is
	 * 0 floored to 1, product = W; x3: segment 3 x W 1003 under the
	 * 31M literal c1) or the segment term is tiny (v6 date ~13500 x
	 * W 19, x7 anchored ^b*+a^5000 segment 2 x W 5003); small
	 * patterns pay W x more segment charge (a*a*c x5), documented
	 * conservative worst case. The gmatch per-iteration term carries
	 * the same factor.
	 *
	 * FIX10: the product's attempt width is max(W, B), B the
	 * subject-derived balance-scan width computed above (0 when the
	 * pattern has no %b, so every FIX9 charge is unchanged there).
	 * Every partition that reaches a %b item rescans up to B content
	 * bytes the balance run term cannot see (^a*a*%b()z over
	 * a^450 '(' c^400000 ')': old product 407,704 x 9 = 3,669,336
	 * fit the frame budget, 119 ms/frame measured; B = 400,002
	 * charges 407,704 x 400,002). The literal term below stays
	 * F * W — F counts candidate starts and the balance run term
	 * prices the start dimension, so F * B would double-count and
	 * reject legitimate unanchored %b; the segment partitions are
	 * the multiplier that re-walks the same span. A capture-%b
	 * backreference re-compares at most the capture length, whose
	 * invisible part is bounded by B (W adds its mandatory minimum),
	 * so scan + compare stays within ~2B per reaching split against
	 * partitions x B charged (partitions >= reaching splits; scan
	 * and memcmp bytes are far cheaper than the item steps W is
	 * calibrated on — proof ab4/ab6 pin the fitting and contained
	 * sides). After the product and the literal max, a B/16 linear
	 * floor prices one bare balance scan (anchored ^%b()z, a pure
	 * %b gmatch iteration) without multiplying it.
	 *
	 * FIX11: that B/16 floor prices ONE scan, but with no dangerous
	 * segment every candidate start can rescan the same span — the
	 * FIX10 claim that the balance run term prices the start dimension
	 * fails when the gate byte breaks the open runs: a%b()z over
	 * ("a(" x1400) c^900000 (")" x1400) charged 1,947,910 total
	 * (balance run term 986,301 — 1400 isolated '(' runs plus
	 * binomial(1402,2) for the ')' run; literal F * W = 9,800; B/16
	 * one scan; base/analysis/scan charge the rest), fitting the 5M
	 * frame and 50M load budgets, while the 1400 starts each rescanned
	 * a ~904,199-byte span: 813 ms/frame, 818 ms at load, 812 ms for
	 * a gmatch first iteration (measured pre-FIX11). So when
	 * startsFactor holds and a %b item is reachable from a candidate
	 * start, a starts floor F * B/16 applies after the product and
	 * the literal max — F exactly the literal term's candidate-start
	 * count (gate-charset count, capped the same way: an over-cap
	 * count already saturates the literal term, so the floor never
	 * needs the uncapped value; nEff when a blocker or no gate item
	 * leaves every start a candidate), /16 like the other linear
	 * scan terms, never multiplied by the segment product (the max
	 * composition undercounts segment+starts work by at most the
	 * /16-calibrated share). Probe: 1400 x 904,199/16 = 79,117,412,
	 * rejected pre-delegation at both budgets. Anchored patterns
	 * (startsFactor false) try one start and keep B/16 only; a gate
	 * byte absent from the subject gives F = 0 and no start reaches
	 * the %b item. Gmatch audit: the floor lands in firstTerm/c1,
	 * paid by the first iteration of every invocation; later
	 * iterations scan starts from an advanced iterator position — a
	 * suffix of the starts c1 priced, never a rescan of earlier
	 * starts — so itTerm/c2 keeps the one-scan max(Rb, B)/16 floor.
	 * Small-block fidelity: B is the exact block span, so repeated
	 * small blocks pay F * blockSpan/16 (proof ac5: 5000 x a(c^40)z
	 * gmatch and 5000 x (c^40) pure-%b gmatch exact in one frame),
 * and an anchored or single-start %b over one huge span still
	 * passes exactly (ac6). Capture-%b + backreference: the compare
	 * adds at most B memcmp bytes per start beyond the priced scan.
	 *
	 * FIX12: that last audit step was wrong for SEQUENTIAL %b items.
	 * Disjoint spans within an attempt sum to at most nEff, not to
	 * the largest single span B: "a" .. ("%b()a" x500) .. "z" over
	 * ("a(c^1045)") x1000 charged 3,935,913 (literal F * W =
	 * 2,502,000, FIX11 floor F * B/16 = 65,437 at B = 1047,
	 * base/analysis/scan the rest) fitting the frame budget while
	 * each of the 1000 starts walked up to 500 sequential blocks —
	 * 271 ms/frame, 267 ms gmatch first iteration, measured
	 * pre-FIX12; load-scaled (128-byte blocks x8000, 1000 items)
	 * 41,744,569 fitting the load budget, 734 ms at load. Every
	 * width dimension now uses the sequential width
	 * S = min(nEff, sum over %b items of Bi), Bi the exact span of
	 * the item's pair (occurrences summed, distinct pairs scanned
	 * once — no new scans, scan charge unchanged): the starts
	 * floor F * S/16 (probe 1000 x 523,500/16 = 32,718,750, total
	 * 34,152,663; load shape 8000 x 127,000/16 = 63,500,000), the
	 * segment product wf = max(W, S) in BOTH firstTerm and itTerm
	 * (every partition path walks the items in sequence, so the
	 * per-iteration term carries the same wf), the anchored/bare
	 * floor S/16 and the itTerm balance floor max(Rb, S)/16. The
	 * min(nEff, ...) cap is the disjointness bound itself: one
	 * attempt's successful spans are disjoint and a failing scan
	 * walks at most to the subject end, so no attempt — and no
	 * partition path — scans more than nEff %b bytes; an uncapped
	 * sum would reject legitimate many-item patterns over small
	 * subjects (proof ad5 pins that passing side). S >= B with
	 * equality for one %b item, so single-item charges are exactly
	 * FIX11's; patterns without %b keep S = 0 and every FIX9
	 * charge. Capture-%b + backreference, sequential form: the
	 * capture's invisible length is bounded by S the same way (W
	 * adds its mandatory minimum), so scan + compare stays within
	 * ~2S per reaching split/start against partitions x S or
	 * F * S/16 charged, memcmp-cheap. Conservative side: S counts
	 * every %b item whether or not an attempt reaches it and Bi is
	 * the pair's longest span, so short actual spans still pay the
	 * pair maximum — small repeated blocks keep Bi at the block
	 * span (ad5/ac5/ac6).
	 *
	 * FIX13: that capture audit priced ONE compare per reaching
	 * split/start. A REPEATED backreference to a %b-containing
	 * capture compares once per OCCURRENCE, and W added only the
	 * capture's mandatory minimum per occurrence (%b contributing
	 * 2): "(a%b())" .. ("%1" x600) .. "z" over ("a(c^664)") x1200
	 * charged 4,614,725 (literal F * W = 1200 x 3008 = 3,609,600,
	 * W = 1208 + 600 x 3; base 50,101 + analysis 154,624 + scan
	 * 800,400; starts floor F * S/16 = 49,950 at S = 666) fitting
	 * the frame budget while each start captured a 667-byte block
	 * and compared it up to 600 times — 152.7 ms/frame and the
	 * same for a gmatch first iteration, measured pre-FIX13 on
	 * this machine; sequential k = 2 "(a%b()%b())" .. ("%1" x300)
	 * 96.1 ms at a fitting 3,465,750; load-scaled ("a(c^220)")
	 * x4500 with ("%1" x2000) fitting load at 46,615,493 and
	 * burning 640 ms. W now charges each backreference to a
	 * capture containing %b (directly, nested, or through an
	 * inner backreference) at the capture's subject-bounded
	 * length min(nEff, fixed parts + sum of Bi over the %b items
	 * inside the capture) per occurrence, not the minimum —
	 * probe capture length 1 + 666 = 667, W = 1208 + 600 x 667 =
	 * 401,408, literal 481,689,600, total 482,694,725, rejected
	 * pre-delegation at both budgets; the sequential capture
	 * sums both spans (1 + 334 + 334 = 669, W = 201,312). Bi is
	 * the exact span the balance scan already computed per
	 * distinct pair (occurrences summed, no new subject scans,
	 * scan charge unchanged; >8 pairs / alloc failure price
	 * every item at the fallback bound, an uncomputed width at
	 * nEff). The min(nEff, ...) cap is the capture-in-subject
	 * bound, so a many-%b capture over a small subject still
	 * passes and small repeated blocks pay the block span per
	 * occurrence, not the subject (proof ae5); the anchored
	 * W/16 floor and the segment product wf = max(W, S) carry
	 * the same W, and gmatch pays it in c1/firstTerm like the
	 * literal term (later iterations consume subject per match,
	 * so their compares are bounded by the subject they walk).
	 * Captures without %b keep the FIX8/FIX9 charge exactly. */
	uint64_t width = (uint64_t) plenEff;
	if (hasBackref && n) {
		/* FIX13: balPairs/balanceFallbackWidth carry the Bi the
		 * balance block above computed (widths 0 when it did not
		 * run — saturated / scan-tripped / candidate-overflow,
		 * whose terms dominate; the walk then bounds a
		 * %b-containing capture by nEff) */
		width = _luaQExpandedWidth(items, n, plenEff, balPairs, nBalPairs, balanceFallbackWidth, nEff);
	}
	if (!saturated && !scanTrip && !(ninst == 0 && candOverflow)) {
		/* FIX11/FIX12: candidate starts for the starts x S floor
		 * below — the literal term's F (gate count, or nEff with no
		 * gate); 0 when anchored (one start, S/16 floor only) */
		uint64_t starts = 0;
		if (ninst > 0 || suffixCand) {
			/* FIX9 partitions x attempt width, FIX10 widened to
			 * max(W, B), FIX12 to max(W, S) with S the sequential
			 * balance width (see above); the gmatch per-iteration
			 * term carries the same wf factor */
			uint64_t wf = width > balanceSeqWidth ? width : balanceSeqWidth;
			if (!wf) {
				wf = 1;
			}
			firstTerm = _luaQMulSat(firstTerm, wf);
			itTerm = _luaQMulSat(itTerm, wf);
		}
		if (startsFactor) {
			if (gateIdx < n) {
				uint64_t fcap = remaining / width + 1;
				bool over;
				uint64_t f = _luaQCountInSet(items[gateIdx].bits, subject, nEff, fcap, &over);
				uint64_t t = over ? _LUAQ_TERM_SAT : f * width;
				starts = f; /* exact unless over (literal already saturated) */
				if (t > firstTerm) {
					firstTerm = t;
				}
			} else if (width) {
				/* blocker or all-can-empty prefix: every start is a
				 * candidate, no scan needed (saturation-guarded: the
				 * callers cap the subject, this is belt and braces) */
				uint64_t t = (uint64_t) nEff > _LUAQ_TERM_SAT / width ?
					_LUAQ_TERM_SAT : (uint64_t) nEff * width;
				starts = (uint64_t) nEff;
				if (t > firstTerm) {
					firstTerm = t;
				}
			}
		} else {
			uint64_t t = width / 16;
			if (t > firstTerm) {
				firstTerm = t;
			}
		}
		/* FIX10/FIX12 linear balance floors, applied after the
		 * product and the literal max so a bare sequential %b walk
		 * is priced (S/16, like the other linear terms; B/16
		 * before FIX12) but never multiplied by the attempt width
		 * it defines. balanceSeqWidth is 0 when the balance block
		 * did not run (no %b, saturated, scan-tripped, candidate
		 * overflow), so both floors are inert there. */
		if (balanceSeqWidth / 16 > firstTerm) {
			firstTerm = balanceSeqWidth / 16;
		}
		/* FIX11/FIX12 starts x sequential-balance floor: with no
		 * segment (or beside one), every candidate start can walk
		 * up to S content bytes through the sequential %b items —
		 * F * S/16 (F * B/16 before FIX12), /16 like the other
		 * linear scan terms, after the product/literal max and
		 * never multiplied by it. balanceSeqWidth is 0 without %b
		 * (or on the saturated branches), starts is 0 when
		 * anchored, so both keep their FIX10 charges exactly for
		 * single-%b patterns. Gmatch pays this in c1/firstTerm;
		 * itTerm/c2 keeps its one-sequence max(Rb, S)/16 floor
		 * plus the wf product factor (later iterations scan a
		 * suffix of the priced starts). */
		if (startsFactor && balanceSeqWidth) {
			uint64_t t = _luaQMulSat(starts, balanceSeqWidth) / 16;
			if (t > firstTerm) {
				firstTerm = t;
			}
		}
		if (balanceIterFloor > itTerm) {
			itTerm = balanceIterFloor;
		}
	}

	free(items);
	*term = firstTerm;
	if (iterTerm) {
		*iterTerm = itTerm;
	}
	if (scanCharge) {
		*scanCharge = scanChargeVal;
	}
	return true;
}

#define _LUAQ_ORIG_PCALL "mQuotaOrigPcall"
#define _LUAQ_ORIG_XPCALL "mQuotaOrigXpcall"
#define _LUAQ_ORIG_CO_CREATE "mQuotaOrigCoCreate"
#define _LUAQ_ORIG_CO_RESUME "mQuotaOrigCoResume"
#define _LUAQ_ORIG_COLLECTGARBAGE "mQuotaOrigCollectgarbage"
#define _LUAQ_ORIG_STRING_REP "mQuotaOrigStringRep"
#define _LUAQ_ORIG_TABLE_CONCAT "mQuotaOrigTableConcat"
#define _LUAQ_ORIG_STRING_FIND "mQuotaOrigStringFind"
#define _LUAQ_ORIG_STRING_MATCH "mQuotaOrigStringMatch"
#define _LUAQ_ORIG_STRING_GMATCH "mQuotaOrigStringGmatch"
#define _LUAQ_ORIG_STRING_GSUB "mQuotaOrigStringGsub"
#define _LUAQ_ORIG_STRING_FORMAT "mQuotaOrigStringFormat"
#define _LUAQ_ORIG_STRING_BYTE "mQuotaOrigStringByte"
#define _LUAQ_ORIG_STRING_PACK "mQuotaOrigStringPack"
#define _LUAQ_ORIG_STRING_UNPACK "mQuotaOrigStringUnpack"
#define _LUAQ_ORIG_STRING_PACKSIZE "mQuotaOrigStringPacksize"
#define _LUAQ_ORIG_TABLE_SORT "mQuotaOrigTableSort"
#define _LUAQ_ORIG_TABLE_MOVE "mQuotaOrigTableMove"
#define _LUAQ_ORIG_TABLE_INSERT "mQuotaOrigTableInsert"
#define _LUAQ_ORIG_TABLE_REMOVE "mQuotaOrigTableRemove"
#define _LUAQ_ORIG_TABLE_UNPACK "mQuotaOrigTableUnpack"
#define _LUAQ_ORIG_UTF8_LEN "mQuotaOrigUtf8Len"
#define _LUAQ_ORIG_UTF8_CODEPOINT "mQuotaOrigUtf8Codepoint"
#define _LUAQ_ORIG_UTF8_OFFSET "mQuotaOrigUtf8Offset"
#define _LUAQ_ORIG_TONUMBER "mQuotaOrigTonumber"
#define _LUAQ_ORIG_RAWEQUAL "mQuotaOrigRawequal"

/* Counts of the table-field wrappers installed by
 * _luaQuotaInstallWrappers (the string/table families). */
#define _LUAQ_STRING_WRAPPERS 10
#define _LUAQ_TABLE_WRAPPERS 6

/* All wrappers delegate to the stashed originals from the registry, so
 * pass-through behavior (arguments, returns, error messages) is identical
 * whenever the quota has not been exceeded. Only when the invocation's
 * sticky quota flag is set does a caught error get re-raised, which makes a
 * MGS_QUOTA error uncatchable by script code. The originals are reachable
 * only from C (the registry); on the web bridge the debug library is absent,
 * so scripts cannot dig them out.
 *
 * The pcall/coroutine wrappers below plus the heavy-C wrappers
 * (_luaQuotaCollectgarbage, _luaQuotaStringRep, _luaQuotaTableConcat
 * and the string/table/utf8/baseline family installed by
 * _luaQuotaInstallWrappers) charge C work to the instruction budget and
 * check the wall-clock deadline, so a Lua loop driving heavy C library
 * calls cannot outlive the quota (the count hook only sees VM
 * instructions). Replacing fields of the string table also covers
 * method syntax ("x"):find(...) because the string metatable's __index
 * IS that same table. */

static int _luaQuotaPcall(lua_State* lua) {
	struct mScriptEngineContextLua* luaContext = lua_touserdata(lua, lua_upvalueindex(1));
	luaL_checkany(lua, 1);
	lua_getfield(lua, LUA_REGISTRYINDEX, _LUAQ_ORIG_PCALL);
	lua_insert(lua, 1);
	lua_call(lua, lua_gettop(lua) - 1, LUA_MULTRET);
	if (!lua_toboolean(lua, 1) && luaContext->quotaExceeded) {
		return lua_error(lua); /* error object on top: re-raise unchanged */
	}
	return lua_gettop(lua);
}

static int _luaQuotaXpcall(lua_State* lua) {
	struct mScriptEngineContextLua* luaContext = lua_touserdata(lua, lua_upvalueindex(1));
	luaL_checkany(lua, 1);
	lua_getfield(lua, LUA_REGISTRYINDEX, _LUAQ_ORIG_XPCALL);
	lua_insert(lua, 1);
	lua_call(lua, lua_gettop(lua) - 1, LUA_MULTRET);
	if (!lua_toboolean(lua, 1) && luaContext->quotaExceeded) {
		return lua_error(lua);
	}
	return lua_gettop(lua);
}

static int _luaQuotaCoResume(lua_State* lua) {
	struct mScriptEngineContextLua* luaContext = lua_touserdata(lua, lua_upvalueindex(1));
	lua_getfield(lua, LUA_REGISTRYINDEX, _LUAQ_ORIG_CO_RESUME);
	lua_insert(lua, 1);
	lua_call(lua, lua_gettop(lua) - 1, LUA_MULTRET);
	if (!lua_toboolean(lua, 1) && luaContext->quotaExceeded) {
		return lua_error(lua);
	}
	return lua_gettop(lua);
}

static int _luaQuotaCoCreate(lua_State* lua) {
	struct mScriptEngineContextLua* luaContext = lua_touserdata(lua, lua_upvalueindex(1));
	lua_getfield(lua, LUA_REGISTRYINDEX, _LUAQ_ORIG_CO_CREATE);
	lua_insert(lua, 1);
	lua_call(lua, lua_gettop(lua) - 1, 1);
	if (lua_isthread(lua, -1)) {
		_luaQuotaHookThread(luaContext, lua_tothread(lua, -1));
	}
	return 1;
}

/* ---- coroutine.wrap machinery: adapted from Lua's lcorolib.c ----
 *
 * _luaQuotaAuxresume, _luaQuotaAuxwrap and _luaQuotaCoWrap below are
 * adapted from Lua 5.4's lcorolib.c (luaB_auxresume, luaB_auxwrap and
 * cowrap). Their license and copyright:
 *
 * Copyright (C) 1994-2024 Lua.org, PUC-Rio.
 *
 * Permission is hereby granted, free of charge, to any person obtaining
 * a copy of this software and associated documentation files (the
 * "Software"), to deal in the Software without restriction, including
 * without limitation the rights to use, copy, modify, merge, publish,
 * distribute, sublicense, and/or sell copies of the Software, and to
 * permit persons to whom the Software is furnished to do so, subject to
 * the following conditions: The above copyright notice and this permission
 * notice shall be included in all copies or substantial portions of the
 * Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
 * OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
 * MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
 * IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY
 * CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,
 * TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE
 * SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
 */

#if LUA_VERSION_NUM >= 504
static int _luaQuotaAuxresume(lua_State* lua, lua_State* co, int narg) {
	int status, nres;
	if (!lua_checkstack(co, narg)) {
		lua_pushliteral(lua, "too many arguments to resume");
		return -1;
	}
	lua_xmove(lua, co, narg);
	status = lua_resume(co, lua, narg, &nres);
	if (status == LUA_OK || status == LUA_YIELD) {
		if (!lua_checkstack(lua, nres + 1)) {
			lua_pop(co, nres);
			lua_pushliteral(lua, "too many results to resume");
			return -1;
		}
		lua_xmove(co, lua, nres);
		return nres;
	} else {
		lua_xmove(co, lua, 1);
		return -1;
	}
}
#endif

static int _luaQuotaAuxwrap(lua_State* lua) {
#if LUA_VERSION_NUM >= 504
	/* Mirrors lcorolib's luaB_auxwrap (see the attribution block above): a
	 * coroutine error is re-raised (never returned), which is exactly what
	 * carries MGS_QUOTA out of a wrapped coroutine. */
	lua_State* co = lua_tothread(lua, lua_upvalueindex(2));
	int r = _luaQuotaAuxresume(lua, co, lua_gettop(lua));
	if (r < 0) {
		int stat = lua_status(co);
		if (stat != LUA_OK && stat != LUA_YIELD) {
			lua_closethread(co, lua);
			lua_xmove(co, lua, 1);
		}
		if (stat != LUA_ERRMEM && lua_type(lua, -1) == LUA_TSTRING) {
			luaL_where(lua, 1);
			lua_insert(lua, -2);
			lua_concat(lua, 2);
		}
		return lua_error(lua);
	}
	return r;
#else
	/* Lua 5.1-5.3: drive the thread through the stashed original resume and
	 * re-raise its error object (native wrap semantics; position info may
	 * differ slightly from stock wrap). */
	lua_getfield(lua, LUA_REGISTRYINDEX, _LUAQ_ORIG_CO_RESUME);
	lua_insert(lua, 1);
	lua_pushvalue(lua, lua_upvalueindex(2));
	lua_insert(lua, 2);
	lua_call(lua, lua_gettop(lua) - 1, LUA_MULTRET);
	if (!lua_toboolean(lua, 1)) {
		return lua_error(lua);
	}
	lua_remove(lua, 1);
	return lua_gettop(lua);
#endif
}

static int _luaQuotaCoWrap(lua_State* lua) {
	struct mScriptEngineContextLua* luaContext = lua_touserdata(lua, lua_upvalueindex(1));
	luaL_checktype(lua, 1, LUA_TFUNCTION);
	/* Mirrors lcorolib's cowrap (see the attribution block above): cocreate
	 * + auxwrap closure, but the thread explicitly carries the quota count
	 * hook (unconditionally — see _luaQuotaHookThread). */
	lua_newthread(lua);
	if (lua_isthread(lua, -1)) {
		_luaQuotaHookThread(luaContext, lua_tothread(lua, -1));
	}
	lua_pushvalue(lua, 1);
	lua_xmove(lua, lua_tothread(lua, -2), 1);
	lua_pushlightuserdata(lua, luaContext);
	lua_pushvalue(lua, -2);
	lua_pushcclosure(lua, _luaQuotaAuxwrap, 2);
	return 1;
}

/* ---- Heavy-C wrappers (work charge + deadline) ----
 *
 * The count hook only fires between VM instructions, so repeated calls
 * into heavy C library functions would never trip it. These wrappers
 * charge the C work of the wrapped function to the instruction budget
 * BEFORE it happens (an estimate capped at ~2x the limit; exhaustion
 * raises the pinned work-budget error without delegating) and check
 * the wall-clock deadline before and after delegating, delegating to
 * the stashed originals for everything else — including their exact
 * error messages for invalid arguments and malformed patterns.
 *
 * Wrapped family (see LUA_BRIDGE.md for every charge formula):
 *  - collectgarbage ('collect'/'step'): live-heap-bytes/16 up front;
 *  - string.rep: estimated result size/16 (the allocator charges the
 *    actual allocation again — deliberate double accounting);
 *  - string.find/match/gmatch/gsub: the pattern charge model (base
 *    #s/16 + #p/16 + 1 plus the segment/binomial backtracking term of
 *    the pattern estimator above, plus the estimator's own plen*128
 *    analysis charge — pre-checked before the analysis runs on every
 *    analysis path: find/match/gsub pre-charge, gmatch creation, and
 *    the lazy first-armed-iteration of unarmed-created iterators —
 *    plus FIX6's scan charge extraScans*#s/2 for the estimator's
 *    subject scans, likewise pre-checked inside the analyzer; plain
 *    find charges the literal-scan shape F*#needle/16 instead, with no
 *    analysis and no width cap; unanchored patterns additionally pay
 *    the literal-scan term F*W of the GATE item (FIX6 term, FIX7
 *    divisor 1 — scaled-to-budget calibration; FIX8/FIX9 width
 *    W = #p + the bounded (maximum) or mandatory (minimum, for a
 *    variable capture) capture length of every backreference
 *    item — expanded per-attempt width; FIX13 charges a
 *    backreference to a %b-containing capture at its
 *    subject-bounded length min(subject, fixed + sum of Bi
 *    inside the capture) per occurrence instead of the minimum
 *    (a repeated backreference repeats the compare); FIX9 also
 *    multiplies the
 *    dangerous-segment partitions term by W, partitions x attempt
 *    width instead of max(partitions, literal)); gmatch
 *    wraps the returned iterator so every step is charged, the full
 *    first-iteration charge applying once per invocation (FIX6 serial);
 *    patterns over _LUAQ_PATTERN_MAX bytes and subjects over
 *    _LUAQ_PATTERN_SUBJECT_MAX bytes are rejected while a limit is
 *    armed);
 *  - string.format: (format + string args)/16 + max parsed
 *    width/precision /16 — string args at /2 when the format has a
 *    valid %q conversion (FIX6: the per-byte escape walk);
 *  - string.byte: range/4; string.pack/unpack/packsize: format and
 *    string-argument bytes/16;
 *  - table.sort: n*ceil(log2(n+1)) comparisons plus the memcmp prefix
 *    term from the max element length of ALL elements (FIX6; userdata
 *    with __len keeps no length term); table.move/insert/remove/
 *    unpack/concat: shifted/range/element counts;
 *  - utf8.len/codepoint/offset: subject/16; tonumber (string):
 *    len/16; rawequal (two strings): min(len)/16.
 *
 * Wrappers installed for fields that do not hold a function (a host
 * may have removed a library; table.move/unpack and utf8 do not exist
 * before Lua 5.3) are skipped, so absent functions keep raising
 * "attempt to call a nil value" exactly like stock. */

/* Delegate the current call to the original stashed in the registry
 * under `origKey`: arguments and returns pass through, and the
 * original's own errors (invalid arguments, malformed patterns)
 * surface unchanged. Returns the C function's result count. */
static int _luaQuotaCallOrig(lua_State* lua, const char* origKey) {
	lua_getfield(lua, LUA_REGISTRYINDEX, origKey);
	lua_insert(lua, 1);
	lua_call(lua, lua_gettop(lua) - 1, LUA_MULTRET);
	return lua_gettop(lua);
}

/* Wall-clock checkpoint shared by every heavy-C wrapper: trips the
 * sticky flag and raises the pinned time-budget error when an armed
 * deadline has passed. Returns 0 to continue; otherwise the caller
 * returns the value unchanged.
 *
 * FIX3b: the CLOCK READ in this checkpoint is throttled (see
 * _LUAQ_TIME_TRIP_*). Between two real reads the checkpoint only
 * counts calls and charged units; a real read happens when either arm
 * is crossed, uses the same _luaQuotaDeadlineTripped as every other
 * checkpoint (per-invocation AND open-batch deadline), and restarts the
 * window. This changes only the frequency of this checkpoint's clock
 * read — the count hook, allocator, precharge and the direct deadline
 * checks in collectgarbage/string.rep are NOT throttled, and a trip
 * still sets the same sticky quotaExceeded flag.
 *
 * FIX4: `force` bypasses both throttle arms (and still restarts the
 * window). The pattern wrappers use it for their POST-delegation
 * checkpoint: a single underestimated matcher call is exactly the
 * shape the throttle cannot see — few calls, few charged units, so
 * neither arm ever crosses — while the delegated call can burn
 * hundreds of milliseconds inside one C call that no other checkpoint
 * reaches (the count hook only fires between VM instructions). Pattern
 * calls are rare and heavy enough that one real clock read each is
 * noise; the u5 byte-verify loop (131k calls/frame) never touches
 * them, so its fast path is unaffected. Pre-delegation checks and
 * every other wrapper keep the throttled checkpoint. */
static int _luaQuotaTimeTrip(lua_State* lua, struct mScriptEngineContextLua* luaContext, bool force) {
	if (!luaContext->instructionLimit) {
		return 0;
	}
	if (force
	    || ++luaContext->timeTripCalls >= _LUAQ_TIME_TRIP_CALLS
	    || luaContext->instructionCount - luaContext->timeTripInstrMark >= _LUAQ_TIME_TRIP_INSTR) {
		/* Real checkpoint: read the clock, restart the throttle window. */
		luaContext->timeTripCalls = 0;
		luaContext->timeTripInstrMark = luaContext->instructionCount;
		if (_luaQuotaDeadlineTripped(luaContext)) {
			luaContext->quotaExceeded = true;
			return _luaQuotaRaise(lua, "mQMsgTime");
		}
	}
	return 0;
}

/* Charge a heavy-C estimate before delegating. Host setup (invokeDepth
 * 0) is never charged; with limit 0 the counters advance but nothing
 * is ever rejected (unlimited stays unlimited). Estimates are capped
 * at ~2x the EFFECTIVE limit of the current invocation (a load chunk
 * run's budget is 10x the configured one) so instructionLast stays
 * readable when an estimate is astronomical. Returns 0 to continue;
 * otherwise the caller returns the value (the pinned work-budget error
 * has been raised). */
static int _luaQuotaPrecharge(lua_State* lua, struct mScriptEngineContextLua* luaContext, uint64_t charge) {
	if (luaContext->invokeDepth == 0) {
		return 0;
	}
	if (!luaContext->invocationLimit) {
		_luaQuotaCharge(luaContext, charge); /* unlimited: count only */
		return 0;
	}
	uint64_t cap = luaContext->invocationLimit > UINT64_MAX / 2 ? UINT64_MAX : luaContext->invocationLimit * 2;
	if (charge > cap) {
		charge = cap;
	}
	if (!_luaQuotaCharge(luaContext, charge)) {
		luaContext->quotaExceeded = true;
		return _luaQuotaRaise(lua, "mQMsgWork");
	}
	return 0;
}

/* Remaining budget for the estimator's subject scans (they stop early
 * once the estimate already exceeds it): the tighter of the
 * per-invocation remainder against the EFFECTIVE limit (10x the
 * configured one inside a load chunk run) and the open batch-aggregate
 * remainder against the CONFIGURED limit. Only meaningful while a limit
 * is armed. */
static uint64_t _luaQuotaRemaining(struct mScriptEngineContextLua* luaContext) {
	uint64_t limit = luaContext->invocationLimit;
	uint64_t arem;
	uint64_t rem;
	if (!limit) {
		return _LUAQ_TERM_SAT;
	}
	rem = luaContext->instructionCount >= limit ? 0 : limit - luaContext->instructionCount;
	if (luaContext->batchDepth > 0 && luaContext->instructionLimit) {
		arem = luaContext->aggregateInstructionCount >= luaContext->instructionLimit ? 0 : luaContext->instructionLimit - luaContext->aggregateInstructionCount;
		if (arem < rem) {
			rem = arem;
		}
	}
	return rem;
}

/* lstrlib's posrelatI: a relative position (negative counts from the
 * end) clipped to [1, inf). */
static size_t _luaQPosrelatI(lua_Integer pos, size_t len) {
	if (pos > 0) {
		return (size_t) pos;
	}
	if (pos == 0) {
		return 1;
	}
	if (pos < -(lua_Integer) len) {
		return 1;
	}
	return len + (size_t) pos + 1;
}

/* lstrlib's getendpos: an optional end position clipped to [0, len]. */
static size_t _luaQEndpos(lua_Integer pos, size_t len) {
	if (pos > (lua_Integer) len) {
		return len;
	}
	if (pos >= 0) {
		return (size_t) pos;
	}
	if (pos < -(lua_Integer) len) {
		return 0;
	}
	return len + (size_t) pos + 1;
}

/* base + backtracking term for one pattern call (find/match/gsub
 * shape), or the literal-scan shape when `findPlain`. Handles the
 * documented pattern-length cap, the FIX6 subject cap and the
 * unlimited fast path. Returns 0
 * to continue; otherwise the caller returns the value (quota error
 * raised, nothing delegated). */
static int _luaQuotaPatternPrecharge(lua_State* lua, struct mScriptEngineContextLua* luaContext, const char* s, size_t nEff, const char* p, size_t plen, bool findPlain, bool anchored, bool startsFactor) {
	uint64_t base = nEff / _LUAQ_WORK_CHARGE_DIVISOR + plen / _LUAQ_WORK_CHARGE_DIVISOR + 1;
	if (!luaContext->instructionLimit) {
		/* unlimited: the cheap base counter only — no analysis/scans */
		return _luaQuotaPrecharge(lua, luaContext, base);
	}
	if (findPlain) {
		/* plain find (find with plain=true): lstrlib's lmemfind scans
		 * the effective subject for the first needle byte and compares
		 * up to the whole needle at every candidate — base plus
		 * F * plen/16 (F = candidates; FIX5 removed the old
		 * min(plen,64) width cap: lmemfind compares up to the WHOLE
		 * needle at every candidate start, so a 10001-byte needle over
		 * a homogeneous 100000-byte subject escaped the capped charge
		 * at 344-372 ms per call. The candidate count stops at
		 * fcap = remaining*16/plen + 1, so a non-overflowing f keeps
		 * f * plen <= ~remaining*16 + plen — when plen alone exceeds
		 * remaining*16 the count saturates instead of overflowing
		 * (plain needles have no pattern-length cap). Conservative
		 * worst case: a long needle that would actually match with a
		 * modest F can be rejected. len<=1 needles skip it: nothing to
		 * compare. No analysis charge — plain find never analyzes.) */
		uint64_t term = 0;
		if (plen >= 2) {
			uint64_t remaining = _luaQuotaRemaining(luaContext);
			uint64_t fcap = remaining > _LUAQ_TERM_SAT / 16 ? _LUAQ_TERM_SAT : remaining * 16 / plen + 1;
			uint8_t needle[32];
			bool over;
			uint64_t f;
			unsigned char first = (unsigned char) p[0];
			memset(needle, 0, sizeof(needle));
			needle[first >> 3] = (uint8_t) (1u << (first & 7));
			f = _luaQCountInSet(needle, s, nEff, fcap, &over);
			term = over ? _LUAQ_TERM_SAT : f * plen / 16;
		}
		return _luaQuotaPrecharge(lua, luaContext, base + term);
	}
	size_t plenEff = plen;
	if (anchored && plen > 0 && p[0] == '^') {
		--plenEff;
	}
	if (plenEff > _LUAQ_PATTERN_MAX) {
		/* documented cap: reject instead of analyzing a runaway pattern */
		luaContext->quotaExceeded = true;
		return _luaQuotaRaise(lua, "mQMsgWork");
	}
	if (nEff > _LUAQ_PATTERN_SUBJECT_MAX) {
		/* FIX6 documented cap: reject before ANY analysis/scan — the
		 * estimator's subject scans are each O(nEff) and up to ~18 of
		 * them run per analysis (8 distinct shapes + candidates + %b +
		 * the literal gate count); an 8-shape pattern over an
		 * unanchored z^8M subject must not buy 246 ms of estimator
		 * scans per call. Plain find never reaches here (lmemfind +
		 * the F*plen/16 charge above), and an init offset that brings
		 * nEff under the cap passes — the caller computes nEff. */
		luaContext->quotaExceeded = true;
		return _luaQuotaRaise(lua, "mQMsgWork");
	}
	/* FIX5/FIX6: the estimator's own CPU is charged (plenEff*128 —
	 * raised from 64 in FIX6, see _LUAQ_ANALYSIS_CHARGE_PER_BYTE) and
	 * PRE-CHECKED before the analysis runs — a budget that cannot even
	 * pay base+analysis is charged that much and trips WITHOUT
	 * analyzing, so the estimator's O(items x 256) scan never burns CPU
	 * the caller has not paid for (a loop of calls with a pattern at
	 * the 16384-byte cap exhausts the 5M frame budget in ~2 calls,
	 * later ones tripping before the scan). The pre-check mirrors
	 * _luaQuotaCharge's own boundary (the min of the per-invocation and
	 * batch-aggregate remainders, tripping at >=), so it predicts the
	 * single cap-semantics precharge below exactly; on success the
	 * analysis runs and base+analysis+term+scanCharge is charged once
	 * (the ~2x cap still applies to that one charge, keeping
	 * instructionLast readable). The SCAN charge (extraScans*nEff/2)
	 * is surfaced separately by the analyzer and pre-checked inside it
	 * — a budget that cannot pay for the subject scans gets saturated
	 * terms and no scan runs at all. */
	uint64_t analysis = _luaQAnalysisCharge(plenEff);
	uint64_t remaining = _luaQuotaRemaining(luaContext);
	if (base + analysis >= remaining) {
		return _luaQuotaPrecharge(lua, luaContext, base + analysis);
	}
	uint64_t term = 0;
	uint64_t scanCharge = 0;
	if (!_luaQuotaAnalyzePattern(s, nEff, p, plen, anchored, startsFactor, remaining, &term, NULL, &scanCharge)) {
		return 0; /* item allocation failed: delegate uncharged (fail-open) */
	}
	return _luaQuotaPrecharge(lua, luaContext, base + analysis + term + scanCharge);
}


/* Length estimate for the table.* wrappers: stock ltablib accepts a
 * table OR a userdata with __len/__index/__newindex metamethods
 * (checktab/aux_getn), and mGBA's list/table objects are exactly that
 * shape — charging only real tables would leave those calls
 * unestimated (coordinator fix). Returns false for shapes stock would
 * reject anyway (delegate for its own error). luaL_len may run a Lua
 * __len metamethod: hook-counted like any VM work. */
static bool _luaQTableLen(lua_State* lua, int idx, size_t* out) {
#if LUA_VERSION_NUM >= 503
	if (lua_istable(lua, idx)) {
		*out = (size_t) lua_rawlen(lua, idx);
		return true;
	}
	if (lua_isuserdata(lua, idx) && luaL_getmetafield(lua, idx, "__len")) {
		lua_pop(lua, 1);
		lua_Integer n = luaL_len(lua, idx);
		*out = n > 0 ? (size_t) n : 0;
		return true;
	}
	return false;
#else
	UNUSED(lua);
	UNUSED(idx);
	*out = 0;
	return false;
#endif
}

/* collectgarbage: a full collection or step traces the whole live heap, work
 * proportional to memoryUsed rather than to new allocations, so it is charged
 * as memoryUsed/16 up front. Other options ('count' in particular) pass
 * through untouched. */
static int _luaQuotaCollectgarbage(lua_State* lua) {
	struct mScriptEngineContextLua* luaContext = lua_touserdata(lua, lua_upvalueindex(1));
	const char* opt;
	if (lua_type(lua, 1) == LUA_TSTRING) {
		opt = lua_tostring(lua, 1);
	} else if (lua_isnoneornil(lua, 1)) {
		opt = "collect"; /* documented default */
	} else {
		opt = NULL; /* invalid: delegate so the original raises its own error */
	}
	bool heavy = opt && (strcmp(opt, "collect") == 0 || strcmp(opt, "step") == 0);
	if (heavy) {
		uint64_t charge = ((uint64_t) luaContext->memoryUsed + _LUAQ_WORK_CHARGE_DIVISOR - 1) / _LUAQ_WORK_CHARGE_DIVISOR;
		if (!_luaQuotaCharge(luaContext, charge) || _luaQuotaDeadlineTripped(luaContext)) {
			luaContext->quotaExceeded = true;
			return _luaQuotaRaise(lua, "mQMsgWork");
		}
	}
	lua_getfield(lua, LUA_REGISTRYINDEX, _LUAQ_ORIG_COLLECTGARBAGE);
	lua_insert(lua, 1);
	lua_call(lua, lua_gettop(lua) - 1, LUA_MULTRET);
	if (heavy && luaContext->instructionLimit && _luaQuotaDeadlineTripped(luaContext)) {
		luaContext->quotaExceeded = true;
		return _luaQuotaRaise(lua, "mQMsgTime");
	}
	return lua_gettop(lua);
}

/* string.rep(s, n [, sep]): the heavy part is the result construction
 * (allocation + memset), so the estimated result size is charged before
 * delegating. total = #s*n + #sep*(n-1), computed in 64 bits with an
 * overflow guard; an overflow or a charge beyond the budget raises before
 * any of the work happens. The allocator additionally charges the actual
 * allocation itself (deliberate double accounting: the estimate covers the
 * C work, the allocator the allocation). Arguments that do not match the
 * documented signature (or a non-positive n) delegate so the original
 * produces its own behavior and errors. */
static int _luaQuotaStringRep(lua_State* lua) {
	struct mScriptEngineContextLua* luaContext = lua_touserdata(lua, lua_upvalueindex(1));
#if LUA_VERSION_NUM >= 503
	bool estimable = lua_type(lua, 1) == LUA_TSTRING && lua_type(lua, 2) == LUA_TNUMBER && lua_isinteger(lua, 2)
		&& (lua_gettop(lua) < 3 || lua_type(lua, 3) == LUA_TSTRING);
	if (estimable) {
		lua_Integer n = lua_tointeger(lua, 2);
		if (n > 0) {
			size_t lenS = lua_rawlen(lua, 1);
			size_t sepLen = lua_gettop(lua) >= 3 ? lua_rawlen(lua, 3) : 0;
			uint64_t per = (uint64_t) lenS + (uint64_t) sepLen;
			bool over = false;
			if (per == 0) {
				/* degenerate: empty strings, no measurable work */
			} else if ((uint64_t) n > (UINT64_MAX - (uint64_t) sepLen) / per) {
				/* Estimate overflows: certainly beyond any finite budget.
				 * With the quota disabled (limit 0) delegate instead, so
				 * the original raises its own "resulting string too
				 * large" error rather than a quota error. */
				over = luaContext->instructionLimit != 0;
			} else {
				uint64_t total = per * (uint64_t) n - (uint64_t) sepLen;
				uint64_t charge = total / _LUAQ_WORK_CHARGE_DIVISOR + 1;
				over = !_luaQuotaCharge(luaContext, charge);
			}
			if (over) {
				luaContext->quotaExceeded = true;
				return _luaQuotaRaise(lua, "mQMsgWork");
			}
		}
	}
#else
	/* Lua 5.1/5.2 have no lua_isinteger; the allocator's charge on the
	 * actual allocation still bounds this path (see _luaQuotaAlloc). */
#endif
	if (luaContext->instructionLimit && _luaQuotaDeadlineTripped(luaContext)) {
		luaContext->quotaExceeded = true;
		return _luaQuotaRaise(lua, "mQMsgTime");
	}
	lua_getfield(lua, LUA_REGISTRYINDEX, _LUAQ_ORIG_STRING_REP);
	lua_insert(lua, 1);
	lua_call(lua, lua_gettop(lua) - 1, LUA_MULTRET);
	if (luaContext->instructionLimit && _luaQuotaDeadlineTripped(luaContext)) {
		luaContext->quotaExceeded = true;
		return _luaQuotaRaise(lua, "mQMsgTime");
	}
	return lua_gettop(lua);
}

/* table.concat: the result buffer is allocated through the Lua
 * allocator, so its bytes are already charged by _luaQuotaAlloc; this
 * wrapper adds the per-element coercion/copy work (one unit per
 * element in [i, j] — not proportional to allocations when the
 * elements are tiny) plus the deadline checkpoints around the
 * (potentially long) walk. */
static int _luaQuotaTableConcat(lua_State* lua) {
	struct mScriptEngineContextLua* luaContext = lua_touserdata(lua, lua_upvalueindex(1));
	int trip = _luaQuotaTimeTrip(lua, luaContext, false);
	if (trip) {
		return trip;
	}
	int top = lua_gettop(lua);
	size_t catN = 0;
	if ((top < 2 || lua_type(lua, 2) == LUA_TSTRING || lua_type(lua, 2) == LUA_TNUMBER)
	    && (top < 3 || lua_isnoneornil(lua, 3) || lua_isnumber(lua, 3))
	    && (top < 4 || lua_isnoneornil(lua, 4) || lua_isnumber(lua, 4))
	    && luaContext->invokeDepth > 0 && _luaQTableLen(lua, 1, &catN)) {
		uint64_t elems;
#if LUA_VERSION_NUM >= 503
		size_t n = catN;
		if (top >= 3 || top >= 4) {
			lua_Integer i = top >= 3 && !lua_isnoneornil(lua, 3) ? lua_tointeger(lua, 3) : 1;
			lua_Integer last = top >= 4 && !lua_isnoneornil(lua, 4) ? lua_tointeger(lua, 4) : (lua_Integer) n;
			if (last < i) {
				elems = 0;
			} else if (i > 0 || last < LUA_MAXINTEGER + i) {
				elems = (uint64_t) (last - i) + 1;
			} else {
				elems = _LUAQ_TERM_SAT; /* range overflow: certainly over budget */
			}
		} else {
			elems = n;
		}
#else
		/* Lua 5.1/5.2 have no lua_rawlen: deadline checkpoints only
		 * (the allocator still charges the result buffer). */
		elems = 0;
#endif
		trip = _luaQuotaPrecharge(lua, luaContext, elems + 1);
		if (trip) {
			return trip;
		}
	}
	int nres = _luaQuotaCallOrig(lua, _LUAQ_ORIG_TABLE_CONCAT);
	trip = _luaQuotaTimeTrip(lua, luaContext, false);
	if (trip) {
		return trip;
	}
	return nres;
}

/* string.find / string.match (lstrlib's str_find_aux): base over the
 * effective subject — the init offset mirrors posrelatI, and an init
 * past the end is stock's immediate cheap fail (delegated uncharged) —
 * plus the pattern term; find with a truthy 4th argument (plain=true)
 * switches to the literal-scan model. Number subjects/patterns coerce
 * exactly like stock (lua_tolstring), and non-estimable shapes
 * delegate so the original raises its own error text. */
static int _luaQuotaFindMatchAux(lua_State* lua, bool find) {
	struct mScriptEngineContextLua* luaContext = lua_touserdata(lua, lua_upvalueindex(1));
	const char* origKey = find ? _LUAQ_ORIG_STRING_FIND : _LUAQ_ORIG_STRING_MATCH;
	int trip = _luaQuotaTimeTrip(lua, luaContext, false);
	if (trip) {
		return trip;
	}
	size_t ls = 0;
	size_t lp = 0;
	const char* s = lua_tolstring(lua, 1, &ls);
	const char* p = lua_tolstring(lua, 2, &lp);
	if (s && p && (lua_isnoneornil(lua, 3) || lua_isnumber(lua, 3))) {
		const char* sEff = s;
		size_t nEff = ls;
		bool cheapFail = false;
		if (!lua_isnoneornil(lua, 3)) {
			size_t init0 = _luaQPosrelatI(lua_tointeger(lua, 3), ls) - 1;
			if (init0 > ls) {
				cheapFail = true; /* stock returns fail immediately */
			} else {
				sEff = s + init0;
				nEff = ls - init0;
			}
		}
		if (!cheapFail && luaContext->invokeDepth > 0) {
			bool anchored = lp > 0 && p[0] == '^';
			trip = _luaQuotaPatternPrecharge(lua, luaContext, sEff, nEff, p, lp,
				find && lua_toboolean(lua, 4), anchored, !anchored);
			if (trip) {
				return trip;
			}
		}
	}
	int nres = _luaQuotaCallOrig(lua, origKey);
	/* post-delegation: FORCED read (FIX4) — the delegated matcher is
	 * one C call the throttle arms cannot see */
	trip = _luaQuotaTimeTrip(lua, luaContext, true);
	if (trip) {
		return trip;
	}
	return nres;
}

static int _luaQuotaStringFind(lua_State* lua) {
	return _luaQuotaFindMatchAux(lua, true);
}

static int _luaQuotaStringMatch(lua_State* lua) {
	return _luaQuotaFindMatchAux(lua, false);
}

/* The gmatch iterator wrapper (upvalues: engine context, the original
 * iterator closure, the state table). Charging: an iteration that is
 * the first EVER or the first of its INVOCATION carries the full
 * dangerous term c1 (FIX6: the state table remembers, in "k", the
 * invocation serial in which c1 was last paid — every external entry
 * means a fresh budget, so the first iteration of each frame pays the
 * full scan estimate again; a one-match-per-frame gmatch over a
 * candidate-rich subject is charged the full estimate every frame,
 * conservative by design), later iterations of the same invocation the
 * per-start term c2; once the original has returned nothing, only a
 * token counter charge remains — and the wrapper then returns no
 * values itself, which is observably identical to stock 5.4 (after a
 * not-found call the original's next scan repeats and finds the same
 * lastmatch, i.e. also nothing). */
static int _luaQuotaGmatchIter(lua_State* lua) {
	struct mScriptEngineContextLua* luaContext = lua_touserdata(lua, lua_upvalueindex(1));
	int trip = _luaQuotaTimeTrip(lua, luaContext, false);
	if (trip) {
		return trip;
	}
	if (luaContext->invokeDepth == 0) {
		/* host setup never charges and changes no state (the wrapper is
		 * still installed so a later re-enable cannot skip it) */
		int nargs = lua_gettop(lua);
		lua_pushvalue(lua, lua_upvalueindex(2));
		lua_insert(lua, 1);
		lua_call(lua, nargs, LUA_MULTRET);
		return lua_gettop(lua);
	}
	lua_getfield(lua, lua_upvalueindex(3), "d");
	bool done = lua_toboolean(lua, -1) != 0;
	lua_getfield(lua, lua_upvalueindex(3), "f");
	bool first = lua_toboolean(lua, -1) != 0;
	lua_getfield(lua, lua_upvalueindex(3), "z");
	bool lazy = lua_toboolean(lua, -1) != 0;
	/* FIX6: the serial of the invocation in which c1 was last paid (0 =
	 * never; the context serial starts at 1 and bumps at every external
	 * entry). Read before the lazy block — the lazy analysis never
	 * touches it. */
	lua_getfield(lua, lua_upvalueindex(3), "k");
	lua_Integer paidSerial = lua_tointeger(lua, -1);
	lua_pop(lua, 4);
	if (done) {
		/* token charge only; the count hook catches any loop that keeps
		 * calling a finished iterator */
		_luaQuotaCharge(luaContext, 1);
		return 0;
	}
	if (lazy && luaContext->instructionLimit) {
		/* The iterator was created while no limit was armed, so its terms
		 * were not computed (keeping unlimited mode cheap). A limit is
		 * armed now: analyze BEFORE delegating — the subject and pattern
		 * are the original closure's first two upvalues (lstrlib keeps
		 * them there to keep them alive) — so a catastrophic shape is
		 * still rejected up front instead of running unbounded inside
		 * one C call. */
		lua_pushvalue(lua, lua_upvalueindex(2));
		lua_getupvalue(lua, -1, 1);
		lua_getupvalue(lua, -2, 2);
		size_t ls = 0;
		size_t lp = 0;
		const char* s = lua_tolstring(lua, -2, &ls);
		const char* p = lua_tolstring(lua, -1, &lp);
		if (p && (lp > _LUAQ_PATTERN_MAX || ls > _LUAQ_PATTERN_SUBJECT_MAX)) {
			/* the documented pattern/subject caps (FIX6: the lazy path
			 * checks the subject cap too — a >1 MiB subject iterator
			 * must not reach the lazy analysis) */
			lua_pop(lua, 3);
			luaContext->quotaExceeded = true;
			return _luaQuotaRaise(lua, "mQMsgWork");
		}
		if (s && p) {
			/* FIX5/FIX6: the analysis itself is paid for BEFORE it runs
			 * (lp*128 — see _LUAQ_ANALYSIS_CHARGE_PER_BYTE), so a budget
			 * that cannot pay for the estimator never burns its CPU.
			 * A trip here returns with "z" still set and first/done/k
			 * untouched: the retry next frame re-enters this same
			 * pre-charge (the analysis has not run), so it can never
			 * run uncharged, and the iterator is neither marked done
			 * nor first-consumed by a trip. */
			trip = _luaQuotaPrecharge(lua, luaContext, _luaQAnalysisCharge(lp));
			if (trip) {
				lua_pop(lua, 3);
				return trip;
			}
			uint64_t ft = 0;
			uint64_t it = 0;
			uint64_t sc = 0;
			_luaQuotaAnalyzePattern(s, ls, p, lp, false, true, _luaQuotaRemaining(luaContext), &ft, &it, &sc);
			/* FIX6: the scan charge is folded into the stored c1 — the
			 * scans ran in THIS iteration, and the c1 charge below is
			 * what pays for them (later invocations re-pay it as part
			 * of c1, the same conservative repetition as the literal
			 * term itself; no double count within one iteration). */
			lua_pushinteger(lua, (lua_Integer) (4 + ft + sc));
			lua_setfield(lua, lua_upvalueindex(3), "c1");
			lua_pushinteger(lua, (lua_Integer) (4 + it));
			lua_setfield(lua, lua_upvalueindex(3), "c2");
		}
		lua_pop(lua, 3);
		lua_pushboolean(lua, false);
		lua_setfield(lua, lua_upvalueindex(3), "z");
	}
	/* FIX6: the full first-scan charge c1 applies when this iteration
	 * is the first ever (the "f" flag) OR the first of its invocation
	 * (the stored serial differs from the current one) — every external
	 * entry resets the budget, so the match-then-failing-tail shape
	 * pays the full scan estimate again in each later frame and trips
	 * up front instead of burning the tail scan under-charged. */
	bool chargeFull = first || paidSerial != (lua_Integer) luaContext->invocationSerial;
	lua_getfield(lua, lua_upvalueindex(3), chargeFull ? "c1" : "c2");
	uint64_t charge = (uint64_t) lua_tointeger(lua, -1);
	lua_pop(lua, 1);
	/* Coordinator fix: the first flag is cleared only after the delegate
	 * actually ran (below). Clearing it before the pre-charge let a
	 * retry after a quota trip re-enter with the small per-iteration
	 * charge while the iterator position had never advanced — the full
	 * first-scan backtracking then ran under-charged. FIX6: the stored
	 * serial "k" follows the same rule — a pre-charge trip must retry
	 * with c1 next frame. */
	trip = _luaQuotaPrecharge(lua, luaContext, charge);
	if (trip) {
		return trip;
	}
	int nargs = lua_gettop(lua);
	lua_pushvalue(lua, lua_upvalueindex(2));
	lua_insert(lua, 1);
	lua_call(lua, nargs, LUA_MULTRET);
	int nres = lua_gettop(lua);
	/* State transitions before the deadline checkpoint: a time trip
	 * after a not-found scan must not leave the iterator armed to
	 * rescan the whole subject on the next call. */
	if (first) {
		lua_pushboolean(lua, false);
		lua_setfield(lua, lua_upvalueindex(3), "f");
	}
	if (chargeFull) {
		lua_pushinteger(lua, (lua_Integer) luaContext->invocationSerial);
		lua_setfield(lua, lua_upvalueindex(3), "k");
	}
	if (nres == 0) {
		/* the original found nothing: mark done for every later call */
		lua_pushboolean(lua, true);
		lua_setfield(lua, lua_upvalueindex(3), "d");
	}
	/* post-delegation: FORCED read (FIX4) — a delegated matcher call is
	 * one C call the throttle arms cannot see */
	trip = _luaQuotaTimeTrip(lua, luaContext, true);
	if (trip) {
		return trip;
	}
	return nres;
}

/* string.gmatch: the original builds its iterator lazily (matching
 * happens per call), so creation charges the base plus the analysis
 * charge and the FIX6 scan charge (FIX5: the estimator runs and is
 * paid at creation — creating iterators in a loop cannot burn
 * uncharged estimator CPU; FIX6: the estimator's subject scans are
 * paid at creation too, where they ran) and the
 * returned iterator is wrapped so every step is charged. Iterators
 * created while no limit is armed defer their analysis to the first
 * iteration under an armed limit (see _luaQuotaGmatchIter) so the
 * SetQuota(0) -> create -> re-enable sequence cannot run a
 * catastrophic pattern unestimated. */
static int _luaQuotaStringGmatch(lua_State* lua) {
	struct mScriptEngineContextLua* luaContext = lua_touserdata(lua, lua_upvalueindex(1));
	int trip = _luaQuotaTimeTrip(lua, luaContext, false);
	if (trip) {
		return trip;
	}
	size_t ls = 0;
	size_t lp = 0;
	const char* s = lua_tolstring(lua, 1, &ls);
	const char* p = lua_tolstring(lua, 2, &lp);
	if (s && p && (lua_isnoneornil(lua, 3) || lua_isnumber(lua, 3))) {
		if (luaContext->invokeDepth > 0) {
			uint64_t base = ls / _LUAQ_WORK_CHARGE_DIVISOR + lp / _LUAQ_WORK_CHARGE_DIVISOR + 1;
			uint64_t firstTerm = 0;
			uint64_t iterTerm = 0;
			uint64_t scanCharge = 0;
			bool analyzed = false;
			if (luaContext->instructionLimit) {
				if (lp > _LUAQ_PATTERN_MAX || ls > _LUAQ_PATTERN_SUBJECT_MAX) {
					/* the documented pattern cap and the FIX6 subject
					 * cap: reject BEFORE any analysis/scan (creating
					 * iterators in a loop over an over-cap subject must
					 * not buy estimator scans per creation) */
					luaContext->quotaExceeded = true;
					return _luaQuotaRaise(lua, "mQMsgWork");
				}
				/* FIX5/FIX6: the analysis charge (lp*128) is pre-checked
				 * and paid at CREATION, not deferred to the first
				 * iteration — creating iterators in a loop must pay
				 * for the estimator CPU every creation burns. A budget
				 * that cannot pay base+analysis is charged that much
				 * and trips WITHOUT analyzing (the pre-check mirrors
				 * _luaQuotaCharge's boundary, like the find/match/gsub
				 * path); on success the analysis runs and
				 * base+analysis+scanCharge is charged once — FIX6: the
				 * SCAN charge (extraScans*nEff/2, pre-checked inside
				 * the analyzer) is paid at creation too, where the
				 * scans actually ran, so a creation loop over a
				 * many-shape subject pays per creation rather than
				 * deferring to a first iteration that may never come.
				 * c1/c2 keep their meaning with the FIX6 amendment: c1
				 * (the full term, literal scan included) is charged by
				 * the first iteration of EVERY invocation (the state
				 * table's "k" serial — see _luaQuotaGmatchIter), later
				 * iterations of the same invocation pay c2. */
				uint64_t analysis = _luaQAnalysisCharge(lp);
				uint64_t remaining = _luaQuotaRemaining(luaContext);
				if (base + analysis >= remaining) {
					return _luaQuotaPrecharge(lua, luaContext, base + analysis);
				}
				/* gmatch tries every start position (the starts factor
				 * is always on) and never strips '^' (a literal item
				 * there, like lstrlib's match) */
				_luaQuotaAnalyzePattern(s, ls, p, lp, false, true, remaining, &firstTerm, &iterTerm, &scanCharge);
				analyzed = true;
				trip = _luaQuotaPrecharge(lua, luaContext, base + analysis + scanCharge);
			} else {
				trip = _luaQuotaPrecharge(lua, luaContext, base);
			}
			if (trip) {
				return trip;
			}
			int nres = _luaQuotaCallOrig(lua, _LUAQ_ORIG_STRING_GMATCH);
			/* post-delegation: FORCED read (FIX4) */
			trip = _luaQuotaTimeTrip(lua, luaContext, true);
			if (trip) {
				return trip;
			}
			if (nres == 1 && lua_isfunction(lua, -1)) {
				/* state table (mutable flags + precomputed charges; the
				 * short keys are interned, so the per-iteration field
				 * access never allocates). "z" marks terms that were not
				 * computed because no limit was armed at creation; the
				 * first iteration under an armed limit analyzes lazily
				 * (see _luaQuotaGmatchIter). "k" is the FIX6 invocation
				 * serial in which c1 was last paid (0 = never — the
				 * first iteration of every invocation pays c1). */
				lua_createtable(lua, 0, 6);
				lua_pushboolean(lua, true);
				lua_setfield(lua, -2, "f"); /* first iteration pending */
				lua_pushboolean(lua, false);
				lua_setfield(lua, -2, "d"); /* done (original returned nothing) */
				lua_pushboolean(lua, !analyzed);
				lua_setfield(lua, -2, "z");
				lua_pushinteger(lua, (lua_Integer) (4 + firstTerm));
				lua_setfield(lua, -2, "c1");
				lua_pushinteger(lua, (lua_Integer) (4 + iterTerm));
				lua_setfield(lua, -2, "c2");
				lua_pushinteger(lua, 0);
				lua_setfield(lua, -2, "k");
				lua_pushlightuserdata(lua, luaContext);
				lua_pushvalue(lua, -3); /* the original iterator */
				lua_pushvalue(lua, -3); /* the state table */
				lua_pushcclosure(lua, _luaQuotaGmatchIter, 3);
				return 1;
			}
			return nres;
		}
	}
	int nres = _luaQuotaCallOrig(lua, _LUAQ_ORIG_STRING_GMATCH);
	/* post-delegation: FORCED read (FIX4) */
	trip = _luaQuotaTimeTrip(lua, luaContext, true);
	if (trip) {
		return trip;
	}
	return nres;
}

/* string.gsub: the pattern model over the whole subject; the
 * replacement machinery's result buffer stays allocator-charged and
 * function/table replacements run as VM work (hook-counted). */
static int _luaQuotaStringGsub(lua_State* lua) {
	struct mScriptEngineContextLua* luaContext = lua_touserdata(lua, lua_upvalueindex(1));
	int trip = _luaQuotaTimeTrip(lua, luaContext, false);
	if (trip) {
		return trip;
	}
	size_t ls = 0;
	size_t lp = 0;
	const char* s = lua_tolstring(lua, 1, &ls);
	const char* p = lua_tolstring(lua, 2, &lp);
	int tr = lua_gettop(lua) >= 3 ? lua_type(lua, 3) : LUA_TNONE;
	bool trOk = tr == LUA_TNUMBER || tr == LUA_TSTRING || tr == LUA_TFUNCTION || tr == LUA_TTABLE;
	bool maxOk = lua_isnoneornil(lua, 4) || (lua_gettop(lua) >= 4 && lua_isnumber(lua, 4));
	if (s && p && trOk && maxOk && luaContext->invokeDepth > 0) {
		bool anchored = lp > 0 && p[0] == '^';
		trip = _luaQuotaPatternPrecharge(lua, luaContext, s, ls, p, lp, false, anchored, !anchored);
		if (trip) {
			return trip;
		}
	}
	int nres = _luaQuotaCallOrig(lua, _LUAQ_ORIG_STRING_GSUB);
	/* post-delegation: FORCED read (FIX4) — the delegated matcher is
	 * one C call the throttle arms cannot see */
	trip = _luaQuotaTimeTrip(lua, luaContext, true);
	if (trip) {
		return trip;
	}
	return nres;
}

/* string.format: charge the format string, the string arguments and
 * the widest parsed width/precision (a huge width like '%100000000d'
 * is rejected up front; Lua itself caps real widths at two digits, but
 * the charge keeps the conservative stance — some never-accepted specs
 * are rejected before the original can raise its own error). FIX6:
 * when the format contains a valid %q conversion, string arguments
 * are charged at /2 instead of /16 — %q walks every argument byte and
 * can more than double it (quotes, backslashes, control bytes become
 * multi-byte escapes; the result buffer is allocator-charged on top),
 * and the /16 charge let format("%q", a 1 MB escape-heavy string) run
 * ~2-3 MB of work at ~65k units. Every string argument is charged
 * at /2 (not only the %q one — conservative). Other specs unchanged. */
static int _luaQuotaStringFormat(lua_State* lua) {
	struct mScriptEngineContextLua* luaContext = lua_touserdata(lua, lua_upvalueindex(1));
	int trip = _luaQuotaTimeTrip(lua, luaContext, false);
	if (trip) {
		return trip;
	}
	size_t flen = 0;
	const char* f = lua_tolstring(lua, 1, &flen);
	if (f && luaContext->invokeDepth > 0) {
		uint64_t charge = flen / _LUAQ_WORK_CHARGE_DIVISOR + 1;
		if (luaContext->instructionLimit) {
			uint64_t maxSpec = 0;
			uint64_t strArgs = 0;
			bool hasQ = false;
			size_t i = 0;
			while (i < flen) {
				if (f[i] != '%') {
					++i;
					continue;
				}
				++i;
				if (i < flen && f[i] == '%') {
					++i; /* %% */
					continue;
				}
				while (i < flen && (f[i] == '-' || f[i] == '+' || f[i] == '#' || f[i] == '0' || f[i] == ' ')) {
					++i; /* flags */
				}
				uint64_t spec = 0;
				while (i < flen && f[i] >= '0' && f[i] <= '9') {
					if (spec < 1000000000) {
						spec = spec * 10 + (uint64_t) (f[i] - '0');
					}
					++i; /* width */
				}
				if (i < flen && f[i] == '.') {
					++i;
					uint64_t prec = 0;
					while (i < flen && f[i] >= '0' && f[i] <= '9') {
						if (prec < 1000000000) {
							prec = prec * 10 + (uint64_t) (f[i] - '0');
						}
						++i; /* precision */
					}
					if (prec > spec) {
						spec = prec;
					}
				}
				if (i < flen && f[i] && strchr(_luaQFormatConvs, f[i])) {
					/* count the width/precision only for valid
					 * conversion characters */
					if (spec > maxSpec) {
						maxSpec = spec;
					}
					if (f[i] == 'q') {
						hasQ = true;
					}
				}
				if (i < flen) {
					++i; /* the conversion char (or a bogus one: the original errors) */
				}
			}
#if LUA_VERSION_NUM >= 503
			{
				int a;
				for (a = 2; a <= lua_gettop(lua); ++a) {
					if (lua_type(lua, a) == LUA_TSTRING) {
						strArgs += (size_t) lua_rawlen(lua, a);
					}
				}
			}
#endif
			charge = flen / _LUAQ_WORK_CHARGE_DIVISOR
				+ strArgs / (hasQ ? 2 : _LUAQ_WORK_CHARGE_DIVISOR)
				+ maxSpec / _LUAQ_WORK_CHARGE_DIVISOR + 1;
		}
		trip = _luaQuotaPrecharge(lua, luaContext, charge);
		if (trip) {
			return trip;
		}
	}
	int nres = _luaQuotaCallOrig(lua, _LUAQ_ORIG_STRING_FORMAT);
	trip = _luaQuotaTimeTrip(lua, luaContext, false);
	if (trip) {
		return trip;
	}
	return nres;
}

/* string.byte: one integer pushed per byte in [i, j] (defaults like
 * stock: j defaults to i; positions posrelatI/getendpos semantics). */
static int _luaQuotaStringByte(lua_State* lua) {
	struct mScriptEngineContextLua* luaContext = lua_touserdata(lua, lua_upvalueindex(1));
	int trip = _luaQuotaTimeTrip(lua, luaContext, false);
	if (trip) {
		return trip;
	}
	size_t ls = 0;
	const char* s = lua_tolstring(lua, 1, &ls);
	int top = lua_gettop(lua);
	if (s
	    && (top < 2 || lua_isnoneornil(lua, 2) || lua_isnumber(lua, 2))
	    && (top < 3 || lua_isnoneornil(lua, 3) || lua_isnumber(lua, 3))
	    && luaContext->invokeDepth > 0) {
		lua_Integer pi = top >= 2 && !lua_isnoneornil(lua, 2) ? lua_tointeger(lua, 2) : 1;
		lua_Integer pj = pi;
		if (top >= 3 && !lua_isnoneornil(lua, 3)) {
			pj = lua_tointeger(lua, 3);
		}
		size_t posi = _luaQPosrelatI(pi, ls);
		size_t pose = _luaQEndpos(pj, ls);
		uint64_t range = posi <= pose ? (uint64_t) (pose - posi) + 1 : 0;
		trip = _luaQuotaPrecharge(lua, luaContext, range / 4 + 1);
		if (trip) {
			return trip;
		}
	}
	int nres = _luaQuotaCallOrig(lua, _LUAQ_ORIG_STRING_BYTE);
	trip = _luaQuotaTimeTrip(lua, luaContext, false);
	if (trip) {
		return trip;
	}
	return nres;
}

/* string.pack: the format walk plus every string argument's bytes (the
 * result buffer is allocator-charged too — deliberate double
 * accounting, like string.rep). */
static int _luaQuotaStringPack(lua_State* lua) {
	struct mScriptEngineContextLua* luaContext = lua_touserdata(lua, lua_upvalueindex(1));
	int trip = _luaQuotaTimeTrip(lua, luaContext, false);
	if (trip) {
		return trip;
	}
	size_t flen = 0;
	const char* f = lua_tolstring(lua, 1, &flen);
	if (f && luaContext->invokeDepth > 0) {
		uint64_t strArgs = 0;
#if LUA_VERSION_NUM >= 503
		{
			int a;
			for (a = 2; a <= lua_gettop(lua); ++a) {
				if (lua_type(lua, a) == LUA_TSTRING) {
					strArgs += (size_t) lua_rawlen(lua, a);
				}
			}
		}
#endif
		trip = _luaQuotaPrecharge(lua, luaContext, flen / _LUAQ_WORK_CHARGE_DIVISOR + strArgs / _LUAQ_WORK_CHARGE_DIVISOR + 1);
		if (trip) {
			return trip;
		}
	}
	int nres = _luaQuotaCallOrig(lua, _LUAQ_ORIG_STRING_PACK);
	trip = _luaQuotaTimeTrip(lua, luaContext, false);
	if (trip) {
		return trip;
	}
	return nres;
}

/* string.unpack: the format walk plus the subject scan. */
static int _luaQuotaStringUnpack(lua_State* lua) {
	struct mScriptEngineContextLua* luaContext = lua_touserdata(lua, lua_upvalueindex(1));
	int trip = _luaQuotaTimeTrip(lua, luaContext, false);
	if (trip) {
		return trip;
	}
	size_t flen = 0;
	size_t slen = 0;
	const char* f = lua_tolstring(lua, 1, &flen);
	const char* s = lua_tolstring(lua, 2, &slen);
	if (f && s && luaContext->invokeDepth > 0) {
		trip = _luaQuotaPrecharge(lua, luaContext, (flen + slen) / _LUAQ_WORK_CHARGE_DIVISOR + 1);
		if (trip) {
			return trip;
		}
	}
	int nres = _luaQuotaCallOrig(lua, _LUAQ_ORIG_STRING_UNPACK);
	trip = _luaQuotaTimeTrip(lua, luaContext, false);
	if (trip) {
		return trip;
	}
	return nres;
}

/* string.packsize: the format walk only (repetition counts are a
 * single item; the size computation itself is O(format)). */
static int _luaQuotaStringPacksize(lua_State* lua) {
	struct mScriptEngineContextLua* luaContext = lua_touserdata(lua, lua_upvalueindex(1));
	int trip = _luaQuotaTimeTrip(lua, luaContext, false);
	if (trip) {
		return trip;
	}
	size_t flen = 0;
	const char* f = lua_tolstring(lua, 1, &flen);
	if (f && luaContext->invokeDepth > 0) {
		trip = _luaQuotaPrecharge(lua, luaContext, flen / _LUAQ_WORK_CHARGE_DIVISOR + 1);
		if (trip) {
			return trip;
		}
	}
	int nres = _luaQuotaCallOrig(lua, _LUAQ_ORIG_STRING_PACKSIZE);
	trip = _luaQuotaTimeTrip(lua, luaContext, false);
	if (trip) {
		return trip;
	}
	return nres;
}

/* table.sort: n*ceil(log2(n+1)) comparisons plus the memcmp-prefix
 * term (comparisons of default string elements compare byte by byte
 * through common prefixes — FIX6: for a real table the length is the
 * max over ALL elements, walking rawgeti/rawlen with an early stop
 * once the 256 clamp is reached; the old 3-element sample (1, n/2, n)
 * was evadable by putting short strings exactly at the sampled
 * indices and long common-prefix strings elsewhere, running the full
 * n*log2(n) x 256-byte memcmp work at a cmps-only charge. The walk is
 * O(n) C work, bounded so it cannot itself become the bypass: it is
 * skipped when the cmps charge alone already exhausts the remaining
 * budget (a sparse table with a huge rawlen border trips on cmps
 * without walking), skipped while unlimited (count-only), and capped
 * at 4M elements — beyond that the 256 clamp is assumed (cmps alone
 * is >88M there, past every default budget). Userdata-with-__len
 * tables (mGBA adapter objects) keep
 * the previous behavior — lua_rawgeti cannot see their elements, so
 * no length term is added there. A comparator function runs as VM
 * work on top (hook-counted), so it gets the same charge. */
static int _luaQuotaTableSort(lua_State* lua) {
	struct mScriptEngineContextLua* luaContext = lua_touserdata(lua, lua_upvalueindex(1));
	int trip = _luaQuotaTimeTrip(lua, luaContext, false);
	if (trip) {
		return trip;
	}
	bool compOk = lua_isnoneornil(lua, 2) || (lua_gettop(lua) >= 2 && lua_isfunction(lua, 2));
	size_t sortN = 0;
	if (compOk && luaContext->invokeDepth > 0 && _luaQTableLen(lua, 1, &sortN)) {
		uint64_t charge = 1;
#if LUA_VERSION_NUM >= 503
		size_t n = sortN;
		if (n >= 2) {
			int lg = 0;
			uint64_t cmps;
			size_t maxLen = 0;
			while (lg < 63 && (1ULL << lg) < (uint64_t) n + 1) {
				++lg; /* ceil(log2(n+1)) */
			}
			cmps = (uint64_t) n * (uint64_t) lg;
			if (lua_istable(lua, 1) && luaContext->instructionLimit
			    && cmps < _luaQuotaRemaining(luaContext)) {
				/* FIX6: walk ALL elements' lengths (early-stop at the
				 * 256 clamp, walk capped at 4M elements with the clamp
				 * assumed beyond — see the block comment) — the
				 * 3-element sample was evadable with short strings at
				 * exactly indices 1, n/2, n */
				lua_Integer walk;
				lua_Integer walkCap = n > 4194304 ? 4194304 : (lua_Integer) n;
				for (walk = 1; walk <= walkCap && maxLen < 256; ++walk) {
					lua_rawgeti(lua, 1, walk);
					if (lua_type(lua, -1) == LUA_TSTRING) {
						size_t l = (size_t) lua_rawlen(lua, -1);
						if (l > maxLen) {
							maxLen = l;
						}
					}
					lua_pop(lua, 1);
				}
				if ((size_t) walkCap < n && maxLen < 256) {
					maxLen = 256; /* unwalked tail: assume the clamp */
				}
			}
			if (maxLen > 256) {
				maxLen = 256;
			}
			charge = cmps + cmps * maxLen / _LUAQ_WORK_CHARGE_DIVISOR + 1;
		}
#else
		/* Lua 5.1/5.2 have no lua_rawlen: delegate with deadline
		 * checkpoints only. */
#endif
		trip = _luaQuotaPrecharge(lua, luaContext, charge);
		if (trip) {
			return trip;
		}
	}
	int nres = _luaQuotaCallOrig(lua, _LUAQ_ORIG_TABLE_SORT);
	trip = _luaQuotaTimeTrip(lua, luaContext, false);
	if (trip) {
		return trip;
	}
	return nres;
}

/* table.move: one geti/seti pair per element in [f, e] (counted with
 * lstrlib's overflow guard). */
static int _luaQuotaTableMove(lua_State* lua) {
	struct mScriptEngineContextLua* luaContext = lua_touserdata(lua, lua_upvalueindex(1));
	int trip = _luaQuotaTimeTrip(lua, luaContext, false);
	if (trip) {
		return trip;
	}
	bool nums = lua_isnumber(lua, 2) && lua_isnumber(lua, 3) && lua_isnumber(lua, 4);
	bool destOk = lua_isnoneornil(lua, 5) || (lua_gettop(lua) >= 5 && (lua_istable(lua, 5) || lua_isuserdata(lua, 5)));
	if ((lua_istable(lua, 1) || lua_isuserdata(lua, 1)) && nums && destOk && luaContext->invokeDepth > 0) {
		uint64_t count = 0;
#if LUA_VERSION_NUM >= 503
		{
			lua_Integer f = lua_tointeger(lua, 2);
			lua_Integer e = lua_tointeger(lua, 3);
			if (e >= f) {
				if (f > 0 || e < LUA_MAXINTEGER + f) {
					count = (uint64_t) (e - f) + 1;
				} else {
					count = _LUAQ_TERM_SAT; /* overflow: certainly over budget */
				}
			}
		}
#endif
		trip = _luaQuotaPrecharge(lua, luaContext, count + 1);
		if (trip) {
			return trip;
		}
	}
	int nres = _luaQuotaCallOrig(lua, _LUAQ_ORIG_TABLE_MOVE);
	trip = _luaQuotaTimeTrip(lua, luaContext, false);
	if (trip) {
		return trip;
	}
	return nres;
}

/* table.insert: append (charge 1) or pos-shift (rawlen+1-pos elements
 * moved up; pos validation like stock, so out-of-range positions
 * delegate to the original's own error). */
static int _luaQuotaTableInsert(lua_State* lua) {
	struct mScriptEngineContextLua* luaContext = lua_touserdata(lua, lua_upvalueindex(1));
	int trip = _luaQuotaTimeTrip(lua, luaContext, false);
	if (trip) {
		return trip;
	}
	int top = lua_gettop(lua);
	size_t insN = 0;
	bool shape = (top == 2 || (top == 3 && lua_isnumber(lua, 2))) && _luaQTableLen(lua, 1, &insN);
	if (shape && luaContext->invokeDepth > 0) {
		uint64_t charge = 1;
#if LUA_VERSION_NUM >= 503
		if (top == 3) {
			size_t n = insN;
			lua_Integer pos = lua_tointeger(lua, 2);
			if (pos >= 1 && pos <= (lua_Integer) n + 1) {
				charge = (uint64_t) ((lua_Integer) n + 1 - pos) + 1;
			}
		}
#endif
		trip = _luaQuotaPrecharge(lua, luaContext, charge);
		if (trip) {
			return trip;
		}
	}
	int nres = _luaQuotaCallOrig(lua, _LUAQ_ORIG_TABLE_INSERT);
	trip = _luaQuotaTimeTrip(lua, luaContext, false);
	if (trip) {
		return trip;
	}
	return nres;
}

/* table.remove: pos defaults to rawlen (stock), pos in [1, rawlen+1];
 * the shift moves rawlen-pos elements down. */
static int _luaQuotaTableRemove(lua_State* lua) {
	struct mScriptEngineContextLua* luaContext = lua_touserdata(lua, lua_upvalueindex(1));
	int trip = _luaQuotaTimeTrip(lua, luaContext, false);
	if (trip) {
		return trip;
	}
	size_t remN = 0;
	bool shape = (lua_isnoneornil(lua, 2) || (lua_gettop(lua) >= 2 && lua_isnumber(lua, 2))) && _luaQTableLen(lua, 1, &remN);
	if (shape && luaContext->invokeDepth > 0) {
		uint64_t charge = 1;
#if LUA_VERSION_NUM >= 503
		{
			size_t n = remN;
			if (!lua_isnoneornil(lua, 2)) {
				lua_Integer pos = lua_tointeger(lua, 2);
				if (pos >= 1 && pos <= (lua_Integer) n + 1 && pos <= (lua_Integer) n) {
					charge = (uint64_t) ((lua_Integer) n - pos) + 1;
				}
			}
		}
#endif
		trip = _luaQuotaPrecharge(lua, luaContext, charge);
		if (trip) {
			return trip;
		}
	}
	int nres = _luaQuotaCallOrig(lua, _LUAQ_ORIG_TABLE_REMOVE);
	trip = _luaQuotaTimeTrip(lua, luaContext, false);
	if (trip) {
		return trip;
	}
	return nres;
}

/* table.unpack: one pushed value per element in [i, j] (j defaults to
 * rawlen); huge ranges also hit the stack-growth allocator cap. */
static int _luaQuotaTableUnpack(lua_State* lua) {
	struct mScriptEngineContextLua* luaContext = lua_touserdata(lua, lua_upvalueindex(1));
	int trip = _luaQuotaTimeTrip(lua, luaContext, false);
	if (trip) {
		return trip;
	}
	int top = lua_gettop(lua);
	size_t unpN = 0;
	bool shape = (top < 2 || lua_isnoneornil(lua, 2) || lua_isnumber(lua, 2))
	    && (top < 3 || lua_isnoneornil(lua, 3) || lua_isnumber(lua, 3))
	    && _luaQTableLen(lua, 1, &unpN);
	if (shape && luaContext->invokeDepth > 0) {
		uint64_t range = 0;
#if LUA_VERSION_NUM >= 503
		{
			size_t n = unpN;
			lua_Integer i = top >= 2 && !lua_isnoneornil(lua, 2) ? lua_tointeger(lua, 2) : 1;
			lua_Integer e = top >= 3 && !lua_isnoneornil(lua, 3) ? lua_tointeger(lua, 3) : (lua_Integer) n;
			if (e >= i) {
				if (i > 0 || e < LUA_MAXINTEGER + i) {
					range = (uint64_t) (e - i) + 1;
				} else {
					range = _LUAQ_TERM_SAT;
				}
			}
		}
#endif
		trip = _luaQuotaPrecharge(lua, luaContext, range / 2);
		if (trip) {
			return trip;
		}
	}
	int nres = _luaQuotaCallOrig(lua, _LUAQ_ORIG_TABLE_UNPACK);
	trip = _luaQuotaTimeTrip(lua, luaContext, false);
	if (trip) {
		return trip;
	}
	return nres;
}

/* utf8.len/codepoint/offset all walk a string subject as their first
 * argument; the per-call work is linear in it (decoder + position
 * math). The utf8 table itself may be absent (pre-5.3 hosts, stripped
 * libraries) — installation is guarded in _luaQuotaInstallWrappers. */
static int _luaQuotaUtf8Subject(lua_State* lua, const char* origKey) {
	struct mScriptEngineContextLua* luaContext = lua_touserdata(lua, lua_upvalueindex(1));
	int trip = _luaQuotaTimeTrip(lua, luaContext, false);
	if (trip) {
		return trip;
	}
	size_t ls = 0;
	const char* s = lua_tolstring(lua, 1, &ls);
	if (s && luaContext->invokeDepth > 0) {
		trip = _luaQuotaPrecharge(lua, luaContext, ls / _LUAQ_WORK_CHARGE_DIVISOR + 1);
		if (trip) {
			return trip;
		}
	}
	int nres = _luaQuotaCallOrig(lua, origKey);
	trip = _luaQuotaTimeTrip(lua, luaContext, false);
	if (trip) {
		return trip;
	}
	return nres;
}

static int _luaQuotaUtf8Len(lua_State* lua) {
	return _luaQuotaUtf8Subject(lua, _LUAQ_ORIG_UTF8_LEN);
}

static int _luaQuotaUtf8Codepoint(lua_State* lua) {
	return _luaQuotaUtf8Subject(lua, _LUAQ_ORIG_UTF8_CODEPOINT);
}

static int _luaQuotaUtf8Offset(lua_State* lua) {
	return _luaQuotaUtf8Subject(lua, _LUAQ_ORIG_UTF8_OFFSET);
}

/* tonumber: only the string form walks bytes (a base conversion is
 * O(len); plain number arguments are O(1) and delegate uncharged). */
static int _luaQuotaTonumber(lua_State* lua) {
	struct mScriptEngineContextLua* luaContext = lua_touserdata(lua, lua_upvalueindex(1));
	int trip = _luaQuotaTimeTrip(lua, luaContext, false);
	if (trip) {
		return trip;
	}
	if (lua_type(lua, 1) == LUA_TSTRING && luaContext->invokeDepth > 0) {
		size_t ls = 0;
		lua_tolstring(lua, 1, &ls);
		trip = _luaQuotaPrecharge(lua, luaContext, ls / _LUAQ_WORK_CHARGE_DIVISOR + 1);
		if (trip) {
			return trip;
		}
	}
	int nres = _luaQuotaCallOrig(lua, _LUAQ_ORIG_TONUMBER);
	trip = _luaQuotaTimeTrip(lua, luaContext, false);
	if (trip) {
		return trip;
	}
	return nres;
}

/* rawequal: two strings compare byte-wise (up to the shorter length;
 * equal lengths memcmp the whole string) — everything else is an O(1)
 * pointer/number compare that delegates uncharged. */
static int _luaQuotaRawequal(lua_State* lua) {
	struct mScriptEngineContextLua* luaContext = lua_touserdata(lua, lua_upvalueindex(1));
	int trip = _luaQuotaTimeTrip(lua, luaContext, false);
	if (trip) {
		return trip;
	}
	if (lua_type(lua, 1) == LUA_TSTRING && lua_type(lua, 2) == LUA_TSTRING && luaContext->invokeDepth > 0) {
		size_t l1 = 0;
		size_t l2 = 0;
		lua_tolstring(lua, 1, &l1);
		lua_tolstring(lua, 2, &l2);
		uint64_t m = l1 < l2 ? l1 : l2;
		trip = _luaQuotaPrecharge(lua, luaContext, m / _LUAQ_WORK_CHARGE_DIVISOR + 1);
		if (trip) {
			return trip;
		}
	}
	int nres = _luaQuotaCallOrig(lua, _LUAQ_ORIG_RAWEQUAL);
	trip = _luaQuotaTimeTrip(lua, luaContext, false);
	if (trip) {
		return trip;
	}
	return nres;
}

/* Stash t[name] in the registry under `regKey` (the originals are only
 * reachable from C). Returns true — and stashes — only when the field
 * actually holds a function, so absent library functions (table.move
 * before 5.3, a stripped utf8, host removals) keep their exact
 * "attempt to call a nil value" behavior instead of growing a wrapper. */
static bool _luaQuotaStash(lua_State* lua, int tableIdx, const char* name, const char* regKey) {
	bool isfn;
	lua_getfield(lua, tableIdx, name);
	isfn = lua_isfunction(lua, -1) != 0;
	if (isfn) {
		lua_setfield(lua, LUA_REGISTRYINDEX, regKey);
	} else {
		lua_pop(lua, 1);
	}
	return isfn;
}

/* Stash a global (same contract as _luaQuotaStash). */
static bool _luaQuotaStashGlobal(lua_State* lua, const char* name, const char* regKey) {
	bool isfn;
	lua_getglobal(lua, name);
	isfn = lua_isfunction(lua, -1) != 0;
	if (isfn) {
		lua_setfield(lua, LUA_REGISTRYINDEX, regKey);
	} else {
		lua_pop(lua, 1);
	}
	return isfn;
}

/* Install `wrapper` as t[name] (the stashed original stays in the
 * registry); the engine context rides as upvalue 1, like every
 * wrapper. Only called for fields whose original was stashed. */
static void _luaQuotaInstall(lua_State* lua, int tableIdx, const char* name, lua_CFunction wrapper, struct mScriptEngineContextLua* luaContext) {
	lua_pushlightuserdata(lua, luaContext);
	lua_pushcclosure(lua, wrapper, 1);
	lua_setfield(lua, tableIdx, name);
}

static void _luaQuotaInstallWrappers(struct mScriptEngineContextLua* luaContext) {
	lua_State* lua = luaContext->lua;
	/* Stash the originals in the registry before replacing anything. */
	lua_getglobal(lua, "pcall");
	lua_setfield(lua, LUA_REGISTRYINDEX, _LUAQ_ORIG_PCALL);
	lua_getglobal(lua, "xpcall");
	lua_setfield(lua, LUA_REGISTRYINDEX, _LUAQ_ORIG_XPCALL);

	lua_getglobal(lua, "coroutine");
	if (lua_istable(lua, -1)) {
		int co = lua_gettop(lua);
		bool wrapIsFn = false;
		_luaQuotaStash(lua, co, "create", _LUAQ_ORIG_CO_CREATE);
		_luaQuotaStash(lua, co, "resume", _LUAQ_ORIG_CO_RESUME);
		/* coroutine.wrap is reimplemented (adapted lcorolib), not
		 * delegated: only wrap when the field actually held a function */
		lua_getfield(lua, co, "wrap");
		wrapIsFn = lua_isfunction(lua, -1) != 0;
		lua_pop(lua, 1);
		if (wrapIsFn) {
			lua_pushlightuserdata(lua, luaContext);
			lua_pushcclosure(lua, _luaQuotaCoWrap, 1);
			lua_setfield(lua, co, "wrap");
		}
	}
	lua_pop(lua, 1);

	lua_getglobal(lua, "collectgarbage");
	lua_setfield(lua, LUA_REGISTRYINDEX, _LUAQ_ORIG_COLLECTGARBAGE);

	bool strOk[_LUAQ_STRING_WRAPPERS] = { false };
	static const char* const strNames[_LUAQ_STRING_WRAPPERS] = {
		"rep", "find", "match", "gmatch", "gsub", "format",
		"byte", "pack", "unpack", "packsize"
	};
	static const char* const strKeys[_LUAQ_STRING_WRAPPERS] = {
		_LUAQ_ORIG_STRING_REP, _LUAQ_ORIG_STRING_FIND, _LUAQ_ORIG_STRING_MATCH,
		_LUAQ_ORIG_STRING_GMATCH, _LUAQ_ORIG_STRING_GSUB, _LUAQ_ORIG_STRING_FORMAT,
		_LUAQ_ORIG_STRING_BYTE, _LUAQ_ORIG_STRING_PACK, _LUAQ_ORIG_STRING_UNPACK,
		_LUAQ_ORIG_STRING_PACKSIZE
	};
	static const lua_CFunction strWrappers[_LUAQ_STRING_WRAPPERS] = {
		_luaQuotaStringRep, _luaQuotaStringFind, _luaQuotaStringMatch,
		_luaQuotaStringGmatch, _luaQuotaStringGsub, _luaQuotaStringFormat,
		_luaQuotaStringByte, _luaQuotaStringPack, _luaQuotaStringUnpack,
		_luaQuotaStringPacksize
	};
	lua_getglobal(lua, "string");
	if (lua_istable(lua, -1)) {
		int st = lua_gettop(lua);
		int i;
		for (i = 0; i < _LUAQ_STRING_WRAPPERS; ++i) {
			strOk[i] = _luaQuotaStash(lua, st, strNames[i], strKeys[i]);
		}
		for (i = 0; i < _LUAQ_STRING_WRAPPERS; ++i) {
			if (strOk[i]) {
				_luaQuotaInstall(lua, st, strNames[i], strWrappers[i], luaContext);
			}
		}
	}
	lua_pop(lua, 1);

	bool tblOk[_LUAQ_TABLE_WRAPPERS] = { false };
	static const char* const tblNames[_LUAQ_TABLE_WRAPPERS] = {
		"concat", "sort", "move", "insert", "remove", "unpack"
	};
	static const char* const tblKeys[_LUAQ_TABLE_WRAPPERS] = {
		_LUAQ_ORIG_TABLE_CONCAT, _LUAQ_ORIG_TABLE_SORT, _LUAQ_ORIG_TABLE_MOVE,
		_LUAQ_ORIG_TABLE_INSERT, _LUAQ_ORIG_TABLE_REMOVE, _LUAQ_ORIG_TABLE_UNPACK
	};
	static const lua_CFunction tblWrappers[_LUAQ_TABLE_WRAPPERS] = {
		_luaQuotaTableConcat, _luaQuotaTableSort, _luaQuotaTableMove,
		_luaQuotaTableInsert, _luaQuotaTableRemove, _luaQuotaTableUnpack
	};
	lua_getglobal(lua, "table");
	if (lua_istable(lua, -1)) {
		int tb = lua_gettop(lua);
		int i;
		for (i = 0; i < _LUAQ_TABLE_WRAPPERS; ++i) {
			tblOk[i] = _luaQuotaStash(lua, tb, tblNames[i], tblKeys[i]);
		}
		for (i = 0; i < _LUAQ_TABLE_WRAPPERS; ++i) {
			if (tblOk[i]) {
				_luaQuotaInstall(lua, tb, tblNames[i], tblWrappers[i], luaContext);
			}
		}
	}
	lua_pop(lua, 1);

	/* The utf8 library exists from Lua 5.3 and may additionally be
	 * stripped by a host: guarded, so its absence changes nothing. */
	bool u8Len = false, u8Code = false, u8Offset = false;
	lua_getglobal(lua, "utf8");
	if (lua_istable(lua, -1)) {
		int u8 = lua_gettop(lua);
		u8Len = _luaQuotaStash(lua, u8, "len", _LUAQ_ORIG_UTF8_LEN);
		u8Code = _luaQuotaStash(lua, u8, "codepoint", _LUAQ_ORIG_UTF8_CODEPOINT);
		u8Offset = _luaQuotaStash(lua, u8, "offset", _LUAQ_ORIG_UTF8_OFFSET);
		if (u8Len) {
			_luaQuotaInstall(lua, u8, "len", _luaQuotaUtf8Len, luaContext);
		}
		if (u8Code) {
			_luaQuotaInstall(lua, u8, "codepoint", _luaQuotaUtf8Codepoint, luaContext);
		}
		if (u8Offset) {
			_luaQuotaInstall(lua, u8, "offset", _luaQuotaUtf8Offset, luaContext);
		}
	}
	lua_pop(lua, 1);

	bool tonOk = _luaQuotaStashGlobal(lua, "tonumber", _LUAQ_ORIG_TONUMBER);
	bool rawOk = _luaQuotaStashGlobal(lua, "rawequal", _LUAQ_ORIG_RAWEQUAL);

	/* Replace the anti-bypass globals. */
	lua_pushlightuserdata(lua, luaContext);
	lua_pushcclosure(lua, _luaQuotaPcall, 1);
	lua_setglobal(lua, "pcall");

	lua_pushlightuserdata(lua, luaContext);
	lua_pushcclosure(lua, _luaQuotaXpcall, 1);
	lua_setglobal(lua, "xpcall");

	lua_pushlightuserdata(lua, luaContext);
	lua_pushcclosure(lua, _luaQuotaCollectgarbage, 1);
	lua_setglobal(lua, "collectgarbage");

	if (tonOk) {
		lua_pushlightuserdata(lua, luaContext);
		lua_pushcclosure(lua, _luaQuotaTonumber, 1);
		lua_setglobal(lua, "tonumber");
	}
	if (rawOk) {
		lua_pushlightuserdata(lua, luaContext);
		lua_pushcclosure(lua, _luaQuotaRawequal, 1);
		lua_setglobal(lua, "rawequal");
	}

	lua_getglobal(lua, "coroutine");
	if (lua_istable(lua, -1)) {
		int co = lua_gettop(lua);
		if (lua_getfield(lua, LUA_REGISTRYINDEX, _LUAQ_ORIG_CO_RESUME) == LUA_TFUNCTION) {
			lua_pop(lua, 1);
			_luaQuotaInstall(lua, co, "resume", _luaQuotaCoResume, luaContext);
		} else {
			lua_pop(lua, 1);
		}
		if (lua_getfield(lua, LUA_REGISTRYINDEX, _LUAQ_ORIG_CO_CREATE) == LUA_TFUNCTION) {
			lua_pop(lua, 1);
			_luaQuotaInstall(lua, co, "create", _luaQuotaCoCreate, luaContext);
		} else {
			lua_pop(lua, 1);
		}
	}
	lua_pop(lua, 1);
}

struct mScriptEngineContext* _luaCreate(struct mScriptEngine2* engine, struct mScriptContext* context) {
	struct mScriptEngineContextLua* luaContext = calloc(1, sizeof(*luaContext));
	luaContext->d = (struct mScriptEngineContext) {
		.context = context,
		.engine = engine,
		.destroy = _luaDestroy,
		.isScript = _luaIsScript,
		.getGlobal = _luaGetGlobal,
		.setGlobal = _luaSetGlobal,
		.rootScope = _luaRootScope,
		.load = _luaLoad,
		.run = _luaRun,
		.getError = _luaGetError
	};
	/* Family Mode defaults: finite and generous (see lua.h). Must be set
	 * before lua_newstate, which allocates through _luaQuotaAlloc. */
	luaContext->instructionLimit = mSCRIPT_LUA_DEFAULT_INSTRUCTION_LIMIT;
	/* Effective per-invocation limit for any charging that happens before
	 * the first external entry derives it (host setup never charges;
	 * this just keeps the two fields consistent from the start). */
	luaContext->invocationLimit = mSCRIPT_LUA_DEFAULT_INSTRUCTION_LIMIT;
	luaContext->memoryLimit = mSCRIPT_LUA_DEFAULT_MEMORY_LIMIT;
	luaContext->lua = lua_newstate(_luaQuotaAlloc, luaContext);
	if (!luaContext->lua) {
		free(luaContext);
		return NULL;
	}
	luaContext->func = -1;

	/* Count hook on the main thread, ALWAYS armed — including while the
	 * quota is disabled (limit 0 counts without tripping) — so a
	 * SetQuota(0) -> create coroutine -> re-enable sequence cannot leave
	 * threads running unhooked (coroutine threads get theirs in
	 * _luaQuotaCoCreate/_luaQuotaCoWrap). Host-side setup below runs at
	 * invokeDepth 0, where the hook counts nothing and never trips. */
	lua_sethook(luaContext->lua, _luaQuotaHook, LUA_MASKCOUNT, mSCRIPT_LUA_HOOK_INTERVAL);

	luaL_openlibs(luaContext->lua);

	/* Permanent registry key so quota hooks on any thread (including
	 * coroutines) can find the engine context. */
	lua_pushliteral(luaContext->lua, "mQCtx");
	lua_pushlightuserdata(luaContext->lua, luaContext);
	lua_rawset(luaContext->lua, LUA_REGISTRYINDEX);

	/* Pin the quota error literals in the registry: raising a quota error
	 * from the count hook or after an allocator denial must never allocate
	 * (the allocator denies growth once the sticky trip flag is set). The
	 * pinned STRING OBJECTS are fetched by key (a raw registry lookup) —
	 * note Lua never deduplicates *long* strings (>40 bytes), so pushing
	 * these texts as literals would create a new string object on every
	 * raise, which the quota allocator would deny. */
	lua_pushliteral(luaContext->lua, "MGS_QUOTA: instruction limit exceeded");
	lua_setfield(luaContext->lua, LUA_REGISTRYINDEX, "mQMsgInstr");
	lua_pushliteral(luaContext->lua, "MGS_QUOTA: instruction limit exceeded (time budget)");
	lua_setfield(luaContext->lua, LUA_REGISTRYINDEX, "mQMsgTime");
	lua_pushliteral(luaContext->lua, "MGS_QUOTA: instruction limit exceeded (callback batch exhausted)");
	lua_setfield(luaContext->lua, LUA_REGISTRYINDEX, "mQMsgBatch");
	lua_pushliteral(luaContext->lua, "MGS_QUOTA: instruction limit exceeded (work budget)");
	lua_setfield(luaContext->lua, LUA_REGISTRYINDEX, "mQMsgWork");

	/* Invocation-machinery registry slots, seeded with FALSE at depth 0.
	 * A nil value would remove the key entirely (Lua tables hold no
	 * nil-valued entries), the key string would lose its only reference,
	 * and the next GC — including the EMERGENCY GC Lua runs when an
	 * allocation is denied — would collect it; every later
	 * pushliteral/getfield with that key would then CREATE a new string,
	 * an allocation at invocation entry that sits outside the protected
	 * call and panics the host under a small work budget. Seeding FALSE
	 * and always writing non-nil values keeps the entries (and their key
	 * strings) alive forever, so the per-invocation set/clear pairs below
	 * only ever replace existing slots: zero allocations. mInvThunk is
	 * the ONE permanent protected-invocation closure; the per-invocation
	 * state travels through the mInvFunc/mInvFrame slots. */
	lua_pushliteral(luaContext->lua, "mCtx");
	lua_pushboolean(luaContext->lua, false);
	lua_rawset(luaContext->lua, LUA_REGISTRYINDEX);
	lua_pushliteral(luaContext->lua, "mInvFrame");
	lua_pushboolean(luaContext->lua, false);
	lua_rawset(luaContext->lua, LUA_REGISTRYINDEX);
	lua_pushliteral(luaContext->lua, "mInvFunc");
	lua_pushboolean(luaContext->lua, false);
	lua_rawset(luaContext->lua, LUA_REGISTRYINDEX);
	lua_pushlightuserdata(luaContext->lua, luaContext);
	lua_pushcclosure(luaContext->lua, _luaInvokeProtected, 1);
	lua_setfield(luaContext->lua, LUA_REGISTRYINDEX, "mInvThunk");

	/* Replace pcall/xpcall/coroutine.resume/create/wrap, the baseline
	 * globals tonumber/rawequal, and the heavy-C library family
	 * (collectgarbage, string.rep/find/match/gmatch/gsub/format/byte/
	 * pack/unpack/packsize, table.concat/sort/move/insert/remove/unpack,
	 * utf8.len/codepoint/offset) with quota-aware wrappers before any
	 * script (or socket prelude) code can run. */
	_luaQuotaInstallWrappers(luaContext);

	_luaNewMetatable(luaContext->lua, "mSTStruct", _mSTStruct);
	_luaNewMetatable(luaContext->lua, "mSTTable", _mSTTable);
	_luaNewMetatable(luaContext->lua, "mSTList", _mSTList);

	lua_getglobal(luaContext->lua, "require");
	luaContext->require = luaL_ref(luaContext->lua, LUA_REGISTRYINDEX);

#if LUA_VERSION_NUM < 503
	lua_pushcfunction(luaContext->lua, _luaIpairs);
	lua_setglobal(luaContext->lua, "ipairs");

	lua_pushcfunction(luaContext->lua, _luaPairs);
	lua_setglobal(luaContext->lua, "pairs");
#endif

	lua_pushliteral(luaContext->lua, "log");
	lua_pushcclosure(luaContext->lua, _luaPrintShim, 1);
	lua_setglobal(luaContext->lua, "print");

	lua_pushliteral(luaContext->lua, "warn");
	lua_pushcclosure(luaContext->lua, _luaPrintShim, 1);
	lua_setglobal(luaContext->lua, "warn");

	/* (The count hook was armed before luaL_openlibs — see above.) */

	HashTableInit(&luaContext->d.docroot, 0, (void (*)(void*)) mScriptValueDeref);

	int status = luaL_dostring(luaContext->lua, _socketLuaSource);
	if (status) {
		mLOG(SCRIPT, ERROR, "Error in dostring while initializing sockets: %s\n", lua_tostring(luaContext->lua, -1));
		lua_pop(luaContext->lua, 1);
	} else {
		struct mScriptValue* errors = mScriptValueAlloc(mSCRIPT_TYPE_MS_TABLE);
		int i;
		lua_getglobal(luaContext->lua, "socket");
		lua_getfield(luaContext->lua, -1, "ERRORS");
		for (i = 0; i < _mScriptSocketNumErrors; i++) {
			const struct _mScriptSocketError* err = &_mScriptSocketErrors[i];
			lua_pushinteger(luaContext->lua, err->err);
			if (err->message) {
				lua_pushstring(luaContext->lua, err->message);
				struct mScriptValue* key = mScriptValueAlloc(mSCRIPT_TYPE_MS_S32);
				key->value.s32 = err->err;
				struct mScriptValue* message = mScriptStringCreateFromASCII(err->message);
				mScriptTableInsert(errors, key, message);
				mScriptValueDeref(key);
				mScriptValueDeref(message);
			} else {
				lua_pushnil(luaContext->lua);
			}
			lua_settable(luaContext->lua, -3);
		}
		lua_pop(luaContext->lua, 2);

		mScriptEngineExportDocNamespace(&luaContext->d, "socket", (struct mScriptKVPair[]) {
			mSCRIPT_KV_PAIR(ERRORS, errors),
			mSCRIPT_KV_PAIR(tcp, mSCRIPT_VALUE_DOC_FUNCTION(socket_tcp)),
			mSCRIPT_KV_PAIR(bind, mSCRIPT_VALUE_DOC_FUNCTION(socket_bind)),
			mSCRIPT_KV_PAIR(connect, mSCRIPT_VALUE_DOC_FUNCTION(socket_connect)),
			mSCRIPT_KV_SENTINEL
		});
		mScriptEngineSetDocstring(&luaContext->d, "socket", "A basic TCP socket library");
		mScriptEngineSetDocstring(&luaContext->d, "socket.ERRORS",
			"Error strings corresponding to the C.SOCKERR error codes, indexed both by name and by value");
		mScriptEngineSetDocstring(&luaContext->d, "socket.tcp",
			"Create a new TCP socket, for use with either " LUA_NAME "::struct::socket.bind or " LUA_NAME "::struct::socket.connect later");
		mScriptEngineSetDocstring(&luaContext->d, "socket.bind",
			"Create and bind a new socket to a specific interface and port. "
			"Use `nil` for `address` to bind to all interfaces");
		mScriptEngineSetDocstring(&luaContext->d, "socket.connect",
			"Create and return a new TCP socket with a connection to the specified address and port.\n\n"
			"**Caution:** This is a blocking call. The emulator will not respond until "
			"the connection either succeeds or fails");
	}

	mScriptEngineExportDocNamespace(&luaContext->d, "script", (struct mScriptKVPair[]) {
		mSCRIPT_KV_PAIR(dir, mScriptStringCreateFromASCII("/")),
		mSCRIPT_KV_PAIR(path, mScriptStringCreateFromASCII("/lua")),
		mSCRIPT_KV_SENTINEL
	});

	mScriptEngineSetDocstring(&luaContext->d, "script", "Information about the currently loaded script");
	mScriptEngineSetDocstring(&luaContext->d, "script.dir", "The path to the directory containing the script");
	mScriptEngineSetDocstring(&luaContext->d, "script.path", "The path of the current script file");

	return &luaContext->d;
}

void _luaDestroy(struct mScriptEngineContext* ctx) {
	struct mScriptEngineContextLua* luaContext = (struct mScriptEngineContextLua*) ctx;
	if (luaContext->lastError) {
		free(luaContext->lastError);
		luaContext->lastError = NULL;
	}
	if (luaContext->lastLoggedError) {
		free(luaContext->lastLoggedError);
		luaContext->lastLoggedError = NULL;
	}
	if (luaContext->func > 0) {
		luaL_unref(luaContext->lua, LUA_REGISTRYINDEX, luaContext->func);
	}
	if (luaContext->require > 0) {
		luaL_unref(luaContext->lua, LUA_REGISTRYINDEX, luaContext->require);
	}
	lua_close(luaContext->lua);

	HashTableDeinit(&luaContext->d.docroot);
	free(luaContext);
}

bool _luaIsScript(struct mScriptEngineContext* ctx, const char* name, struct VFile* vf) {
	UNUSED(ctx);
	UNUSED(vf);
	if (!name) {
		return false;
	}
	return endswith(name, ".lua");
}

struct mScriptValue* _luaGetGlobal(struct mScriptEngineContext* ctx, const char* name) {
	struct mScriptEngineContextLua* luaContext = (struct mScriptEngineContextLua*) ctx;
	lua_getglobal(luaContext->lua, name);
	return _luaCoerce(luaContext, luaContext->lua, true);
}

bool _luaSetGlobal(struct mScriptEngineContext* ctx, const char* name, struct mScriptValue* value) {
	struct mScriptEngineContextLua* luaContext = (struct mScriptEngineContextLua*) ctx;
	if (!value) {
		lua_pushnil(luaContext->lua);
	} else if (!_luaWrap(luaContext, luaContext->lua, value)) {
		return false;
	}
	lua_setglobal(luaContext->lua, name);
	return true;
}

struct mScriptValue* _luaRootScope(struct mScriptEngineContext* ctx) {
	struct mScriptEngineContextLua* luaContext = (struct mScriptEngineContextLua*) ctx;

	struct mScriptValue* list = mScriptValueAlloc(mSCRIPT_TYPE_MS_LIST);
	lua_pushglobaltable(luaContext->lua);
	lua_pushnil(luaContext->lua);
	while (lua_next(luaContext->lua, -2) != 0) {
		struct mScriptValue* key;

		lua_pop(luaContext->lua, 1);
		key = _luaCoerce(luaContext, luaContext->lua, false);
		mScriptValueWrap(key, mScriptListAppend(list->value.list));
		mScriptValueRef(key);
		mScriptContextFillPool(luaContext->d.context, key);
	}
	lua_pop(luaContext->lua, 1);

	return list;
}

struct mScriptValue* _luaCoerceFunction(struct mScriptEngineContextLua* luaContext, lua_State* lua) {
	struct mScriptValue* value = mScriptValueAlloc(&mSTLuaFunc);
	struct mScriptFunction* fn = calloc(1, sizeof(*fn));
	struct mScriptEngineContextLuaRef* ref = calloc(1, sizeof(*ref));
	fn->call = _luaCall;
	fn->context = ref;
	ref->context = luaContext;
	ref->ref = luaL_ref(lua, LUA_REGISTRYINDEX);
	value->value.opaque = fn;
	return value;
}

struct mScriptValue* _luaCoerceTable(struct mScriptEngineContextLua* luaContext, lua_State* lua, struct Table* markedObjects) {
	struct mScriptValue* table = mScriptValueAlloc(mSCRIPT_TYPE_MS_TABLE);
	bool isList = true;

	lua_pushnil(lua);

	const void* tablePointer;
	while (lua_next(lua, -2) != 0) {
		struct mScriptValue* value = NULL;
		int type = lua_type(lua, -1);
		switch (type) {
		case LUA_TNUMBER:
		case LUA_TBOOLEAN:
		case LUA_TSTRING:
		case LUA_TFUNCTION:
			value = _luaCoerce(luaContext, lua, true);
			break;
		case LUA_TTABLE:
			tablePointer = lua_topointer(lua, -1);
			// Ensure this table doesn't contain any cycles
			if (!HashTableLookupBinary(markedObjects, &tablePointer, sizeof(tablePointer))) {
				HashTableInsertBinary(markedObjects, &tablePointer, sizeof(tablePointer), (void*) tablePointer);
				value = _luaCoerceTable(luaContext, lua, markedObjects);
			}
		default:
			break;
		}
		if (!value) {
			lua_pop(lua, type == LUA_TTABLE ? 2 : 3);
			mScriptValueDeref(table);
			return NULL;
		}

		struct mScriptValue* key = NULL;
		type = lua_type(lua, -1);
		switch (type) {
		case LUA_TBOOLEAN:
		case LUA_TSTRING:
			isList = false;
			// Fall through
		case LUA_TNUMBER:
			key = _luaCoerce(luaContext, lua, false);
			break;
		default:
			// Limit keys to hashable types
			break;
		}

		if (!key) {
			lua_pop(lua, 2);
			mScriptValueDeref(table);
			return false;
		}
		mScriptTableInsert(table, key, value);
		mScriptValueDeref(key);
		mScriptValueDeref(value);
	}
	lua_pop(lua, 1);

	size_t len = mScriptTableSize(table);
	if (!isList || !len) {
		return table;
	}

	struct mScriptValue* list = mScriptValueAlloc(mSCRIPT_TYPE_MS_LIST);
	size_t i;
	for (i = 1; i <= len; ++i) {
		struct mScriptValue* value = mScriptTableLookup(table, &mSCRIPT_MAKE_S64(i));
		if (!value) {
			mScriptValueDeref(list);
			return table;
		}
		mScriptValueWrap(value, mScriptListAppend(list->value.list));
	}
	if (i != len + 1) {
		mScriptValueDeref(list);
		return table;
	}
	for (i = 0; i < mScriptListSize(list->value.list); ++i) {
		struct mScriptValue* value = mScriptListGetPointer(list->value.list, i);
		if (value->type->base != mSCRIPT_TYPE_WRAPPER) {
			continue;
		}
		value = mScriptValueUnwrap(value);
		mScriptValueRef(value);
	}
	mScriptValueDeref(table);
	return list;
}

struct mScriptValue* _luaCoerce(struct mScriptEngineContextLua* luaContext, lua_State* lua, bool pop) {
	if (lua_isnone(lua, -1)) {
		lua_pop(lua, 1);
		return NULL;
	}

	size_t size;
	const void* buffer;
	struct Table markedObjects;
	struct mScriptValue* value = NULL;
	switch (lua_type(lua, -1)) {
	case LUA_TNIL:
		value = &mScriptValueNull;
		break;
	case LUA_TNUMBER:
#if LUA_VERSION_NUM >= 503
		if (lua_isinteger(lua, -1)) {
			value = mScriptValueAlloc(mSCRIPT_TYPE_MS_S64);
			value->value.s64 = lua_tointeger(lua, -1);
			break;
		}
#endif
		value = mScriptValueAlloc(mSCRIPT_TYPE_MS_F64);
		value->value.f64 = lua_tonumber(lua, -1);
		break;
	case LUA_TBOOLEAN:
		value = mScriptValueAlloc(mSCRIPT_TYPE_MS_BOOL);
		value->value.u32 = lua_toboolean(lua, -1);
		break;
	case LUA_TSTRING:
		buffer = lua_tolstring(lua, -1, &size);
		value = mScriptStringCreateFromBytes(buffer, size);
		break;
	case LUA_TFUNCTION:
		// This function pops the value internally via luaL_ref
		if (!pop) {
			break;
		}
		return _luaCoerceFunction(luaContext, lua);
	case LUA_TTABLE:
		// This function pops the value internally
		if (!pop) {
			break;
		}
		HashTableInit(&markedObjects, 0, NULL);
		value = _luaCoerceTable(luaContext, lua, &markedObjects);
		HashTableDeinit(&markedObjects);
		return value;
	case LUA_TUSERDATA:
		if (!lua_getmetatable(lua, -1)) {
			break;
		}
		luaL_getmetatable(lua, "mSTStruct");
		if (!lua_rawequal(lua, -1, -2)) {
			lua_pop(lua, 1);
			luaL_getmetatable(lua, "mSTList");
			if (!lua_rawequal(lua, -1, -2)) {
				lua_pop(lua, 1);
				luaL_getmetatable(lua, "mSTTable");
				if (!lua_rawequal(lua, -1, -2)) {
					lua_pop(lua, 2);
					break;
				}
			}
		}
		lua_pop(lua, 2);
		value = lua_touserdata(lua, -1);
		value = mScriptContextAccessWeakref(luaContext->d.context, value);
		if (value->type->base == mSCRIPT_TYPE_WRAPPER) {
			value = mScriptValueUnwrap(value);
		}
		if (value) {
			mScriptValueRef(value);
		}
		break;
	}
	if (pop) {
		lua_pop(lua, 1);
	}
	return value;
}

bool _luaWrap(struct mScriptEngineContextLua* luaContext, lua_State* lua, struct mScriptValue* value) {
	if (!value) {
		lua_pushnil(lua);
		return true;
	}
	uint32_t weakref;
	bool needsWeakref = false;
	if (value->type->base == mSCRIPT_TYPE_WRAPPER) {
		value = mScriptValueUnwrap(value);
		if (!value) {
			lua_pushnil(lua);
			return true;
		}
		mScriptContextFillPool(luaContext->d.context, value);
	}
	struct mScriptValue derefPtr;
	if (value->type->base == mSCRIPT_TYPE_OPAQUE) {
		if (!value->type->details.type) {
			return false;
		}
		mScriptValueFollowPointer(value, &derefPtr);
		switch (derefPtr.type->base) {
		case mSCRIPT_TYPE_VOID:
		case mSCRIPT_TYPE_SINT:
		case mSCRIPT_TYPE_UINT:
		case mSCRIPT_TYPE_FLOAT:
			value = &derefPtr;
			break;
		case mSCRIPT_TYPE_OBJECT:
			value = mScriptValueAlloc(derefPtr.type);
			value->value.opaque = derefPtr.value.opaque;
			weakref = mScriptContextSetWeakref(luaContext->d.context, value);
			needsWeakref = true;
			mScriptContextDisownWeakref(luaContext->d.context, weakref);
			mScriptValueDeref(value);
			break;
		default:
			return false;
		}
	}
	if (value->type == mSCRIPT_TYPE_MS_WEAKREF) {
		weakref = value->value.u32;
		value = mScriptContextAccessWeakref(luaContext->d.context, value);
		if (!value) {
			lua_pushnil(lua);
			return true;
		}
		needsWeakref = true;
	}
	bool ok = true;
	struct mScriptValue* newValue;
	switch (value->type->base) {
	case mSCRIPT_TYPE_VOID:
		lua_pushnil(lua);
		break;
	case mSCRIPT_TYPE_SINT:
		if (value->type->size <= 4) {
			lua_pushinteger(lua, value->value.s32);
		} else if (value->type->size == 8) {
			lua_pushinteger(lua, value->value.s64);
		} else {
			ok = false;
		}
		break;
	case mSCRIPT_TYPE_UINT:
		if (value->type == mSCRIPT_TYPE_MS_BOOL) {
			lua_pushboolean(lua, !!value->value.u32);
		} else if (value->type->size <= 4) {
			lua_pushinteger(lua, value->value.u32);
		} else if (value->type->size == 8) {
			lua_pushinteger(lua, value->value.u64);
		} else {
			ok = false;
		}
		break;
	case mSCRIPT_TYPE_FLOAT:
		if (value->type->size == 4) {
			lua_pushnumber(lua, value->value.f32);
		} else if (value->type->size == 8) {
			lua_pushnumber(lua, value->value.f64);
		} else {
			ok = false;
		}
		break;
	case mSCRIPT_TYPE_STRING:
		if (!value->value.string) {
			lua_pushnil(lua);
			break;
		}
		if (value->type == mSCRIPT_TYPE_MS_STR) {
			lua_pushlstring(lua, value->value.string->buffer, value->value.string->size);
			break;
		}
		if (value->type == mSCRIPT_TYPE_MS_CHARP) {
			lua_pushstring(lua, value->value.copaque);
			break;
		}
		ok = false;
		break;
	case mSCRIPT_TYPE_LIST:
		newValue = lua_newuserdata(lua, sizeof(*newValue));
		if (needsWeakref) {
			*newValue = mSCRIPT_MAKE(WEAKREF, weakref);
		} else {
			mScriptValueRef(value);
			mScriptValueWrap(value, newValue);
		}
		lua_getfield(lua, LUA_REGISTRYINDEX, "mSTList");
		lua_setmetatable(lua, -2);
		break;
	case mSCRIPT_TYPE_TABLE:
		newValue = lua_newuserdata(lua, sizeof(*newValue));
		if (needsWeakref) {
			*newValue = mSCRIPT_MAKE(WEAKREF, weakref);
		} else {
			mScriptValueRef(value);
			mScriptValueWrap(value, newValue);
		}
		lua_getfield(lua, LUA_REGISTRYINDEX, "mSTTable");
		lua_setmetatable(lua, -2);
		break;
	case mSCRIPT_TYPE_FUNCTION:
		newValue = lua_newuserdata(lua, sizeof(*newValue));
		newValue->type = value->type;
		newValue->refs = mSCRIPT_VALUE_UNREF;
		newValue->type->alloc(newValue);
		lua_pushcclosure(lua, _luaThunk, 1);
		break;
	case mSCRIPT_TYPE_OBJECT:
		if (!value->value.opaque) {
			lua_pushnil(lua);
			break;
		}
		newValue = lua_newuserdata(lua, sizeof(*newValue));
		if (needsWeakref) {
			*newValue = mSCRIPT_MAKE(WEAKREF, weakref);
		} else {
			mScriptValueRef(value);
			mScriptValueWrap(value, newValue);
		}
		lua_getfield(lua, LUA_REGISTRYINDEX, "mSTStruct");
		lua_setmetatable(lua, -2);
		break;
	default:
		ok = false;
		break;
	}

	return ok;
}

#define LUA_BLOCKSIZE 0x1000
struct mScriptEngineLuaReader {
	struct VFile* vf;
	char block[LUA_BLOCKSIZE];
};

static const char* _reader(lua_State* lua, void* context, size_t* size) {
	UNUSED(lua);
	struct mScriptEngineLuaReader* reader = context;
	ssize_t s = reader->vf->read(reader->vf, reader->block, sizeof(reader->block));
	if (s < 0) {
		return NULL;
	}
	*size = s;
	return reader->block;
}

void _luaError(struct mScriptEngineContextLua* luaContext) {
	if (!luaContext->lastError) {
		return;
	}
	if (luaContext->lastLoggedError && strcmp(luaContext->lastLoggedError, luaContext->lastError) == 0) {
		/* Consecutive identical errors are reported once (a looping callback
		 * that fails the same way every frame would otherwise spam the log);
		 * errorCount still tracks every occurrence. */
		++luaContext->suppressedLogs;
		return;
	}
	free(luaContext->lastLoggedError);
	luaContext->lastLoggedError = strdup(luaContext->lastError);
	struct mScriptValue* console = mScriptContextGetGlobal(luaContext->d.context, "console");
	struct mScriptValue error = {0};
	bool ok = false;
	if (console) {
		ok = mScriptObjectGet(console, "error", &error);
	}
	if (ok) {
		struct mScriptFrame frame;
		mScriptFrameInit(&frame);
		struct mScriptValue* this = mScriptListAppend(&frame.stack);
		this->type = console->type;
		this->refs = mSCRIPT_VALUE_UNREF;
		this->flags = 0;
		this->value.opaque = console->value.opaque;
		mSCRIPT_PUSH(&frame.stack, CHARP, luaContext->lastError);
		ok = mScriptInvoke(&error, &frame);
		mScriptFrameDeinit(&frame);
	}
	if (!ok) {
		mLOG(SCRIPT, ERROR, "%s", luaContext->lastError);
	}
}

/* Record an error surfaced at a load or invocation boundary: capture the
 * message (normalizing quota errors to carry the MGS_QUOTA marker), clear
 * the error object off the stack, classify, count, and log (with
 * consecutive-duplicate suppression). Every non-LUA_OK status passes
 * through here; previously LUA_ERRMEM and friends leaked the error object
 * on the Lua stack and recorded nothing.
 *
 * Classification precedence: a memory-cap denial (memQuotaExceeded) wins
 * over a CPU trip (quotaExceeded) because it is the more specific diagnosis
 * when both happened in one invocation; a CPU trip wins over the generic
 * LUA_ERRMEM branch (the allocator denies growth to enforce the CPU work
 * budget and the wall-clock deadline, and LUA_ERRMEM is Lua's only signal
 * for a failed allocation), so such errors are re-labelled with the
 * MGS_QUOTA instruction marker instead of "not enough memory". */
static void _luaRecordError(struct mScriptEngineContextLua* luaContext, int status) {
	const char* msg = NULL;
	char quotaBuffer[96];
	int code;
	bool quota = false;
	if (luaContext->memQuotaExceeded) {
		snprintf(quotaBuffer, sizeof(quotaBuffer), "MGS_QUOTA: memory limit exceeded (%zu bytes)", (size_t) luaContext->memoryLimit);
		msg = quotaBuffer;
		code = mSCRIPT_LUA_ERROR_QUOTA_MEMORY;
		quota = true;
	} else if (luaContext->quotaExceeded) {
		if (status == LUA_ERRMEM) {
			/* Relabel: the allocator denied this allocation to enforce the
			 * CPU work budget or the deadline, not the memory cap. */
			snprintf(quotaBuffer, sizeof(quotaBuffer), "MGS_QUOTA: instruction limit exceeded (work budget)");
			msg = quotaBuffer;
		}
		/* Otherwise lua_tostring below keeps Lua's message, which already
		 * contains the MGS_QUOTA marker (plus position info). */
		code = mSCRIPT_LUA_ERROR_QUOTA_INSTRUCTIONS;
		quota = true;
	} else if (status == LUA_ERRMEM) {
		msg = "not enough memory";
		code = mSCRIPT_LUA_ERROR_MEMORY;
	} else if (status == LUA_ERRSYNTAX) {
		code = mSCRIPT_LUA_ERROR_SYNTAX;
	} else {
		code = mSCRIPT_LUA_ERROR_RUNTIME;
	}
	if (!msg) {
		msg = lua_tostring(luaContext->lua, -1);
		if (!msg) {
			msg = "unknown error (non-string error object)";
		}
	}
	free(luaContext->lastError);
	luaContext->lastError = strdup(msg);
	luaContext->lastErrorCode = code;
	++luaContext->errorCount;
	if (quota && !luaContext->quotaCounted) {
		/* One quota error per external invocation/load: a quota error that
		 * cascades through nested invocations is counted once. */
		++luaContext->quotaErrorCount;
		luaContext->quotaCounted = true;
	}
	lua_pop(luaContext->lua, 1);
	_luaError(luaContext);
}

bool _luaLoad(struct mScriptEngineContext* ctx, const char* filename, struct VFile* vf) {
	struct mScriptEngineContextLua* luaContext = (struct mScriptEngineContextLua*) ctx;
	struct mScriptEngineLuaReader data = {
		.vf = vf
	};
	/* A load is an external operation: reset the sticky quota flags so a
	 * compile error classifies cleanly (the last error message persists
	 * for inspection; see mgs_script_copy_last_error). */
	luaContext->quotaExceeded = false;
	luaContext->memQuotaExceeded = false;
	luaContext->quotaCounted = false;
	char name[PATH_MAX + 1];
	char dirname[PATH_MAX];
	name[0] = '\0';
	dirname[0] = '\0';
	if (filename) {
		if (*filename == '*') {
			snprintf(name, sizeof(name), "=%s", filename + 1);
		} else {
			const char* lastSlash = strrchr(filename, '/');
			const char* lastBackslash = strrchr(filename, '\\');
			if (lastSlash && lastBackslash) {
				if (lastSlash < lastBackslash) {
					lastSlash = lastBackslash;
				}
			} else if (lastBackslash) {
				lastSlash = lastBackslash;
			}
			if (lastSlash) {
				size_t len = lastSlash - filename + 1;
				if (sizeof(dirname) < len) {
					len = sizeof(dirname);
				}
				strlcpy(dirname, filename, len);
			}
			snprintf(name, sizeof(name), "@%s", filename);
		}
		filename = name;
	}
#if LUA_VERSION_NUM >= 502
	int ret = lua_load(luaContext->lua, _reader, &data, filename, "t");
#else
	int ret = lua_load(luaContext->lua, _reader, &data, filename);
#endif
	switch (ret) {
	case LUA_OK:
		// Create new _ENV
		lua_newtable(luaContext->lua);

		// Make the old _ENV the __index in the metatable
		lua_newtable(luaContext->lua);
		lua_pushliteral(luaContext->lua, "__index");
#if LUA_VERSION_NUM >= 502
		lua_getupvalue(luaContext->lua, -4, 1);
#else
		lua_getfenv(luaContext->lua, -4);
#endif
		lua_rawset(luaContext->lua, -3);

		lua_pushliteral(luaContext->lua, "__newindex");
#if LUA_VERSION_NUM >= 502
		lua_getupvalue(luaContext->lua, -4, 1);
#else
		lua_getfenv(luaContext->lua, -4);
#endif
		lua_rawset(luaContext->lua, -3);

		lua_setmetatable(luaContext->lua, -2);

		lua_pushliteral(luaContext->lua, "script");
		lua_newtable(luaContext->lua);

		if (dirname[0]) {
			lua_pushliteral(luaContext->lua, "require");
			lua_pushstring(luaContext->lua, dirname);
			lua_pushcclosure(luaContext->lua, _luaRequireShim, 1);
			lua_rawset(luaContext->lua, -5);

			lua_pushliteral(luaContext->lua, "dir");
			lua_pushstring(luaContext->lua, dirname);
			lua_rawset(luaContext->lua, -3);
		}

		if (name[0] == '@') {
			lua_pushliteral(luaContext->lua, "path");
			lua_pushstring(luaContext->lua, &name[1]);
			lua_rawset(luaContext->lua, -3);
		}

		lua_rawset(luaContext->lua, -3);
#if LUA_VERSION_NUM >= 502
		lua_setupvalue(luaContext->lua, -2, 1);
#else
		lua_setfenv(luaContext->lua, -2);
#endif
		luaContext->func = luaL_ref(luaContext->lua, LUA_REGISTRYINDEX);
		return true;
	default:
		_luaRecordError(luaContext, ret);
		break;
	}
	return false;
}

bool _luaRun(struct mScriptEngineContext* context) {
	struct mScriptEngineContextLua* luaContext = (struct mScriptEngineContextLua*) context;
	/* The chunk run of a load (mScriptContextLoadVF: compile then run) is
	 * a one-shot, host-initiated external invocation — the adapter-shaped
	 * top-level init path (tables, shim setup) — not a recurring 60 Hz
	 * frame callback, so the external entry of _luaInvoke below arms the
	 * load budget (10x the configured instruction limit,
	 * clamp(limit/10000, 50, 500) ms; see lua.h) instead of the frame
	 * budget. The mark is consumed by the very next _luaInvoke entry —
	 * external (budget armed) or nested (the outer budget stays in force;
	 * a nested load never gets a second budget) — and never survives it,
	 * so it cannot leak into a later invocation. */
	luaContext->loadRunPending = true;
	return _luaInvoke(luaContext, NULL, luaContext->func);
}

const char* _luaGetError(struct mScriptEngineContext* context) {
	struct mScriptEngineContextLua* luaContext = (struct mScriptEngineContextLua*) context;
	return luaContext->lastError;
}

void _luaNewMetatable(lua_State* lua, const char* name, const luaL_Reg* funcs) {
	luaL_newmetatable(lua, name);
#if LUA_VERSION_NUM < 502
	lua_pushstring(lua, name);
	lua_setfield(lua, -2, "__name");
	luaL_register(lua, NULL, funcs);
#else
	luaL_setfuncs(lua, funcs, 0);
#endif
	lua_pop(lua, 1);
}

const char* _luaTolstring(lua_State* lua, int idx, size_t* len) {
#if LUA_VERSION_NUM < 503
	if (!luaL_getmetafield(lua, idx, "__tostring")) {
		if (luaL_getmetafield(lua, idx, "__name")) {
			const char* name = lua_tostring(lua, -1);
			lua_pop(lua, 1);
			lua_pushfstring(lua, "%s: %p", name, lua_topointer(lua, idx));
			return lua_tolstring(lua, -1, len);
		}
	} else {
		lua_pop(lua, 1);
	}
	lua_getglobal(lua, "tostring");
	lua_pushvalue(lua, idx);
	lua_call(lua, 1, 1);
	return lua_tolstring(lua, -1, len);
#else
	return luaL_tolstring(lua, idx, len);
#endif
}

bool _luaPushFrame(struct mScriptEngineContextLua* luaContext, lua_State* lua, struct mScriptList* frame) {
	bool ok = true;
	if (frame) {
		size_t i;
		for (i = 0; i < mScriptListSize(frame); ++i) {
			struct mScriptValue* value = mScriptListGetPointer(frame, i);
			if (!_luaWrap(luaContext, lua, value)) {
				ok = false;
				break;
			}
		}
	}
	if (!ok) {
		lua_pop(lua, lua_gettop(lua));
	}
	return ok;
}

bool _luaPopFrame(struct mScriptEngineContextLua* luaContext, lua_State* lua, struct mScriptList* frame) {
	int count = lua_gettop(lua);
	bool ok = true;
	if (frame) {
		int i;
		for (i = 0; i < count; ++i) {
			struct mScriptValue* value = _luaCoerce(luaContext, lua, true);
			if (!value) {
				ok = false;
				break;
			}
			struct mScriptValue* tail = mScriptListAppend(frame);
			mScriptValueWrap(value, tail);
			if (tail->type == value->type) {
				mScriptValueDeref(value);
			}
		}
		if (count > i) {
			lua_pop(lua, count - i);
		}

		if (ok) {
			for (i = 0; i < (ssize_t) (mScriptListSize(frame) / 2); ++i) {
				struct mScriptValue buffer;
				memcpy(&buffer, mScriptListGetPointer(frame, i), sizeof(buffer));
				memcpy(mScriptListGetPointer(frame, i), mScriptListGetPointer(frame, mScriptListSize(frame) - i - 1), sizeof(buffer));
				memcpy(mScriptListGetPointer(frame, mScriptListSize(frame) - i - 1), &buffer, sizeof(buffer));
			}
		}
	}
	return ok;
}

bool _luaCall(struct mScriptFrame* frame, void* context) {
	struct mScriptEngineContextLuaRef* ref = context;
	return _luaInvoke(ref->context, frame, ref->ref);
}

void _freeFrame(struct mScriptList* frame) {
	size_t i;
	for (i = 0; i < mScriptListSize(frame); ++i) {
		struct mScriptValue* val = mScriptValueUnwrap(mScriptListGetPointer(frame, i));
		if (val) {
			mScriptValueDeref(val);
		}
	}
}

void _autofreeFrame(struct mScriptContext* context, struct mScriptList* frame) {
	size_t i;
	for (i = 0; i < mScriptListSize(frame); ++i) {
		struct mScriptValue* val = mScriptValueUnwrap(mScriptListGetPointer(frame, i));
		if (val) {
			mScriptContextFillPool(context, val);
		}
	}
}

/* Protected body of an invocation: runs inside lua_pcall so that argument
 * translation (which pushes userdata and can raise LUA_ERRMEM through the
 * quota allocator) and the call itself are both covered by the same error
 * boundary — an allocation denial at push time becomes a recorded
 * invocation error instead of an unprotected panic. This closure is created
 * ONCE per context (see _luaCreate): creating it per invocation would
 * allocate at invocation entry, outside any protected call, which a small
 * work budget would deny and panic. The per-invocation state (target
 * function, argument frame) is passed through pre-seeded registry slots
 * ("mInvFunc"/"mInvFrame") that are replaced, never grown, so stashing
 * never allocates either. The last return value is a success marker so
 * translation failures can be signalled without raising. */
static int _luaInvokeProtected(lua_State* lua) {
	struct mScriptEngineContextLua* luaContext = lua_touserdata(lua, lua_upvalueindex(1));
	struct mScriptFrame* frame;
	int nargs = 0;
	lua_pushliteral(lua, "mInvFrame");
	lua_rawget(lua, LUA_REGISTRYINDEX);
	frame = lua_type(lua, -1) == LUA_TLIGHTUSERDATA ? lua_touserdata(lua, -1) : NULL;
	lua_pop(lua, 1);
	if (frame) {
		nargs = mScriptListSize(&frame->stack);
		if (!_luaPushFrame(luaContext, lua, &frame->stack)) {
			lua_pushboolean(lua, false);
			return 1;
		}
		mScriptListClear(&frame->stack);
	}
	lua_pushliteral(lua, "mInvFunc");
	lua_rawget(lua, LUA_REGISTRYINDEX); /* the function to call */
	if (nargs) {
		lua_insert(lua, -(nargs + 1)); /* function below its arguments */
	}
	lua_call(lua, nargs, LUA_MULTRET);
	lua_pushboolean(lua, true);
	return lua_gettop(lua);
}

bool _luaInvoke(struct mScriptEngineContextLua* luaContext, struct mScriptFrame* frame, int funcRef) {
	/* Consume the load-chunk-run mark (set by _luaRun immediately before
	 * this call) before anything else can fail: whichever path follows —
	 * the external entry that arms the load budget, a nested entry (the
	 * outer budget stays in force), an activation failure or the batch
	 * fail-fast below — the mark is cleared so it can never leak into the
	 * next invocation. */
	bool loadRun = luaContext->loadRunPending;
	luaContext->loadRunPending = false;
	if (!mScriptContextActivate(luaContext->d.context)) {
		return false;
	}

	/* Family Mode quota: the instruction budget is per external
	 * (host-initiated) invocation; nested invocations through mSTLuaFunc
	 * thunks share the outer budget (save/restore is implicit: the hook
	 * counters live on the engine context, only the reset is gated on
	 * depth 0). */
	bool external = luaContext->invokeDepth == 0;
	if (external) {
		luaContext->instructionCount = 0;
		/* FIX6: the invocation serial — gmatch iterator state tables
		 * remember the serial in which they last paid the full
		 * first-iteration charge, so an iteration that is the first of
		 * its INVOCATION pays it again (a new external entry means a
		 * fresh budget; a match-then-failing-tail gmatch must not run
		 * its full scan estimate only once ever). */
		++luaContext->invocationSerial;
		/* FIX3b: pre-arm the wrapper-checkpoint throttle so the FIRST
		 * _luaQuotaTimeTrip of this invocation reads the clock (the
		 * instruction anchor is the just-reset counter); later reads
		 * happen per the _LUAQ_TIME_TRIP_* arms. The deadline itself is
		 * armed below, unchanged. */
		luaContext->timeTripCalls = _LUAQ_TIME_TRIP_CALLS - 1;
		luaContext->timeTripInstrMark = luaContext->instructionCount;
		luaContext->quotaExceeded = false;
		luaContext->memQuotaExceeded = false;
		luaContext->quotaCounted = false;
		luaContext->invocationIsLoad = loadRun;
		if (luaContext->instructionLimit) {
			/* Wall-clock deadline for this invocation, derived from the
			 * instruction budget and never extending past the deadline of
			 * the callback batch it belongs to (if any). A load chunk run
			 * (loadRun, see _luaRun) gets the one-shot load budget: 10x
			 * the configured instruction limit and
			 * clamp(limit/10000, 50, 500) ms — a legitimate adapter's
			 * top-level init (the socket proof: ~1.3M instructions in
			 * ~71 ms, 26% of the default 5M budget but past the 50 ms
			 * frame deadline) must load, while an abusive top-level loop
			 * stays finitely contained (<= 500 ms once, not per frame).
			 * Every other invocation (frame/callback, start, batch
			 * member, host call) keeps the frame-recurrence budget. The
			 * per-invocation checks in the hook, allocator and wrappers
			 * enforce this EFFECTIVE limit; the batch aggregate below
			 * keeps the CONFIGURED one. */
			uint64_t budgetMs;
			if (loadRun) {
				luaContext->invocationLimit = _luaQuotaLoadInstructionLimit(luaContext->instructionLimit);
				budgetMs = _luaQuotaLoadDeadlineBudgetMs(luaContext->instructionLimit);
			} else {
				luaContext->invocationLimit = luaContext->instructionLimit;
				budgetMs = _luaQuotaDeadlineBudgetMs(luaContext->instructionLimit);
			}
			int64_t deadline = _luaQuotaNowUs() + (int64_t) budgetMs * 1000;
			if (luaContext->batchDepth > 0 && luaContext->batchDeadlineUs && deadline > luaContext->batchDeadlineUs) {
				deadline = luaContext->batchDeadlineUs;
			}
			luaContext->deadlineUs = deadline;
		} else {
			/* Explicit: a configured limit of 0 is unlimited for both
			 * budget kinds (per-invocation effective and deadlines). */
			luaContext->invocationLimit = 0;
			luaContext->deadlineUs = 0;
		}
		/* Fail fast when the callback batch this invocation belongs to has
		 * already exhausted its aggregate budget (or its deadline): skip the
		 * callback entirely — no execution, no stack side effects — but
		 * record one quota error for it. Remaining callbacks of the batch
		 * each do the same; the next batch starts fresh. */
		if (luaContext->batchDepth > 0 && luaContext->instructionLimit
		    && (luaContext->aggregateInstructionCount >= luaContext->instructionLimit || _luaQuotaDeadlineTripped(luaContext))) {
			luaContext->quotaExceeded = true;
			/* The pinned message object (see _luaCreate): fetching it is
			 * allocation-free, which matters because Lua does not deduplicate
			 * long strings and the literal text would allocate here. */
			lua_getfield(luaContext->lua, LUA_REGISTRYINDEX, "mQMsgBatch");
			_luaRecordError(luaContext, LUA_ERRRUN);
			luaContext->instructionLast = 0;
			mScriptContextDeactivate(luaContext->d.context);
			return false;
		}
	}
	++luaContext->invokeDepth;

	lua_State* lua = luaContext->lua;
	/* Stash the invocation state in the pre-seeded registry slots and arm
	 * the context key; none of these operations allocate (keys pinned,
	 * slots pre-existing, values non-nil — see _luaCreate). */
	lua_pushliteral(lua, "mInvFunc");
	lua_rawgeti(lua, LUA_REGISTRYINDEX, funcRef);
	lua_rawset(lua, LUA_REGISTRYINDEX);
	lua_pushliteral(lua, "mInvFrame");
	if (frame) {
		lua_pushlightuserdata(lua, frame);
	} else {
		lua_pushboolean(lua, false);
	}
	lua_rawset(lua, LUA_REGISTRYINDEX);
	lua_pushliteral(lua, "mCtx");
	lua_pushlightuserdata(lua, luaContext);
	lua_rawset(lua, LUA_REGISTRYINDEX);
	lua_getfield(lua, LUA_REGISTRYINDEX, "mInvThunk");
	int ret = lua_pcall(lua, 0, LUA_MULTRET, 0);
	/* Clear back to false (NOT nil: a nil value would remove the registry
	 * entry, dropping the key string's reference so a GC could collect it —
	 * the next invocation's push would then allocate at entry, outside the
	 * protected call; see _luaCreate). */
	lua_pushliteral(lua, "mCtx");
	if (external) {
		lua_pushboolean(lua, false);
	} else {
		/* Nested invocation (host thunk calling back into Lua): the outer
		 * invocation is still executing and _luaGetContext must keep
		 * finding the context for its later host calls, so restore the
		 * context instead of clearing it. */
		lua_pushlightuserdata(lua, luaContext);
	}
	lua_rawset(lua, LUA_REGISTRYINDEX);
	lua_pushliteral(lua, "mInvFrame");
	lua_pushboolean(lua, false);
	lua_rawset(lua, LUA_REGISTRYINDEX);
	lua_pushliteral(lua, "mInvFunc");
	lua_pushboolean(lua, false);
	lua_rawset(lua, LUA_REGISTRYINDEX);

	bool invokeOk = true;
	if (ret != LUA_OK) {
		/* Every error status is captured, counted, classified and cleaned
		 * off the stack (previously only LUA_ERRRUN was, and e.g.
		 * LUA_ERRMEM left the error object behind). */
		_luaRecordError(luaContext, ret);
		invokeOk = false;
	} else {
		/* [...results, marker] */
		bool marker = lua_toboolean(lua, -1);
		lua_pop(lua, 1);
		if (!marker) {
			/* Argument translation failed (unsupported type): report the
			 * invocation as failed without raising, as before. */
			invokeOk = false;
		}
	}

	if (external) {
		luaContext->instructionLast = luaContext->instructionCount;
		luaContext->deadlineUs = 0;
	}
	--luaContext->invokeDepth;
	mScriptContextDeactivate(luaContext->d.context);
	if (!invokeOk) {
		return false;
	}

	if (frame && !_luaPopFrame(luaContext, luaContext->lua, &frame->stack)) {
		mScriptContextDrainPool(luaContext->d.context);
		return false;
	}
	mScriptContextDrainPool(luaContext->d.context);

	return true;
}

void _luaDeref(struct mScriptValue* value) {
	struct mScriptEngineContextLuaRef* ref;
	if (value->type->base == mSCRIPT_TYPE_FUNCTION) {
		struct mScriptFunction* function = value->value.opaque;
		ref = function->context;
		free(function);
	} else {
		return;
	}
	luaL_unref(ref->context->lua, LUA_REGISTRYINDEX, ref->ref);
	free(ref);
}

static struct mScriptEngineContextLua* _luaGetContext(lua_State* lua) {
	lua_pushliteral(lua, "mCtx");
	lua_rawget(lua, LUA_REGISTRYINDEX);
	if (lua_type(lua, -1) != LUA_TLIGHTUSERDATA) {
		lua_pop(lua, 1);
		lua_pushliteral(lua, "Function called from invalid context");
		lua_error(lua);
	}

	struct mScriptEngineContextLua* luaContext = lua_touserdata(lua, -1);
	lua_pop(lua, 1);
	return luaContext;
}

int _luaThunk(lua_State* lua) {
	struct mScriptEngineContextLua* luaContext = _luaGetContext(lua);
	struct mScriptFrame frame;
	mScriptFrameInit(&frame);
	if (!_luaPopFrame(luaContext, lua, &frame.stack)) {
		_freeFrame(&frame.stack);
		mScriptContextDrainPool(luaContext->d.context);
		mScriptFrameDeinit(&frame);
		luaL_traceback(lua, lua, "Error calling function (translating arguments into runtime)", 1);
		return lua_error(lua);
	}

	struct mScriptValue* fn = lua_touserdata(lua, lua_upvalueindex(1));
	_autofreeFrame(luaContext->d.context, &frame.stack);
	if (!fn || !mScriptContextInvoke(luaContext->d.context, fn, &frame)) {
		mScriptContextDrainPool(luaContext->d.context);
		mScriptFrameDeinit(&frame);
		luaL_traceback(lua, lua, "Error calling function (invoking failed)", 1);
		return lua_error(lua);
	}

	bool ok = _luaPushFrame(luaContext, lua, &frame.stack);
	mScriptContextDrainPool(luaContext->d.context);
	mScriptFrameDeinit(&frame);
	if (!ok) {
		luaL_traceback(lua, lua, "Error calling function (translating return values from runtime)", 1);
		return lua_error(lua);
	}

	return lua_gettop(lua);
}

int _luaGetObject(lua_State* lua) {
	struct mScriptEngineContextLua* luaContext = _luaGetContext(lua);
	char key[MAX_KEY_SIZE];
	const char* keyPtr = lua_tostring(lua, -1);
	struct mScriptValue* obj = lua_touserdata(lua, -2);
	struct mScriptValue val;

	if (!keyPtr) {
		lua_pop(lua, 2);
		luaL_traceback(lua, lua, "Invalid key", 1);
		return lua_error(lua);
	}
	strlcpy(key, keyPtr, sizeof(key));
	lua_pop(lua, 2);

	obj = mScriptContextAccessWeakref(luaContext->d.context, obj);
	if (!obj) {
		luaL_traceback(lua, lua, "Invalid object", 1);
		return lua_error(lua);
	}

	if (!mScriptObjectGet(obj, key, &val)) {
		char error[MAX_KEY_SIZE + 16];
		snprintf(error, sizeof(error), "Invalid key '%s'", key);
		luaL_traceback(lua, lua, "Invalid key", 1);
		return lua_error(lua);
	}

	if (!_luaWrap(luaContext, lua, &val)) {
		luaL_traceback(lua, lua, "Error translating value from runtime", 1);
		return lua_error(lua);
	}
	return 1;
}

int _luaSetObject(lua_State* lua) {
	struct mScriptEngineContextLua* luaContext = _luaGetContext(lua);
	char key[MAX_KEY_SIZE];
	const char* keyPtr = lua_tostring(lua, -2);
	struct mScriptValue* obj = lua_touserdata(lua, -3);
	struct mScriptValue* val = _luaCoerce(luaContext, lua, true);

	if (!keyPtr) {
		lua_pop(lua, 2);
		luaL_traceback(lua, lua, "Invalid key", 1);
		return lua_error(lua);
	}
	strlcpy(key, keyPtr, sizeof(key));
	lua_pop(lua, 2);

	if (!val) {
		luaL_traceback(lua, lua, "Error translating value to runtime", 1);
		return lua_error(lua);
	}

	obj = mScriptContextAccessWeakref(luaContext->d.context, obj);
	if (!obj) {
		mScriptValueDeref(val);
		mScriptContextDrainPool(luaContext->d.context);
		luaL_traceback(lua, lua, "Invalid object", 1);
		return lua_error(lua);
	}

	if (!mScriptObjectSet(obj, key, val)) {
		mScriptValueDeref(val);
		mScriptContextDrainPool(luaContext->d.context);
		char error[MAX_KEY_SIZE + 16];
		snprintf(error, sizeof(error), "Invalid key '%s'", key);
		luaL_traceback(lua, lua, "Invalid key", 1);
		return lua_error(lua);
	}
	mScriptValueDeref(val);
	mScriptContextDrainPool(luaContext->d.context);
	return 0;
}

static int _luaGcObject(lua_State* lua) {
	struct mScriptValue* val = lua_touserdata(lua, -1);
	val = mScriptValueUnwrap(val);
	if (!val) {
		return 0;
	}
	mScriptValueDeref(val);
	return 0;
}

int _luaGetTable(lua_State* lua) {
	struct mScriptEngineContextLua* luaContext = _luaGetContext(lua);
	char key[MAX_KEY_SIZE];
	int type = lua_type(lua, -1);
	const char* keyPtr;
	int64_t intKey;
	struct mScriptValue keyVal;
	switch (type) {
	case LUA_TNUMBER:
		intKey = lua_tointeger(lua, -1);
		keyVal = mSCRIPT_MAKE_S64(intKey);
		break;
	case LUA_TSTRING:
		keyPtr = lua_tostring(lua, -1);
		if (keyPtr) {
			strlcpy(key, keyPtr, sizeof(key));
		}
		keyVal = mSCRIPT_MAKE_CHARP(key);
		break;
	default:
		lua_pop(lua, 2);
		return 0;
	}
	struct mScriptValue* obj = lua_touserdata(lua, -2);
	lua_pop(lua, 2);

	obj = mScriptContextAccessWeakref(luaContext->d.context, obj);
	if (obj->type->base == mSCRIPT_TYPE_WRAPPER) {
		obj = mScriptValueUnwrap(obj);
	}
	if (!obj || obj->type != mSCRIPT_TYPE_MS_TABLE) {
		luaL_traceback(lua, lua, "Invalid table", 1);
		return lua_error(lua);
	}

	struct mScriptValue* val = mScriptTableLookup(obj, &keyVal);
	if (!val) {
		return 0;
	}

	if (!_luaWrap(luaContext, lua, val)) {
		luaL_traceback(lua, lua, "Error translating value from runtime", 1);
		return lua_error(lua);
	}
	return 1;
}

int _luaLenTable(lua_State* lua) {
	struct mScriptEngineContextLua* luaContext = _luaGetContext(lua);
	struct mScriptValue* obj = lua_touserdata(lua, -1);
	lua_pop(lua, 1);

	obj = mScriptContextAccessWeakref(luaContext->d.context, obj);
	if (obj->type->base == mSCRIPT_TYPE_WRAPPER) {
		obj = mScriptValueUnwrap(obj);
	}
	if (!obj || obj->type != mSCRIPT_TYPE_MS_TABLE) {
		luaL_traceback(lua, lua, "Invalid table", 1);
		return lua_error(lua);
	}

	struct mScriptValue val = mSCRIPT_MAKE_U64(mScriptTableSize(obj));

	if (!_luaWrap(luaContext, lua, &val)) {
		luaL_traceback(lua, lua, "Error translating value from runtime", 1);
		return lua_error(lua);
	}
	return 1;
}

static int _luaNextTable(lua_State* lua) {
	struct mScriptEngineContextLua* luaContext = _luaGetContext(lua);
	char key[MAX_KEY_SIZE];
	int type = lua_type(lua, -1);
	const char* keyPtr = NULL;
	struct mScriptValue keyVal = {0};
	switch (type) {
	case LUA_TNUMBER:
		keyVal = mSCRIPT_MAKE_S64(lua_tointeger(lua, -1));
		break;
	case LUA_TSTRING:
		keyPtr = lua_tostring(lua, -1);
		break;
	}
	struct mScriptValue* table = lua_touserdata(lua, -2);
	if (keyPtr) {
		strlcpy(key, keyPtr, sizeof(key));
		keyVal = mSCRIPT_MAKE_CHARP(key);
	}
	lua_pop(lua, 2);

	table = mScriptContextAccessWeakref(luaContext->d.context, table);
	if (table->type->base == mSCRIPT_TYPE_WRAPPER) {
		table = mScriptValueUnwrap(table);
	}
	if (!table || table->type != mSCRIPT_TYPE_MS_TABLE) {
		luaL_traceback(lua, lua, "Invalid table", 1);
		return lua_error(lua);
	}

	struct TableIterator iter;
	if (keyVal.type) {
		if (!mScriptTableIteratorLookup(table, &iter, &keyVal)) {
			return 0;
		}
		if (!mScriptTableIteratorNext(table, &iter)) {
			return 0;
		}
	} else {
		if (!mScriptTableIteratorStart(table, &iter)) {
			return 0;
		}
	}

	if (!_luaWrap(luaContext, lua, mScriptTableIteratorGetKey(table, &iter))) {
		luaL_traceback(lua, lua, "Iteration error", 1);
		return lua_error(lua);
	}

	if (!_luaWrap(luaContext, lua, mScriptTableIteratorGetValue(table, &iter))) {
		luaL_traceback(lua, lua, "Iteration error", 1);
		return lua_error(lua);
	}

	return 2;
}

int _luaPairsTable(lua_State* lua) {
	lua_pushcfunction(lua, _luaNextTable);
	lua_insert(lua, -2);
	lua_pushnil(lua);
	return 3;
}

int _luaGetList(lua_State* lua) {
	struct mScriptEngineContextLua* luaContext = _luaGetContext(lua);
	ssize_t index;
#if LUA_VERSION_NUM >= 503
	index = lua_tointeger(lua, -1);
#else
	index = lua_tonumber(lua, -1);
#endif
	struct mScriptValue* obj = lua_touserdata(lua, -2);
	lua_pop(lua, 2);

	obj = mScriptContextAccessWeakref(luaContext->d.context, obj);
	if (obj->type->base == mSCRIPT_TYPE_WRAPPER) {
		obj = mScriptValueUnwrap(obj);
	}
	if (!obj || obj->type != mSCRIPT_TYPE_MS_LIST) {
		luaL_traceback(lua, lua, "Invalid list", 1);
		return lua_error(lua);
	}
	struct mScriptList* list = obj->value.list;

	// Lua indexes from 1
	if (index < 1) {
		luaL_traceback(lua, lua, "Invalid index", 1);
		return lua_error(lua);
	}
	if ((size_t) index > mScriptListSize(list)) {
		return 0;
	}
	--index;

	struct mScriptValue* val = mScriptListGetPointer(list, index);
	if (!_luaWrap(luaContext, lua, val)) {
		luaL_traceback(lua, lua, "Error translating value from runtime", 1);
		return lua_error(lua);
	}
	return 1;
}

static int _luaLenList(lua_State* lua) {
	struct mScriptEngineContextLua* luaContext = _luaGetContext(lua);
	struct mScriptValue* obj = lua_touserdata(lua, -1);
	lua_pop(lua, 1);

	obj = mScriptContextAccessWeakref(luaContext->d.context, obj);
	if (obj->type->base == mSCRIPT_TYPE_WRAPPER) {
		obj = mScriptValueUnwrap(obj);
	}
	if (!obj || obj->type != mSCRIPT_TYPE_MS_LIST) {
		luaL_traceback(lua, lua, "Invalid list", 1);
		return lua_error(lua);
	}
	struct mScriptList* list = obj->value.list;
	lua_pushinteger(lua, mScriptListSize(list));
	return 1;
}

static int _luaRequireShim(lua_State* lua) {
	struct mScriptEngineContextLua* luaContext = _luaGetContext(lua);

	int oldtop = lua_gettop(lua);
	const char* path = lua_tostring(lua, lua_upvalueindex(1));

	lua_getglobal(lua, "package");

	lua_pushliteral(lua, "path");
	lua_pushstring(lua, path);
	lua_pushliteral(lua, "/?.lua;");
	lua_pushstring(lua, path);
	lua_pushliteral(lua, "/?/init.lua;");
	lua_pushliteral(lua, "path");
	lua_gettable(lua, -7);
	char* oldpath = strdup(lua_tostring(lua, -1));
	lua_concat(lua, 5);
	lua_settable(lua, -3);

#ifdef _WIN32
#define DLL "dll"
#elif defined(__APPLE__)
#define DLL "dylib"
#else
#define DLL "so"
#endif
	lua_pushliteral(lua, "cpath");
	lua_pushstring(lua, path);
	lua_pushliteral(lua, "/?." DLL ";");
	lua_pushstring(lua, path);
	lua_pushliteral(lua, "/?/init." DLL ";");
	lua_pushliteral(lua, "cpath");
	lua_gettable(lua, -7);
	char* oldcpath = strdup(lua_tostring(lua, -1));
	lua_concat(lua, 5);
	lua_settable(lua, -3);

	lua_pop(lua, 1);

	lua_rawgeti(lua, LUA_REGISTRYINDEX, luaContext->require);
	lua_insert(lua, -2);
	int ret = lua_pcall(lua, 1, LUA_MULTRET, 0);

	lua_getglobal(lua, "package");

	lua_pushliteral(lua, "path");
	lua_pushstring(lua, oldpath);
	lua_settable(lua, -3);

	lua_pushliteral(lua, "cpath");
	lua_pushstring(lua, oldcpath);
	lua_settable(lua, -3);

	lua_pop(lua, 1);

	free(oldpath);
	free(oldcpath);
	if (ret) {
		return lua_error(lua);
	}

	int newtop = lua_gettop(lua);
	return newtop - oldtop + 1;
}

static int _luaPrintShim(lua_State* lua) {
	int n = lua_gettop(lua);

	lua_getglobal(lua, "console");
	if (lua_type(lua, -1) == LUA_TNIL) {
		// There is no console installed, so output to stdout
		lua_pop(lua, 1);
		for (int i = 1; i <= n; i++) {
			const char* str = lua_tolstring(lua, i, NULL);
			if (i > 1) {
				printf("\t");
			}
			printf("%s", str);
		}
		printf("\n");
		return 0;
	}
	lua_insert(lua, 1);

	// The first upvalue is either "log" or "warn"
	lua_getglobal(lua, "console");
	lua_pushvalue(lua, lua_upvalueindex(1));
	lua_gettable(lua, -2);

	lua_insert(lua, 1);
	lua_pop(lua, 1);

	// TODO when console:log is variadic and stringifies by itself:
	// lua_call(lua, n + 1, 0);

	// Until then, stringify and concatenate:
	for (int i = 0; i < n; i++) {
		_luaTolstring(lua, i * 2 + 3, NULL);
		lua_replace(lua, i * 2 + 3);
		if (i == 0) {
			lua_pushliteral(lua, "");
		} else {
			lua_pushliteral(lua, "\t");
		}
		lua_insert(lua, i * 2 + 3);
	}
	n = n * 2 - 1;
	lua_concat(lua, n + 1);
	lua_call(lua, 2, 0);
	return 0;
}

/* ---- Family Mode quota public API (see include/mgba/internal/script/lua.h) ---- */

void mScriptEngineLuaSetQuota(struct mScriptEngineContext* ctx, uint64_t instructionLimit, size_t memoryLimit) {
	if (!ctx || ctx->engine != mSCRIPT_ENGINE_LUA) {
		return;
	}
	struct mScriptEngineContextLua* luaContext = (struct mScriptEngineContextLua*) ctx;
	luaContext->instructionLimit = instructionLimit;
	luaContext->memoryLimit = memoryLimit;
	/* Keep the effective limit in sync even when SetQuota is called
	 * reentrantly from a host thunk mid-invocation (the deadline armed at
	 * entry is not re-derived — pre-existing behavior): a load chunk run
	 * keeps its 10x derivation, anything else tracks the configured
	 * limit. Outside an invocation this just keeps the fields consistent
	 * until the next external entry re-derives them. */
	luaContext->invocationLimit = luaContext->invocationIsLoad
		? _luaQuotaLoadInstructionLimit(instructionLimit)
		: instructionLimit;
	/* The count hook is NEVER removed — with limit 0 it only counts — so a
	 * SetQuota(0) -> create coroutine -> re-enable sequence cannot leave a
	 * thread unhooked (issue #27 review finding 3b). Re-arming the main
	 * thread's hook keeps the interval in sync; coroutine threads already
	 * created keep theirs (the limit value is re-read on every firing). */
	lua_sethook(luaContext->lua, _luaQuotaHook, LUA_MASKCOUNT, mSCRIPT_LUA_HOOK_INTERVAL);
}

void mScriptEngineLuaBeginCallbackBatch(struct mScriptEngineContext* ctx) {
	if (!ctx || ctx->engine != mSCRIPT_ENGINE_LUA) {
		return;
	}
	struct mScriptEngineContextLua* luaContext = (struct mScriptEngineContextLua*) ctx;
	++luaContext->batchDepth;
	if (luaContext->batchDepth == 1) {
		/* Outermost trigger: one aggregate budget shared by every callback
		 * of the batch, with the same ceiling as the per-invocation limit
		 * and its own deadline anchored here. Nested triggers (e.g.
		 * emu:runFrame inside a frame callback) join this batch. */
		luaContext->aggregateInstructionCount = 0;
		if (luaContext->instructionLimit) {
			luaContext->batchDeadlineUs = _luaQuotaNowUs()
				+ (int64_t) _luaQuotaDeadlineBudgetMs(luaContext->instructionLimit) * 1000;
		} else {
			luaContext->batchDeadlineUs = 0;
		}
	}
}

void mScriptEngineLuaEndCallbackBatch(struct mScriptEngineContext* ctx) {
	if (!ctx || ctx->engine != mSCRIPT_ENGINE_LUA) {
		return;
	}
	struct mScriptEngineContextLua* luaContext = (struct mScriptEngineContextLua*) ctx;
	if (luaContext->batchDepth > 0) {
		--luaContext->batchDepth;
		if (luaContext->batchDepth == 0) {
			luaContext->aggregateInstructionLast = luaContext->aggregateInstructionCount;
			luaContext->batchDeadlineUs = 0;
		}
	}
}

void mScriptEngineLuaGetStats(struct mScriptEngineContext* ctx, struct mScriptLuaStats* stats) {
	if (!stats) {
		return;
	}
	if (!ctx || ctx->engine != mSCRIPT_ENGINE_LUA) {
		memset(stats, 0, sizeof(*stats));
		return;
	}
	struct mScriptEngineContextLua* luaContext = (struct mScriptEngineContextLua*) ctx;
	stats->instructionLimit = luaContext->instructionLimit;
	stats->instructionLast = luaContext->instructionLast;
	stats->aggregateInstructionLast = luaContext->aggregateInstructionLast;
	/* Derived load chunk-run budget (see lua.h): pure functions of the
	 * configured limit, so hosts can observe exactly what a load may
	 * spend. 0 (unlimited) reports 0 for both — the deadline clamp alone
	 * would floor a configured 0 to 50 ms. */
	stats->loadInstructionLimit = _luaQuotaLoadInstructionLimit(luaContext->instructionLimit);
	stats->loadDeadlineMs = luaContext->instructionLimit ? _luaQuotaLoadDeadlineBudgetMs(luaContext->instructionLimit) : 0;
	stats->memoryLimit = luaContext->memoryLimit;
	stats->memoryUsed = luaContext->memoryUsed;
	stats->memoryPeak = luaContext->memoryPeak;
	stats->memoryDenied = luaContext->memoryDenied;
	stats->errorCount = luaContext->errorCount;
	stats->quotaErrorCount = luaContext->quotaErrorCount;
	stats->suppressedLogs = luaContext->suppressedLogs;
	stats->lastErrorCode = luaContext->lastErrorCode;
}
