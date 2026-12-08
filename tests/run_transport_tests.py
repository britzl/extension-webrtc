"""Compile production bindings with real Lua/WebRTC and a minimal engine adapter.

Requires a Defold DYNAMO_HOME with SDK headers and Lua static libraries.
--browser additionally uses Emscripten, Node 22+, and a dedicated headless Chrome.
Only local peer connections and a local test HTTP server are used.
"""
import argparse
import os
import pathlib
import platform
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--dynamo-home', type=pathlib.Path, default=os.environ.get('DYNAMO_HOME'))
parser.add_argument('--browser', action='store_true')
parser.add_argument('--emxx', type=pathlib.Path)
parser.add_argument('--chrome', default='/Applications/Google Chrome.app/Contents/MacOS/Google Chrome')
args = parser.parse_args()
if args.dynamo_home is None:
    parser.error('set DYNAMO_HOME or provide --dynamo-home')
home = args.dynamo_home.resolve()
os_name = {'Darwin': 'macos', 'Linux': 'linux'}.get(platform.system())
arch = {'arm64': 'arm64', 'aarch64': 'arm64', 'x86_64': 'x86_64'}.get(platform.machine())
if not os_name or not arch:
    raise SystemExit('The standalone runner supports macOS and Linux.')
rtc_platform = f'{arch}-' + ('osx' if os_name == 'macos' else 'linux')
rtc_library = root / 'webrtc/lib' / rtc_platform / ('libdatachannel.a' if os_name == 'macos' else 'libdatachannel.so')
with tempfile.TemporaryDirectory(prefix='webrtc-transport-') as temporary:
    build = pathlib.Path(temporary)
    includes = [f'-I{root / "tests/support"}', f'-I{home / "sdk/include"}', f'-I{root / "webrtc/include"}']
    native = build / 'transport_test'
    flags = ['-mmacosx-version-min=15.0', '-framework', 'Security', '-framework', 'CoreFoundation'] if os_name == 'macos' else ['-pthread', f'-Wl,-rpath,{rtc_library.parent}']
    subprocess.run([os.environ.get('CXX', 'c++'), '-std=c++17', '-DRTC_STATIC', '-DRTC_ENABLE_MEDIA=0', *includes,
                    str(root / 'tests/transport_test.cpp'), str(home / f'lib/{arch}-{os_name}/liblua.a'),
                    str(rtc_library), *flags, '-o', str(native)], check=True)
    script = root / 'tests/transport_test.lua'
    subprocess.run([str(native), str(script)], check=True, timeout=40)
    if args.browser:
        emxx = args.emxx
        if emxx is None:
            found = sorted((home / 'ext/SDKs').glob('emsdk-*/upstream/emscripten/em++'))
            if not found: raise SystemExit('Provide --emxx or install Emscripten in DYNAMO_HOME/ext/SDKs.')
            emxx = found[-1]
        env = dict(os.environ)
        env.setdefault('EM_CACHE', str(build / 'emcache'))
        subprocess.run([str(emxx), '-std=c++17', '-fexceptions', '-DDM_PLATFORM_HTML5', *includes,
                        str(root / 'tests/transport_test.cpp'), str(home / 'lib/wasm-web/liblua.a'),
                        str(root / 'webrtc/lib/wasm-web/libdatachannel-wasm.a'),
                        '--js-library', str(root / 'webrtc/lib/wasm-web/webrtc.js'),
                        '-Wl,--wrap=rtcSendMessage',
                        '--preload-file', f'{script}@/transport_test.lua',
                        '-sEXPORTED_RUNTIME_METHODS=ccall', '-sEXPORTED_FUNCTIONS=_main,_malloc,_free',
                        '-sALLOW_MEMORY_GROWTH=1',
                        '-o', str(build / 'transport_test.html')], check=True, env=env)
        subprocess.run(['node', str(root / 'tests/browser_transport_test.mjs'), str(build), str(native),
                        str(script), args.chrome], check=True, timeout=110)
