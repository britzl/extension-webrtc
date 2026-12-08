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
    if (!success) {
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

static void RunLua(lua_State* L, const char* code) {
    if (luaL_dostring(L, code)) {
        std::fprintf(stderr, "%s\n", lua_tostring(L, -1));
        std::abort();
    }
    assert(lua_gettop(L) == 0);
}

static void CheckCallbackLifetime(lua_State* L) {
    luaL_openlibs(L);
    dmExtension::Params params{L};
    InitializeExtension(&params);
    peer_connection_map[1] = {};
    RunLua(L, R"(
        weak_callbacks = setmetatable({}, { __mode = 'v' })
        weak_states = setmetatable({}, { __mode = 'v' })
        delivered = 0
        local function install(id)
            local state = { id = id }
            local callback = function() delivered = state.id end
            weak_callbacks[id] = callback
            weak_states[id] = state
            webrtc.set_configuration('', callback)
        end
        for id = 1, 20 do
            install(id)
            collectgarbage('collect')
            assert(weak_callbacks[id] ~= nil and weak_states[id] ~= nil)
            if id > 1 then
                assert(weak_callbacks[id - 1] == nil, 'old callback retained')
                assert(weak_states[id - 1] == nil, 'captured state retained')
            end
        end
        assert(not pcall(webrtc.set_configuration, 'ignored:3478', false))
        do
            local state = {}
            local callback = function() return state end
            weak_callbacks.rejected = callback
            weak_states.rejected = state
            assert(not pcall(webrtc.set_configuration, 'invalid', callback))
        end
        collectgarbage('collect')
        assert(weak_callbacks.rejected == nil, 'rejected callback retained')
        assert(weak_states.rejected == nil, 'rejected captured state retained')
        assert(weak_callbacks[20] ~= nil and weak_states[20] ~= nil)
    )");
    assert(ice_server_entries.empty());

    // Defold can fail to create a callback when its script context is invalid.
    dmScript::fail_callback_creation = true;
    Configure(L, "ignored:3478", false);
    dmScript::fail_callback_creation = false;
    HandleCallback(EVENT_CHANNEL_OPENED, 1, "events");
    RunLua(L, "assert(delivered == 0)");
    UpdateExtension(&params);
    RunLua(L, "assert(delivered == 20)");

    peer_connection_map.clear();
    FinalizeExtension(&params);
    assert(webrtc_callback == nullptr);
    FinalizeExtension(&params);
    HandleCallback(EVENT_CHANNEL_OPENED, 1, "events");
    UpdateExtension(&params);
    RunLua(L, R"(
        collectgarbage('collect')
        assert(weak_callbacks[20] == nil, 'callback retained after shutdown')
        assert(weak_states[20] == nil, 'captured state retained after shutdown')
        assert(delivered == 20)
    )");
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
    CheckCallbackLifetime(L);
    lua_close(L);
    std::printf("%d ICE configuration checks and callback lifetime checks passed\n", checks);
}
