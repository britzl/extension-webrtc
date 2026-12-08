// Standalone engine adapter: real Lua and real WebRTC, without a Defold window.
#pragma once
#include <cassert>
#include <cstdio>
#include <cstdlib>
extern "C" {
#include <dmsdk/lua/lua.h>
#include <dmsdk/lua/lauxlib.h>
void luaL_openlibs(lua_State*);
}
#define dmLogDebug(...) ((void)0)
#define dmLogInfo(...) ((void)0)
#define dmLogWarning(...) ((void)0)
#define dmLogError(...) ((void)0)
#define DM_LUA_STACK_CHECK(L, n) ((void)0)
#define DM_DECLARE_EXTENSION(...)
namespace dmExtension {
enum Result { RESULT_OK };
struct AppParams {};
struct Params { lua_State* m_L; };
}
namespace dmScript {
struct LuaCallbackInfo { lua_State* L; int ref; };
inline bool fail_callback_creation = false;
inline LuaCallbackInfo* CreateCallback(lua_State* L, int index) {
    luaL_checktype(L, index, LUA_TFUNCTION);
    if (fail_callback_creation) return nullptr;
    lua_pushvalue(L, index);
    return new LuaCallbackInfo{L, luaL_ref(L, LUA_REGISTRYINDEX)};
}
inline void DestroyCallback(LuaCallbackInfo* cb) { luaL_unref(cb->L, LUA_REGISTRYINDEX, cb->ref); delete cb; }
inline bool IsCallbackValid(LuaCallbackInfo* cb) { return cb != nullptr; }
inline lua_State* GetCallbackLuaContext(LuaCallbackInfo* cb) { return cb->L; }
inline bool SetupCallback(LuaCallbackInfo* cb) { lua_rawgeti(cb->L, LUA_REGISTRYINDEX, cb->ref); lua_pushnil(cb->L); return true; }
inline void TeardownCallback(LuaCallbackInfo*) {}
inline void PCall(lua_State* L, int args, int results) {
    if (lua_pcall(L, args, results, 0)) { fprintf(stderr, "%s\n", lua_tostring(L, -1)); exit(1); }
}
}
