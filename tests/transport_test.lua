local bytes = {}
for i = 0, 255 do bytes[#bytes + 1] = string.char(i) end
local all_bytes = table.concat(bytes)
local cases = {
    { binary = false, data = '' },
    { binary = false, data = 'Text control: hello \195\165\228\184\150\231\149\140' },
    { binary = true, data = '' },
    { binary = true, data = all_bytes },
    { binary = true, data = all_bytes:rep(64) },
    { binary = true, data = '\130\164type\164ping\167ping_id\0' },
}
local received = { [1] = 0, [2] = 0 }
local sent, acknowledged = {}, {}
function receive_signal(signal)
    assert(test_peer_id)
    webrtc.process_data(signal:gsub('^%d+@EOS@', test_peer_id .. '@EOS@'))
end
local function complete(id)
    local done = test_peer_id and received[id] == #cases and acknowledged[id]
        or not test_peer_id and received[1] == #cases and received[2] == #cases
    if done then
        webrtc.close_peer(1)
        webrtc.close_peer(2)
        webrtc.close_peer(1) -- already closed
        webrtc.close_peer(999) -- unknown peer
        local ok, err = webrtc.send_binary(id, 'test', all_bytes)
        assert(not ok and type(err) == 'string')
        finished = true
    end
end
webrtc.set_configuration('', function(_, event, data)
    assert(type(data.id) == 'number')
    if event == webrtc.EVENT_SIGNALING_DATA then
        if test_peer_id then test_send_signal(data.signaling)
        else
            local other = data.id == 1 and 2 or 1
            webrtc.process_data(data.signaling:gsub('^%d+@EOS@', other .. '@EOS@'))
        end
    elseif event == webrtc.EVENT_CHANNEL_OPENED then
        if sent[data.id] then return end
        sent[data.id] = true
        test_capture_peer(data.id)
        local ok, err = webrtc.send_message(data.id, data.label, 'text\0cannot truncate')
        assert(not ok and type(err) == 'string')
        if test_send_failure then
            test_send_failure(true)
            for _, send in ipairs({ webrtc.send_message, webrtc.send_binary }) do
                ok, err = send(data.id, data.label, 'test')
                assert(not ok and type(err) == 'string', 'browser send exception escaped')
            end
            test_send_failure(false)
        end
        for _, case in ipairs(cases) do
            local send = case.binary and webrtc.send_binary or webrtc.send_message
            local success, failure = send(data.id, data.label, case.data)
            assert(success and failure == nil, failure)
        end
    elseif event == webrtc.EVENT_MESSAGE then
        if test_peer_id and not data.binary and data.msg == 'transport_ack' then
            acknowledged[data.id] = true
            complete(data.id)
            return
        end
        received[data.id] = received[data.id] + 1
        local case = assert(cases[received[data.id]], 'unexpected message')
        assert(data.binary == case.binary, 'wrong frame type')
        assert(data.msg == case.data, 'payload bytes changed')
        if test_peer_id and received[data.id] == #cases then
            assert(webrtc.send_message(data.id, data.label, 'transport_ack'))
        end
        complete(data.id)
    end
end)
local ok, err = webrtc.send_binary(999, 'test', all_bytes)
assert(not ok and type(err) == 'string')
if test_peer_id == 2 then return end
webrtc.create_channel(1, 'test', webrtc.TYPE_RELIABLE)
ok, err = webrtc.send_binary(1, 'test', all_bytes)
assert(not ok and type(err) == 'string') -- not open yet
ok, err = webrtc.send_binary(1, 'missing', all_bytes)
assert(not ok and type(err) == 'string')
