# Defold webrtc extension


## About

A quick and easy library that adds support for webrtc to Defold. It makes use of [paullouisageneau's libdatachannel library](https://github.com/paullouisageneau/libdatachannel).

The wasm version is based off of [datachannel-wasm](https://github.com/paullouisageneau/datachannel-wasm).

Supported platforms are WASM, Windows (x86_64), Linux (x86_64), and macOS on Apple Silicon (arm64, macOS 15 or newer).

Note: the required headers and binaries are automatically built and compiled from Github actions. See https://github.com/VitusVeit/extension-webrtc/blob/main/.github/workflows/build-and-sync-libs.yml for how this works.

## Setup

To install the library, simply add it to your project's dependencies list.
Currently there aren't any stable releases, the library is still under a heavy phase of development.

## Usage

When you build the web version, it will be served at http://localhost:43763/html5/index.html as long as defold is open.

The library already features a lua documentation, in the examples folder there is also a small test that uses the defold websocket extension.

Here's a small overview of the extension:

```lua
function webrtc_callback(self, event, data)
    if event == webrtc.EVENT_CHANNEL_OPENED then
        print("Data channel \'" .. data.label .. "\' with " .. data.id .. " created!")
        webrtc.send_message(data.id, data.label, "Hello!")

    elseif event == webrtc.EVENT_CHANNEL_CLOSED then
        print("Data channel \'" .. data.label .. "\' with " .. data.id .. " closed!")

    elseif event == webrtc.EVENT_SIGNALING_DATA then
        server.send(data.signaling)

    elseif event == webrtc.EVENT_MESSAGE then
        print("[" .. data.id .. "] Got message from \'" .. data.label .. "\':" .. data.msg)
    end
end

function on_server_message(self, message)
    webrtc.process_data(message)
end

function init()
    webrtc.set_configuration("stun_url:PORT;turn_url:PORT:USER:PASSWORD", webrtc_callback)
    -- If we're the offerer, create a channel with another peer.
    webrtc.create_channel(peer_id, "my_channel_name", webrtc.TYPE_RELIABLE)
end
```

## HTML5 WebSocket compatibility

Browser builds use Emscripten's built-in WebSocket library through the extension manifest. No separate `websocket.js` shim is shipped, avoiding duplicate symbols when this extension is used alongside Defold's WebSocket extension.

## ICE server configuration

`webrtc.set_configuration()` accepts a semicolon-separated list of `host:port` or `host:port:user:password` entries. Fields must be nonempty, and ports must be integers from 1 to 65535. Invalid entries raise a Lua error and leave the previous configuration unchanged. An empty string clears the server list.

Each successful call replaces and releases the previous Lua callback, allowing its captured state to be garbage collected. Rejected updates keep the active callback. The final callback is released when the extension shuts down.

The configuration and callback lifetime regression tests use the production binding and real Lua/WebRTC libraries. Run them with a Defold source-build SDK; add `--wasm` to also test the HTML5 binding using Emscripten and Node:

```sh
python3 tests/run_ice_configuration_tests.py --dynamo-home /path/to/defold/tmp/dynamo_home --wasm
```

## Signaling peer IDs

Every callback includes `data.id`, the local peer ID. This includes `EVENT_SIGNALING_DATA`, so offers, answers, and ICE candidates can be routed to the correct peer when several connections are active. The encoded `data.signaling` payload is unchanged.

Run the signaling callback regression tests on native and WebAssembly targets with:

```sh
python3 tests/run_signaling_tests.py --dynamo-home /path/to/defold/tmp/dynamo_home --wasm
```

The WebAssembly tests simulate browser signaling notifications in Node and exercise the production callbacks without opening network connections.

## Callback delivery

WebRTC events are queued and delivered to Lua on Defold's main thread during the extension update, on native and HTML5 targets. Native worker callbacks copy event payloads into a synchronized queue; incoming channels are registered and their labels resolved during the update. Events queued during a callback are delivered on a later update. Shutdown discards pending events and rejects new ones.

Run the callback delivery regression tests with:

```sh
python3 tests/run_callback_delivery_tests.py --dynamo-home /path/to/defold/tmp/dynamo_home --wasm
```

The native tests cover concurrent worker callbacks, copied payloads, ordering, deferred incoming-channel registration, a local peer connection, and shutdown. The WebAssembly tests cover deferred dispatch and shutdown in Node.

## Connection cleanup and messages

Close a peer when leaving a session, abandoning negotiation, or handling a connection failure:

```lua
webrtc.close_peer(peer_id)
```

This unregisters its callbacks and releases every data channel and the peer connection. Calling it again for an already closed peer is harmless. Use a fresh local peer ID for each new connection attempt, and reject signaling from previous sessions in your application. All remaining peers and the Lua callback are also released when the extension shuts down.

`webrtc.send_message()` sends text messages on native and browser targets. Use `webrtc.send_binary()` for arbitrary bytes. Both return `true, nil` when accepted by the transport or `false, error` for a missing/closed channel or send failure. Acceptance does not acknowledge remote delivery. Text containing embedded zero bytes is rejected instead of truncated.

On HTML5, the extension wraps `rtcSendMessage` at link time to catch browser send exceptions and report them as Lua failures. The `datachannel-wasm` dependency and its bundled JavaScript remain unmodified.

```lua
local ok, err = webrtc.send_binary(peer_id, "events", messagepack.encode(message))
if not ok then print(err) end
-- In EVENT_MESSAGE, data.binary distinguishes binary frames from text controls.
-- data.msg retains every byte, including zeros and empty binary payloads.
```

Binary messages work on both native and HTML5 targets, including channels created by either peer. The message's frame type and bytes are preserved through the main-thread event queue.

## Transport tests

The standalone runner compiles the production bindings against real Lua/WebRTC libraries with a minimal Defold callback adapter. It requires a Defold source-build `DYNAMO_HOME` containing SDK headers and Lua static libraries. Native tests currently run on macOS and Linux. The optional browser pass requires Emscripten, Node 22+, and Chrome; use `--emxx` and `--chrome` to override their locations.

```sh
python3 tests/run_transport_tests.py --dynamo-home /path/to/defold/tmp/dynamo_home
python3 tests/run_transport_tests.py --dynamo-home /path/to/defold/tmp/dynamo_home --browser
```

Tests verify text and binary frame types, empty binary frames, embedded zeros, all 256 byte values, 16 KiB payloads, send failures, and peer cleanup. The browser pass checks browser-to-browser and native-to-browser delivery in both directions, using a dedicated headless browser profile and local peer connections. Full Defold game builds remain a separate check.
