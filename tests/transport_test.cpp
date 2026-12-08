// Exercise the production Lua bindings, event queue and WebRTC implementation.
#include "../webrtc/src/main.cpp"
#include <chrono>
#include <thread>
#if !defined(DM_PLATFORM_HTML5)
#include <sys/select.h>
#include <unistd.h>
#endif
static lua_State* test_lua;
static dmExtension::Params test_params;
static int ticks;
static bool interop;
#if defined(DM_PLATFORM_HTML5)
static std::vector<std::weak_ptr<rtc::PeerConnection>> captured_peers;
static std::vector<std::weak_ptr<rtc::DataChannel>> captured_channels;
#else
static std::vector<int> captured_peers;
static std::vector<int> captured_channels;
#endif
static void CapturePeer(int id) {
    captured_peers.push_back(peer_connection_map.at(id));
    for (const auto& channel : data_channel_map.at(id))
        captured_channels.push_back(channel.second);
}
static int CapturePeerFromLua(lua_State* L) {
    CapturePeer(luaL_checkinteger(L, 1));
    return 0;
}
static void CheckResourcesReleased() {
    assert(peer_connection_map.empty());
    assert(data_channel_map.empty());
#if defined(DM_PLATFORM_HTML5)
    for (const auto& peer : captured_peers) assert(peer.expired());
    for (const auto& channel : captured_channels) assert(channel.expired());
#else
    for (int peer : captured_peers) assert(rtcGetUserPointer(peer) == nullptr);
    for (int channel : captured_channels) assert(rtcGetUserPointer(channel) == nullptr);
#endif
    captured_peers.clear();
    captured_channels.clear();
}
static int SetSendFailure(lua_State* L) {
#if defined(DM_PLATFORM_HTML5)
    bool enabled = lua_toboolean(L, 1);
    EM_ASM({
        if ($0) {
            globalThis.testOriginalSend = RTCDataChannel.prototype.send;
            RTCDataChannel.prototype.send = function() { throw new DOMException('Test buffer full', 'OperationError'); };
        } else {
            RTCDataChannel.prototype.send = globalThis.testOriginalSend;
        }
    }, enabled);
#endif
    return 0;
}
static int SendSignal(lua_State* L) {
    size_t length;
    const char* data = luaL_checklstring(L, 1, &length);
#if defined(DM_PLATFORM_HTML5)
    EM_ASM({ (globalThis.testSignals ||= []).push(UTF8ToString($0)); }, data);
#else
    fputs("SIGNAL ", stdout);
    for (size_t i = 0; i < length; ++i) printf("%02x", (unsigned char)data[i]);
    putchar('\n'); fflush(stdout);
#endif
    return 0;
}
extern "C" {
#if defined(DM_PLATFORM_HTML5)
EMSCRIPTEN_KEEPALIVE
#endif
void test_signal(const char* signal) {
    lua_getglobal(test_lua, "receive_signal");
    lua_pushstring(test_lua, signal);
    dmScript::PCall(test_lua, 1, 0);
}
}

static void tick() {
#if !defined(DM_PLATFORM_HTML5)
    if (interop) {
        fd_set input; FD_ZERO(&input); FD_SET(STDIN_FILENO, &input);
        timeval timeout = {0, 0};
        if (select(STDIN_FILENO + 1, &input, nullptr, nullptr, &timeout) > 0) {
            char hex[131072];
            if (fgets(hex, sizeof(hex), stdin)) {
                std::string bytes;
                for (size_t i = 0; hex[i] && hex[i] != '\n'; i += 2) {
                    unsigned int byte;
                    if (sscanf(hex + i, "%2x", &byte) != 1) exit(1);
                    bytes.push_back(static_cast<char>(byte));
                }
                test_signal(bytes.c_str());
            }
        }
    }
#endif
    UpdateExtension(&test_params);
    lua_getglobal(test_lua, "finished");
    bool done = lua_toboolean(test_lua, -1);
    lua_pop(test_lua, 1);
    if (done || ++ticks > 3000) {
        if (done) {
            // Explicit close must release resources, including browser callback cycles.
            CheckResourcesReleased();
            // Shutdown must also release a peer left in negotiation.
            create_channel(99, "shutdown", TYPE_RELIABLE);
            CapturePeer(99);
        }
        FinalizeExtension(&test_params);
        if (!done) { fprintf(stderr, "Transport test timed out\n"); exit(1); }
        CheckResourcesReleased();
        puts("Binary and text transport tests passed");
#if defined(DM_PLATFORM_HTML5)
        emscripten_cancel_main_loop();
        EM_ASM({ globalThis.testPassed = true; });
#else
        lua_close(test_lua);
        exit(0);
#endif
    }
}
int main(int argc, char** argv) {
    setvbuf(stdin, nullptr, _IONBF, 0);
    test_lua = luaL_newstate();
    luaL_openlibs(test_lua);
    test_params.m_L = test_lua;
    InitializeExtension(&test_params);
    lua_pushcfunction(test_lua, SendSignal);
    lua_setglobal(test_lua, "test_send_signal");
    lua_pushcfunction(test_lua, CapturePeerFromLua);
    lua_setglobal(test_lua, "test_capture_peer");
#if defined(DM_PLATFORM_HTML5)
    lua_pushcfunction(test_lua, SetSendFailure);
    lua_setglobal(test_lua, "test_send_failure");
    interop = EM_ASM_INT({ return location.search.includes("interop") ? 1 : 0; });
    if (interop) lua_pushinteger(test_lua, 2);
#else
    interop = argc > 2;
    if (interop) lua_pushinteger(test_lua, 1);
#endif
    if (interop) lua_setglobal(test_lua, "test_peer_id");
    const char* script = argc > 1 ? argv[1] : "/transport_test.lua";
    if (luaL_dofile(test_lua, script)) { fprintf(stderr, "%s\n", lua_tostring(test_lua, -1)); return 1; }
#if defined(DM_PLATFORM_HTML5)
    EM_ASM({ globalThis.testReady = true; });
    emscripten_set_main_loop(tick, 100, true);
#else
    while (true) { tick(); std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
#endif
}
