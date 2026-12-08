#include "../webrtc/src/main.cpp"
#include <cassert>
#include <cstdio>
#include <cstring>

static int expected_event;
static int expected_id;
static std::string expected_data;
static int callbacks;

static void CheckField(lua_State* L, const char* name, const char* expected) {
    lua_getfield(L, 3, name);
    if (expected) {
        assert(lua_type(L, -1) == LUA_TSTRING);
        assert(std::strcmp(lua_tostring(L, -1), expected) == 0);
    } else {
        assert(lua_isnil(L, -1));
    }
    lua_pop(L, 1);
}

static int ReceiveEvent(lua_State* L) {
    assert(lua_tointeger(L, 2) == expected_event);
    assert(lua_istable(L, 3));
    lua_getfield(L, 3, "id");
    assert(lua_type(L, -1) == LUA_TNUMBER);
    assert(lua_tointeger(L, -1) == expected_id);
    lua_pop(L, 1);
    CheckField(L, "signaling", expected_event == EVENT_SIGNALING_DATA ? expected_data.c_str() : nullptr);
    CheckField(L, "label", expected_event == EVENT_SIGNALING_DATA ? nullptr : "events");
    CheckField(L, "msg", expected_event == EVENT_MESSAGE ? expected_data.c_str() : nullptr);
    ++callbacks;
    return 0;
}

#if defined(DM_PLATFORM_HTML5)
// Simulate browser notifications while using the production datachannel-wasm
// callback registration and C++ callbacks. No network connection is opened.
EM_JS(void, InstallBrowserStub, (), {
    globalThis.RTCPeerConnection = class { close() {} };
    globalThis.window = globalThis;
});

EM_JS_DEPS(signaling_test, "$WEBRTC,$getWasmTableEntry");
EM_JS(void, EmitBrowserSignal, (void* peer, const char* first, const char* second, int candidate), {
    var connection = Object.values(WEBRTC.peerConnectionsMap).find(function(value) {
        return value.rtcUserPointer === peer;
    });
    var callback = candidate ? connection.rtcCandidateCallback : connection.rtcDescriptionCallback;
    getWasmTableEntry(callback)(first, second, peer);
});
#endif

int main() {
    lua_State* L = luaL_newstate();
    dmExtension::Params params{L};
    InitializeExtension(&params);
    lua_pushcfunction(L, ReceiveEvent);
    webrtc_callback = dmScript::CreateCallback(L, -1);
    lua_pop(L, 1);
#if defined(DM_PLATFORM_HTML5)
    InstallBrowserStub();
    for (int id : {0, 7, 42}) create_peer(id);
#else
    for (int id : {0, 7, 42}) peer_connection_map[id] = 0;
#endif
    // Interleave several peers, including ID zero, and revisit an earlier peer.
    int expected_callbacks = 0;
    for (int id : {7, 42, 0, 7}) {
        expected_id = id;
        expected_event = EVENT_SIGNALING_DATA;
        for (const char* type : {"offer", "answer"}) {
            expected_data = std::to_string(id) + "@EOS@" + type + "@EOS@test-sdp";
#if defined(DM_PLATFORM_HTML5)
            EmitBrowserSignal(peer_connection_map.at(id).get(), "test-sdp", type, 0);
#else
            OnPcLocalDescription(0, "test-sdp", type, ToUserPtr(id));
#endif
            assert(callbacks == expected_callbacks);
            UpdateExtension(&params);
            assert(callbacks == ++expected_callbacks);
        }
#if defined(DM_PLATFORM_HTML5)
        // The wasm library retains its existing SDP candidate prefix.
        expected_data = std::to_string(id) + "@EOS@candidate@EOS@a=candidate:test@EOS@0";
        EmitBrowserSignal(peer_connection_map.at(id).get(), "candidate:test", "0", 1);
#else
        expected_data = std::to_string(id) + "@EOS@candidate@EOS@candidate:test@EOS@0";
        OnPcLocalCandidate(0, "candidate:test", "0", ToUserPtr(id));
#endif
        assert(callbacks == expected_callbacks);
        UpdateExtension(&params);
        assert(callbacks == ++expected_callbacks);
        assert(lua_gettop(L) == 0);
    }
    expected_id = 42;
    expected_data = "hello";
    for (int event : {EVENT_CHANNEL_OPENED, EVENT_CHANNEL_CLOSED, EVENT_MESSAGE}) {
        expected_event = event;
        HandleCallback(event, expected_id, "events", expected_data);
        assert(callbacks == expected_callbacks);
        UpdateExtension(&params);
        assert(callbacks == ++expected_callbacks);
        assert(lua_gettop(L) == 0);
    }
    assert(callbacks == 15);
    peer_connection_map.clear();
    FinalizeExtension(&params);
    lua_close(L);
    std::printf("%d signaling and channel callback checks passed\n", callbacks);
}
