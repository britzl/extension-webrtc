#include "../webrtc/src/main.cpp"
#include <cassert>
#include <cstdio>

static int Noop(lua_State*) { return 0; }
static int checks = 0;

static void Configure(lua_State* L, const char* text, bool success) {
    auto previous = ice_server_entries;
    auto callback = webrtc_callback;
    lua_pushcfunction(L, LuaSetConfiguration);
    lua_pushstring(L, text);
    lua_pushcfunction(L, Noop);
    int status = lua_pcall(L, 2, 0, 0);
    if ((status == 0) != success) {
        std::fprintf(stderr, "Unexpected result for %s: %s\n", text,
                     status ? lua_tostring(L, -1) : "accepted");
        std::abort();
    }
    if (success) {
        // Release the callback replaced by a successful configuration update.
        if (callback) dmScript::DestroyCallback(callback);
    } else {
        assert(lua_isstring(L, -1) && lua_objlen(L, -1) > 0);
        lua_pop(L, 1);
        assert(webrtc_callback == callback);
        assert(ice_server_entries.size() == previous.size());
        for (size_t i = 0; i < previous.size(); ++i) {
            assert(ice_server_entries[i].hostname == previous[i].hostname);
            assert(ice_server_entries[i].port == previous[i].port);
            assert(ice_server_entries[i].hasCredentials == previous[i].hasCredentials);
            assert(ice_server_entries[i].username == previous[i].username);
            assert(ice_server_entries[i].password == previous[i].password);
        }
    }
    assert(lua_gettop(L) == 0);
    ++checks;
}

int main() {
    lua_State* L = luaL_newstate();
    Configure(L, "", true);
    assert(ice_server_entries.empty());
    Configure(L, "stun.example.com:3478", true);
    assert(ice_server_entries.size() == 1 && ice_server_entries[0].port == 3478);
    Configure(L, "low:1;high:65535", true);
    assert(ice_server_entries.size() == 2 && ice_server_entries[0].port == 1 && ice_server_entries[1].port == 65535);
    Configure(L, "stun.example.com:3478;turn.example.com:5349:user:password", true);
    assert(ice_server_entries.size() == 2 && ice_server_entries[1].hasCredentials);
    assert(ice_server_entries[1].username == "user" && ice_server_entries[1].password == "password");
    const char* invalid[] = {
        "host", ":3478", "host:", "host::3478", "host:3478:",
        "host:3478:user", "host:3478:user:", "host:3478::password",
        "host:3478:user:password:extra", "host:abc", "host:12abc",
        "host:0", "host:-1", "host:65536", "host:1.5",
        "host:99999999999999999999999999999999999999999999999999999",
        "valid:3478;invalid", "valid:3478;invalid:99999"
    };
    for (const char* text : invalid) Configure(L, text, false);
    Configure(L, "", true);
    assert(ice_server_entries.empty());
    dmScript::DestroyCallback(webrtc_callback);
    webrtc_callback = nullptr;
    lua_close(L);
    std::printf("%d ICE configuration checks passed\n", checks);
}
