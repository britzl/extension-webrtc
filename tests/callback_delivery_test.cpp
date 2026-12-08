// Exercise the production queue and Lua dispatcher, including native workers.
#include "../webrtc/src/main.cpp"
#include <cassert>
#include <chrono>
#include <cstdio>
#include <thread>

static dmExtension::Params params;
static const auto main_thread = std::this_thread::get_id();
static int callbacks;
static bool enqueue_again;
static bool concurrent;
static bool loopback;
static int next_message[4] = {};
static int opened[2] = {};
static int received[2] = {};

struct ExpectedEvent {
    int event;
    int id;
    std::string label;
    std::string data;
};
static std::deque<ExpectedEvent> expected;

static std::string Field(lua_State* L, const char* name) {
    lua_getfield(L, 3, name);
    assert(lua_type(L, -1) == LUA_TSTRING);
    std::string value = lua_tostring(L, -1);
    lua_pop(L, 1);
    return value;
}

static int ReceiveEvent(lua_State* L) {
    assert(std::this_thread::get_id() == main_thread);
    ++callbacks;
    int event = lua_tointeger(L, 2);
    lua_getfield(L, 3, "id");
    int id = lua_tointeger(L, -1);
    lua_pop(L, 1);
#if !defined(DM_PLATFORM_HTML5)
    if (loopback) {
        assert(id == 101 || id == 102);
        if (event == EVENT_SIGNALING_DATA) {
            std::string signal = Field(L, "signaling");
            process_data(std::to_string(id == 101 ? 102 : 101) + signal.substr(signal.find("@EOS@")));
        } else {
            assert(Field(L, "label") == "events");
            if (event == EVENT_CHANNEL_OPENED) {
                assert(++opened[id - 101] == 1);
                lua_pushcfunction(L, LuaSendMessage);
                lua_pushinteger(L, id);
                lua_pushstring(L, "events");
                lua_pushstring(L, "queued message");
                dmScript::PCall(L, 3, 0);
            } else if (event == EVENT_MESSAGE) {
                assert(Field(L, "msg") == "queued message");
                assert(++received[id - 101] == 1);
            }
        }
        return 0;
    }
#endif
    if (concurrent) {
        assert(event == EVENT_MESSAGE && id >= 0 && id < 4);
        assert(Field(L, "label") == "events");
        assert(Field(L, "msg") == std::to_string(next_message[id]++));
        return 0;
    }
    assert(!expected.empty());
    auto wanted = expected.front();
    expected.pop_front();
    assert(event == wanted.event && id == wanted.id);
    if (event == EVENT_SIGNALING_DATA) assert(Field(L, "signaling") == wanted.data);
    else assert(Field(L, "label") == wanted.label);
    if (event == EVENT_MESSAGE) assert(Field(L, "msg") == wanted.data);
    if (enqueue_again) {
        enqueue_again = false;
        HandleCallback(EVENT_MESSAGE, id, "events", "next update");
    }
    return 0;
}

static void Drain() {
    UpdateExtension(&params);
    assert(lua_gettop(params.m_L) == 0);
}

#if !defined(DM_PLATFORM_HTML5)
static void CheckWorkers() {
    concurrent = true;
    std::vector<std::thread> workers;
    for (int id = 0; id < 4; ++id) {
        peer_connection_map[id] = 0;
        data_channel_map[id]["events"] = 1000 + id;
        workers.emplace_back([id] {
            for (int i = 0; i < 250; ++i) {
                std::string message = std::to_string(i);
                OnDcMessage(1000 + id, message.c_str(), message.size(), ToUserPtr(id));
                message.assign("overwritten");
            }
        });
    }
    for (auto& worker : workers) worker.join();
    assert(callbacks == 0);
    Drain();
    assert(callbacks == 1000);
    for (int count : next_message) assert(count == 250);
    concurrent = false;
    peer_connection_map.clear();
    data_channel_map.clear();
}

static void CheckIncomingChannel() {
    rtcConfiguration configuration = {};
    configuration.disableAutoNegotiation = true;
    int pc = rtcCreatePeerConnection(&configuration);
    int dc = rtcCreateDataChannel(pc, "");
    assert(pc >= 0 && dc >= 0);
    peer_connection_map[55] = pc;
    std::thread([=] { OnPcDataChannel(pc, dc, ToUserPtr(55)); }).join();
    assert(data_channel_map.count(55) == 0);
    Drain();
    const std::string label = "dc_" + std::to_string(dc);
    assert(data_channel_map.at(55).at(label) == dc);
    expected.push_back({EVENT_CHANNEL_OPENED, 55, label, ""});
    expected.push_back({EVENT_CHANNEL_CLOSED, 55, label, ""});
    int before = callbacks;
    std::thread([=] { OnDcOpen(dc, ToUserPtr(55)); OnDcClosed(dc, ToUserPtr(55)); }).join();
    assert(callbacks == before);
    Drain();
    assert(expected.empty());
    rtcSetClosedCallback(dc, nullptr);
    rtcDeleteDataChannel(dc);
    rtcDeletePeerConnection(pc);
    data_channel_map.clear();
    peer_connection_map.clear();
}

static void CheckLocalConnection() {
    loopback = true;
    create_channel(101, "events", TYPE_RELIABLE);
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
    while ((received[0] == 0 || received[1] == 0) && std::chrono::steady_clock::now() < deadline) {
        Drain();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    assert(opened[0] == 1 && opened[1] == 1);
    assert(received[0] == 1 && received[1] == 1);
    for (auto& peer : data_channel_map) {
        for (auto& channel : peer.second) {
            rtcSetOpenCallback(channel.second, nullptr);
            rtcSetClosedCallback(channel.second, nullptr);
            rtcSetMessageCallback(channel.second, nullptr);
            rtcDeleteDataChannel(channel.second);
        }
    }
    for (auto& peer : peer_connection_map) {
        rtcSetLocalDescriptionCallback(peer.second, nullptr);
        rtcSetLocalCandidateCallback(peer.second, nullptr);
        rtcSetDataChannelCallback(peer.second, nullptr);
        rtcDeletePeerConnection(peer.second);
    }
    peer_connection_map.clear();
    data_channel_map.clear();
    Drain();
    loopback = false;
}
#endif

int main() {
    params.m_L = luaL_newstate();
    InitializeExtension(&params);
    lua_pushcfunction(params.m_L, ReceiveEvent);
    webrtc_callback = dmScript::CreateCallback(params.m_L, -1);
    lua_pop(params.m_L, 1);
#if !defined(DM_PLATFORM_HTML5)
    CheckWorkers();
    CheckIncomingChannel();
    CheckLocalConnection();
#endif
    peer_connection_map[42] = {};
    int before = callbacks;
    expected.push_back({EVENT_MESSAGE, 42, "events", "first update"});
    expected.push_back({EVENT_MESSAGE, 42, "events", "next update"});
    enqueue_again = true;
    HandleCallback(EVENT_MESSAGE, 42, "events", "first update");
    assert(callbacks == before);
    Drain();
    assert(callbacks == before + 1 && expected.size() == 1);
    Drain();
    assert(callbacks == before + 2 && expected.empty());

    // Events for removed peers must not reach Lua.
    HandleCallback(EVENT_MESSAGE, 42, "events", "stale");
    peer_connection_map.clear();
    before = callbacks;
    Drain();
    assert(callbacks == before);
#if !defined(DM_PLATFORM_HTML5)
    rtcConfiguration configuration = {};
    configuration.disableAutoNegotiation = true;
    int pc = rtcCreatePeerConnection(&configuration);
    int orphan = rtcCreateDataChannel(pc, "orphan");
    OnPcDataChannel(pc, orphan, ToUserPtr(42));
    Drain();
    char label[32];
    assert(rtcGetDataChannelLabel(orphan, label, sizeof(label)) < 0);
    int pending = rtcCreateDataChannel(pc, "pending");
    int rejected = rtcCreateDataChannel(pc, "rejected");
    OnPcDataChannel(pc, pending, ToUserPtr(42));
#endif
    HandleCallback(EVENT_MESSAGE, 42, "events", "discarded on shutdown");
    FinalizeExtension(&params);
    assert(!webrtc_callback && pending_events.empty());
    HandleCallback(EVENT_MESSAGE, 42, "events", "after shutdown");
#if !defined(DM_PLATFORM_HTML5)
    std::thread([=] { OnPcDataChannel(pc, rejected, ToUserPtr(42)); }).join();
    assert(rtcGetDataChannelLabel(pending, label, sizeof(label)) < 0);
    assert(rtcGetDataChannelLabel(rejected, label, sizeof(label)) < 0);
    rtcDeletePeerConnection(pc);
#endif
    assert(pending_events.empty());
    Drain();
    assert(callbacks == before);
    FinalizeExtension(&params);
    lua_close(params.m_L);
    std::printf("Main-thread callback delivery checks passed (%d callbacks)\n", callbacks);
}
