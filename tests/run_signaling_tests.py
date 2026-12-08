"""Test peer IDs in production signaling callbacks with real Lua and WebRTC.

Requires a Defold DYNAMO_HOME with SDK headers and static libraries.
--wasm checks the HTML5 callbacks in Node with simulated browser signaling events.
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
parser.add_argument('--wasm', action='store_true')
parser.add_argument('--emxx', type=pathlib.Path)
args = parser.parse_args()
if args.dynamo_home is None:
    parser.error('set DYNAMO_HOME or provide --dynamo-home')
sdk = args.dynamo_home.resolve()
os_name = {'Darwin': 'macos', 'Linux': 'linux'}.get(platform.system())
arch = {'arm64': 'arm64', 'aarch64': 'arm64', 'x86_64': 'x86_64'}.get(platform.machine())
if not os_name or not arch:
    raise SystemExit('The standalone runner supports macOS and Linux.')
rtc_platform = f'{arch}-' + ('osx' if os_name == 'macos' else 'linux')
rtc_library = root / 'webrtc/lib' / rtc_platform / ('libdatachannel.a' if os_name == 'macos' else 'libdatachannel.so')
with tempfile.TemporaryDirectory(prefix='webrtc-signaling-') as temporary:
    build = pathlib.Path(temporary)
    includes = [f'-I{root / "tests/support"}', f'-I{sdk / "sdk/include"}', f'-I{root / "webrtc/include"}']
    source = root / 'tests/signaling_peer_id_test.cpp'
    native = build / 'signaling_peer_id_test'
    flags = ['-mmacosx-version-min=15.0', '-framework', 'Security', '-framework', 'CoreFoundation'] if os_name == 'macos' else ['-pthread', f'-Wl,-rpath,{rtc_library.parent}']
    subprocess.run([os.environ.get('CXX', 'c++'), '-std=c++17', '-O2', '-DRTC_STATIC', '-DRTC_ENABLE_MEDIA=0', *includes,
                    str(source), str(sdk / f'lib/{arch}-{os_name}/liblua.a'), str(rtc_library),
                    *flags, '-o', str(native)], check=True)
    subprocess.run([str(native)], check=True, timeout=30)
    if args.wasm:
        emxx = args.emxx
        if emxx is None:
            found = sorted((sdk / 'ext/SDKs').glob('emsdk-*/upstream/emscripten/em++'))
            if not found:
                raise SystemExit('Provide --emxx or install Emscripten in DYNAMO_HOME/ext/SDKs.')
            emxx = found[-1]
        env = dict(os.environ)
        env.setdefault('EM_CACHE', str(build / 'emcache'))
        wasm = build / 'signaling_peer_id_test.js'
        subprocess.run([str(emxx), '-std=c++17', '-O2', '-fexceptions', '-DDM_PLATFORM_HTML5', *includes,
                        str(source), str(sdk / 'lib/wasm-web/liblua.a'),
                        str(root / 'webrtc/lib/wasm-web/libdatachannel-wasm.a'),
                        '--js-library', str(root / 'webrtc/lib/wasm-web/webrtc.js'),
                        '-o', str(wasm)], check=True, env=env)
        subprocess.run(['node', str(wasm)], check=True, timeout=30)
