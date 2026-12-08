// Uses a dedicated headless Chrome profile; never attaches to a user's browser.
import { spawn } from 'node:child_process';
import { createServer } from 'node:http';
import { readFile, mkdtemp, rm } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import path from 'node:path';
import readline from 'node:readline';
const [build, executable, script, chromePath] = process.argv.slice(2);
const sleep = ms => new Promise(resolve => setTimeout(resolve, ms));
const profile = await mkdtemp(path.join(tmpdir(), 'webrtc-test-chrome-'));
let chrome, native;
const server = createServer(async (req, res) => {
  const name = new URL(req.url, 'http://localhost').pathname;
  if (!/^\/transport_test\.(html|js|wasm|data)$/.test(name)) { res.writeHead(404).end(); return; }
  try {
    const mime = { '.html': 'text/html', '.js': 'application/javascript', '.wasm': 'application/wasm', '.data': 'application/octet-stream' };
    res.setHeader('Content-Type', mime[path.extname(name)]);
    res.end(await readFile(path.join(build, name.slice(1))));
  } catch { res.writeHead(404).end(); }
});
function connect(url) {
  return new Promise((resolve, reject) => {
    const socket = new WebSocket(url), pending = new Map(); let seq = 0;
    socket.onopen = () => resolve({
      call(method, params = {}) {
        const id = ++seq;
        return new Promise((done, fail) => { pending.set(id, { done, fail }); socket.send(JSON.stringify({ id, method, params })); });
      }, close: () => socket.close()
    });
    socket.onerror = reject;
    socket.onmessage = ({ data }) => {
      const message = JSON.parse(data), waiter = pending.get(message.id);
      if (waiter) { pending.delete(message.id); message.error ? waiter.fail(new Error(JSON.stringify(message.error))) : waiter.done(message.result); }
      if (message.method === 'Runtime.exceptionThrown') console.error(JSON.stringify(message.params.exceptionDetails));
    };
  });
}
try {
  await new Promise(resolve => server.listen(0, '127.0.0.1', resolve));
  chrome = spawn(chromePath, ['--headless=new', '--disable-gpu', '--no-first-run', '--no-default-browser-check', '--remote-debugging-port=0', `--user-data-dir=${profile}`, 'about:blank'], { stdio: ['ignore', 'ignore', 'pipe'] });
  const debuggerUrl = await new Promise((resolve, reject) => {
    const timeout = setTimeout(() => reject(new Error('Chrome startup timed out')), 15000);
    chrome.on('error', reject);
    chrome.stderr.on('data', data => {
      const match = data.toString().match(/DevTools listening on (ws:\/\/[^\s]+)/);
      if (match) { clearTimeout(timeout); resolve(match[1]); }
    });
  });
  const debuggerHost = new URL(debuggerUrl).host;
  for (const interop of [false, true]) {
    const page = await (await fetch(`http://${debuggerHost}/json/new?about:blank`, { method: 'PUT' })).json();
    const cdp = await connect(page.webSocketDebuggerUrl);
    await cdp.call('Runtime.enable');
    const url = `http://127.0.0.1:${server.address().port}/transport_test.html${interop ? '?interop' : ''}`;
    await cdp.call('Page.navigate', { url });
    const evaluate = async expression => {
      const response = await cdp.call('Runtime.evaluate', { expression, returnByValue: true });
      if (response.exceptionDetails) throw new Error(JSON.stringify(response.exceptionDetails));
      return response.result.value;
    };
    const deadline = Date.now() + 40000;
    while (!await evaluate('Boolean(globalThis.testReady)')) {
      if (Date.now() > deadline) throw new Error('WASM startup timed out');
      await sleep(50);
    }
    let nativePassed = !interop, nativeExit, incoming = [];
    if (interop) {
      native = spawn(executable, [script, 'interop'], { stdio: ['pipe', 'pipe', 'pipe'] });
      native.stdin.on('error', () => {});
      native.stderr.on('data', data => process.stderr.write(data));
      native.on('exit', code => { nativeExit = code; });
      readline.createInterface({ input: native.stdout }).on('line', line => {
        if (line.startsWith('SIGNAL ')) incoming.push(Buffer.from(line.slice(7), 'hex').toString());
        else if (line.includes('transport tests passed')) nativePassed = true;
        else console.log(line);
      });
    }
    let browserPassed = false;
    while (!browserPassed || !nativePassed) {
      if (Date.now() > deadline) throw new Error(`Transport test timed out: interop=${interop}`);
      if (interop && nativeExit !== undefined && nativeExit !== 0) throw new Error(`Native test failed: ${nativeExit}`);
      for (const signal of incoming.splice(0)) {
        await evaluate(`Module.ccall('test_signal', null, ['string'], [${JSON.stringify(signal)}])`);
      }
      for (const signal of await evaluate('(globalThis.testSignals || []).splice(0)')) {
        native.stdin.write(Buffer.from(signal).toString('hex') + '\n');
      }
      browserPassed = await evaluate('Boolean(globalThis.testPassed)');
      await sleep(20);
    }
    console.log(interop ? 'Native <-> HTML5 binary and text tests passed' : 'HTML5 <-> HTML5 binary and text tests passed');
    cdp.close();
  }
} finally {
  if (native && native.exitCode === null) native.kill();
  if (chrome) { const exited = new Promise(resolve => chrome.once('exit', resolve)); chrome.kill(); await Promise.race([exited, sleep(3000)]); }
  server.close();
  await rm(profile, { recursive: true, force: true, maxRetries: 3 });
}
