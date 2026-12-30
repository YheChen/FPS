// Loads the built WebAssembly client in a headless browser and fails if it is
// not actually rendering.
//
// Why this exists: `cmake --build --preset web` succeeding proves almost
// nothing. Every web-only defect this project has shipped compiled cleanly
// under emcc and broke at runtime in the browser --
//
//   * a `sampler2DShadow` uniform with no precision qualifier (GLSL ES needs
//     one; desktop GLSL does not), so every shader using it failed to compile
//   * a 0x0 canvas at startup, so PostFx::create failed and the client exited
//     before drawing a frame
//   * dynamically indexing a uniform array in the skinning shader, which is
//     fine on desktop GL and a ~1000x cliff in WebGL
//   * a `web` preset with no toolchain file, which quietly produced a native
//     binary -- so "the web build is clean" had been vacuous for weeks
//
// All four are invisible to the compiler and obvious the moment something
// watches frames go by. That is all this does.
//
// Node, not Python, only because driving the DevTools protocol needs a
// WebSocket client and Node has had one built in since v22 -- the alternative
// was a pip dependency. Same rule as the rest of tools/: no install step.
//
// Requires Node 22+ (global WebSocket) and a Chrome or Chromium on the system.
//
// Usage:
//   node tools/web_smoke.mjs [--dir build/web/game] [--chrome /path/to/chrome]
//                            [--zero-canvas] [--keep-open] [--verbose]
//                            [--ui [--screenshots DIR]] [--map maps/NAME.glb]
//
//   --zero-canvas  hold the canvas at zero height for the first few seconds,
//                  recreating the startup race deliberately (CI runs both).
//   --ui           exercise the menus and offline practice at 1280x720.
//   --surf         load Surf through its public URL. Add --course skyline for the course.
//   --measure      measure first and repeat visits to the lobby.
//   --delay-ms N   add N ms before each HTTP response with --measure.
//   --pwa          also verify installation, offline play and updates.
//   --zombie-run   play Cold Store offline with three allied bots to round ten.
//   --horde PATH   benchmark 48 actors in the courtyard (baseline or instanced).
//   --callouts M   join a bot match and log caption and music events for mode M.
//   --frame-study before|after  collect the fixed render path and a matching
//                  PNG with --map maps/coldstore.glb or --horde instanced,
//                  --quality and --screenshots DIR.
//   --quality Q    override AO, shadows and fog together (off, low, high).
//   --bots N       start a local TDM match and check that the player joins.
//   --full-match   wait for the authoritative scoreboard with --bots.
//   --screenshots  save a PNG at each UI step in the given directory.

import { createServer } from 'node:http';
import { spawn } from 'node:child_process';
import { readFile, mkdtemp, rm, readdir, mkdir, writeFile } from 'node:fs/promises';
import { existsSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join, extname, resolve, normalize, sep } from 'node:path';
import { createHash } from 'node:crypto';
import { checkVisits } from './pwa_smoke.mjs';

// --- thresholds ------------------------------------------------------------
//
// Deliberately loose. These separate "working" from "catastrophically broken",
// which is the only distinction a software rasteriser on a shared CI runner
// can make honestly. A 20% rendering regression will not trip them, and
// pretending otherwise would just make the job flaky.

// A frame of the arena quantised to 5 bits per channel measures 300-380
// populated buckets (M4 Mac 375, GitHub runner 297); a flat clear colour
// measures 1. The gap either side of the floor is enormous in both directions,
// so it sits an order of magnitude below the lowest observed value rather than
// hugging it -- the palette shifts legitimately with resolution and driver.
const MIN_DISTINCT_COLORS = 32;

// Measured healthy frame rates, both under SwiftShader:
//
//   M4 Mac, local          ~40 fps
//   GitHub ubuntu-latest   5.5-7 fps
//
// and the historical uniform-array cliff, on a developer machine, 0.67 fps.
//
// The floor is set from the SLOWEST healthy environment, not the fastest: a
// shared CI runner is 6-7x slower than a laptop and varies run to run, so a
// floor calibrated locally would fail on a noisy neighbour rather than on a
// regression. At 1 fps this catches roughly a 5x slowdown or worse on the
// runner, and anything more severe than ~10x never reaches the fingerprint at
// all, so the startup check fires first. It is a backstop for the middle band,
// not a benchmark -- raising it buys flakiness, not sensitivity.
const MIN_FPS = 1;
const STARTUP_TIMEOUT_MS = 90_000;  // generous: a cold runner compiling wasm
// Long enough that even a barely-passing client contributes a usable number of
// frames to the average rather than three.
const MEASURE_MS = 8_000;

const args = process.argv.slice(2);
const flag = (name, fallback = null) => {
    const i = args.indexOf(name);
    return i >= 0 && i + 1 < args.length ? args[i + 1] : fallback;
};
const has = (name) => args.includes(name);

const VERBOSE = has('--verbose');
const KEEP_OPEN = has('--keep-open');
const PWA = has('--pwa');
const MEASURE = PWA || has('--measure');
const DELAY_MS = Number(flag('--delay-ms', has('--delay-ms') ? NaN : 0));
const UI = has('--ui') || PWA;
// Optional practice-map benchmark. Keep the published page and regular CI run untouched.
const MAP = flag('--map');
const HORDE = flag('--horde');
const ZOMBIE_RUN = has('--zombie-run');
const CALLOUTS = flag('--callouts');
const SURF = has('--surf');
const COURSE = flag('--course', 'lab');
if (has('--course') && (!SURF || !['lab', 'skyline'].includes(COURSE))) {
    throw new Error('Use --surf --course lab|skyline');
}
if (SURF && (HORDE || MAP || UI || has('--connect') || has('--bots') ||
             MEASURE || ZOMBIE_RUN || CALLOUTS)) {
    throw new Error('Use --surf on its own with --quality and optional --screenshots');
}
if (has('--callouts') && (!/^[a-z]+$/.test(CALLOUTS ?? '') || MAP || HORDE || ZOMBIE_RUN ||
                          UI || has('--connect') || has('--bots') || MEASURE)) {
    throw new Error('Use --callouts MODE with --quality');
}
if (ZOMBIE_RUN && (HORDE || MAP || UI || has('--connect') || has('--bots') || MEASURE)) {
    throw new Error('Use --zombie-run on its own with --quality');
}
if (has('--horde') && (!['baseline', 'instanced'].includes(HORDE) ||
                       MAP || UI || has('--connect') || has('--bots'))) {
    throw new Error('Use --horde baseline|instanced on its own with --quality');
}
// --connect HOST:PORT joins a running server instead of a local view, and
// --settle-ms waits before the frame-rate window (e.g. for a horde to gather).
const CONNECT = flag('--connect');
if (has('--connect') && !/^[a-zA-Z0-9.-]+:[0-9]+$/.test(CONNECT ?? '')) {
    throw new Error('--connect takes HOST:PORT');
}
const SETTLE_MS = Number(flag('--settle-ms', 0));
// --yaw R holds the connected client's view at R radians.
const YAW = flag('--yaw');
if (has('--yaw') && (!CONNECT || !Number.isFinite(Number(YAW)))) {
    throw new Error('Use --connect HOST:PORT --yaw RADIANS');
}
if (has('--map') && !/^maps\/[a-zA-Z0-9_-]+\.glb$/.test(MAP)) {
    throw new Error('Expected --map maps/NAME.glb');
}
const SCREENSHOTS = flag('--screenshots');
const ZERO_CANVAS = has('--zero-canvas');
const FRAME_STUDY = flag('--frame-study');
if (has('--frame-study') && (!['before', 'after'].includes(FRAME_STUDY) ||
    (MAP !== 'maps/coldstore.glb' && HORDE !== 'instanced') ||
    !['off', 'low', 'high'].includes(flag('--quality')) ||
    !SCREENSHOTS || UI || MEASURE || CONNECT || has('--bots') || has('--settle-ms') || ZERO_CANVAS)) {
    throw new Error('Use --frame-study before|after with --map maps/coldstore.glb or --horde instanced, ' +
                    '--quality off|low|high and --screenshots DIR');
}
const ZERO_CANVAS_MS = 3_000;
const ROOT = resolve(flag('--dir', 'build/web/game'));
const PAGE = 'fps_client.html';

const log = (...a) => console.log('[web-smoke]', ...a);
const vlog = (...a) => VERBOSE && console.log('[web-smoke]', ...a);
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

// Fail on the requirement rather than on a confusing `WebSocket is not
// defined` twenty lines into launching a browser.
if (typeof WebSocket === 'undefined') {
    console.error(
        `[web-smoke] needs Node 22 or newer for the built-in WebSocket (this is ${process.version})`);
    process.exit(1);
}

// --- static file server ----------------------------------------------------

const MIME = {
    '.html': 'text/html; charset=utf-8',
    '.js': 'text/javascript; charset=utf-8',
    '.mjs': 'text/javascript; charset=utf-8',
    '.wasm': 'application/wasm',
    '.data': 'application/octet-stream',
    '.json': 'application/json',
    '.webmanifest': 'application/manifest+json',
    '.ico': 'image/x-icon',
    '.png': 'image/png',
    '.glb': 'model/gltf-binary',
};

// Serving the .wasm with the right Content-Type matters: without it Chrome
// refuses the streaming compile path and emscripten falls back with a console
// warning, which would be noise in a check that reads the console.
function startFileServer(root) {
    const site = { requests: [], overrides: new Map(), offline: false };
    const server = createServer(async (req, res) => {
        if (site.offline) return req.socket.destroy();
        const rel = normalize(decodeURIComponent(req.url.split('?')[0])).replace(/^([/\\])+/, '') || PAGE;
        const path = join(root, rel);
        // normalize() collapses `..`, but only comparing the result to the
        // root actually keeps the server inside it.
        if (path !== root && !path.startsWith(root + sep)) {
            res.writeHead(403).end();
            return;
        }
        try {
            let body = site.overrides.get(rel) ?? await readFile(path);
            // Keep the worker's unmodified, integrity-checked HTML at its
            // original URL. Only the benchmark navigation gets custom argv.
            const query = new URL(req.url, 'http://localhost').searchParams;
            if (rel === PAGE && (((MAP || HORDE) && query.has('benchmark')) || (YAW && query.has('connect')))) {
                // Set argv before the generated Emscripten loader consumes Module.
                const seconds = FRAME_STUDY ? '900' : '300';
                const argv = HORDE ? ['--horde-benchmark', HORDE, '--run-seconds', seconds]
                                 : MAP ? ['--map', MAP, '--fixed-yaw', '0', '--run-seconds', seconds]
                                 : ['--fixed-yaw', YAW];
                if (FRAME_STUDY) argv.push('--frame-study', FRAME_STUDY);
                body = Buffer.from(body.toString().replace(
                    /<script\b[^>]*src=["']?fps_client\.js[^>]*>/i,
                    (tag) => `<script>Module.arguments = ${JSON.stringify(argv)}</script>${tag}`));
            }
            if (DELAY_MS) await sleep(DELAY_MS);
            // Model a revalidating static host. Count actual HTTP body bytes,
            // including worker fetches that page resource timing cannot see.
            const etag = '"' + createHash('sha256').update(body).digest('hex') + '"';
            const hit = req.headers['if-none-match'] === etag;
            site.requests.push({ rel, bytes: hit ? 0 : body.length });
            vlog(hit ? 304 : 200, rel, hit ? 0 : body.length);
            res.setHeader('etag', etag);
            res.setHeader('cache-control', 'public, max-age=0, must-revalidate');
            if (hit) return res.writeHead(304).end();
            res.writeHead(200, {
                'content-type': MIME[extname(path)] ?? 'application/octet-stream',
                'content-length': body.length,
            });
            res.end(body);
        } catch {
            vlog('404', rel);
            res.writeHead(404).end();
        }
    });
    return new Promise((ok) => {
        server.listen(0, '127.0.0.1', () => ok({ server, site, port: server.address().port }));
    });
}

// --- chrome ----------------------------------------------------------------

function findChrome() {
    const explicit = flag('--chrome') ?? process.env.CHROME_PATH;
    if (explicit) {
        if (!existsSync(explicit)) {
            throw new Error(`Chrome not found at '${explicit}'`);
        }
        return explicit;
    }
    const candidates =
        process.platform === 'darwin'
            ? [
                  '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome',
                  '/Applications/Chromium.app/Contents/MacOS/Chromium',
              ]
            : [
                  '/usr/bin/google-chrome',
                  '/usr/bin/google-chrome-stable',
                  '/usr/bin/chromium-browser',
                  '/usr/bin/chromium',
              ];
    const found = candidates.find((p) => existsSync(p));
    if (!found) {
        throw new Error(
            `No Chrome found. Tried:\n  ${candidates.join('\n  ')}\n` +
                'Set CHROME_PATH or pass --chrome.');
    }
    return found;
}

async function launchChrome(profileDir) {
    const bin = findChrome();
    log(`chrome: ${bin}`);
    const child = spawn(
        bin,
        [
            '--headless=new',
            '--mute-audio',
            '--remote-debugging-port=0',
            `--user-data-dir=${profileDir}`,
            '--window-size=960,600',
            // CI runners have no GPU, so WebGL has to come from SwiftShader.
            // Recent Chrome refuses that for WebGL without the opt-in flag.
            '--enable-unsafe-swiftshader',
            '--use-gl=angle',
            '--use-angle=swiftshader',
            // requestAnimationFrame is throttled hard for anything the
            // compositor thinks is hidden, which would look exactly like the
            // performance cliff this check is here to catch.
            '--disable-background-timer-throttling',
            '--disable-backgrounding-occluded-windows',
            '--disable-renderer-backgrounding',
            // Throwaway profile, localhost only. Containers and CI images
            // routinely lack the kernel bits the sandbox needs.
            '--no-sandbox',
            '--no-first-run',
            '--disable-extensions',
        ],
        { stdio: ['ignore', 'pipe', 'pipe'] });
    child.stdout.on('data', (d) => vlog('chrome out:', String(d).trim()));
    child.stderr.on('data', (d) => vlog('chrome err:', String(d).trim()));

    // Port 0 means Chrome picks one and writes it into the profile.
    const portFile = join(profileDir, 'DevToolsActivePort');
    const deadline = Date.now() + 30_000;
    while (Date.now() < deadline) {
        if (child.exitCode !== null) {
            throw new Error(`Chrome exited with code ${child.exitCode} before it was ready`);
        }
        try {
            const [port] = (await readFile(portFile, 'utf8')).split('\n');
            if (port) {
                return { child, port: Number(port) };
            }
        } catch {
            // not written yet
        }
        await sleep(100);
    }
    throw new Error('Chrome never wrote DevToolsActivePort');
}

// --- devtools protocol -----------------------------------------------------

class Cdp {
    #ws;
    #next = 1;
    #pending = new Map();
    handlers = [];

    static async connect(url) {
        const cdp = new Cdp();
        cdp.#ws = new WebSocket(url);
        await new Promise((ok, fail) => {
            cdp.#ws.addEventListener('open', ok, { once: true });
            cdp.#ws.addEventListener('error', () => fail(new Error(`cannot connect to ${url}`)), {
                once: true,
            });
        });
        cdp.#ws.addEventListener('message', (event) => cdp.#dispatch(JSON.parse(event.data)));
        return cdp;
    }

    #dispatch(msg) {
        if (msg.id !== undefined) {
            const entry = this.#pending.get(msg.id);
            this.#pending.delete(msg.id);
            if (!entry) return;
            msg.error ? entry.fail(new Error(`${msg.error.message} (${entry.method})`))
                      : entry.ok(msg.result);
            return;
        }
        for (const handler of this.handlers) {
            handler(msg);
        }
    }

    send(method, params = {}, sessionId) {
        const id = this.#next++;
        return new Promise((ok, fail) => {
            this.#pending.set(id, { ok, fail, method });
            this.#ws.send(JSON.stringify({ id, method, params, sessionId }));
        });
    }

    close() {
        this.#ws.close();
    }
}

// --- the check -------------------------------------------------------------

// Reaches into the module the same way a human would in the console.
const READ_SMOKE = `(() => {
  try {
    return (typeof Module !== 'undefined' && Module.fpsSmoke) ? { ...Module.fpsSmoke, draws: window.webglDraws } : null;
  } catch (e) { return null; }
})()`;

// Emscripten flushes stderr a line at a time, so one multi-line log message
// arrives as several console.error calls and only the first carries the level
// tag. The continuation lines are the useful part of a shader compile
// failure, so they get folded back into their parent here.
const TAGGED = /] \[(TRACE|DEBUG|INFO |WARN |ERROR)]/;

function collectErrors(consoleLines) {
    const blocks = [];
    for (let i = 0; i < consoleLines.length; ++i) {
        if (!consoleLines[i].text.includes('] [ERROR]')) continue;
        const block = [consoleLines[i].text];
        for (let j = i + 1; j < consoleLines.length && !TAGGED.test(consoleLines[j].text); ++j) {
            block.push(consoleLines[j].text);
        }
        blocks.push(block.join('\n      '));
    }
    return blocks;
}

function report(failures, consoleLines, exceptions) {
    const all = [...failures];
    if (exceptions.length > 0) {
        all.push(`uncaught exception in the page:\n    ${exceptions.join('\n    ')}`);
    }
    // Our own errors are tagged by the log formatter, so this does not trip on
    // Chrome's routine chatter or on log::warn.
    const errors = collectErrors(consoleLines);
    if (errors.length > 0) {
        all.push(`the client logged ${errors.length} error(s):\n    ` + errors.join('\n    '));
    }
    if (all.length === 0) {
        log('PASSED');
        return 0;
    }
    console.error('\n[web-smoke] FAILED');
    for (const f of all) {
        console.error(`  - ${f}`);
    }
    return 1;
}

// Confirms the build directory holds a WebAssembly client and not a native
// binary that happens to share its name.
//
// This is the cheap half of the check and it exists because of a real, silent
// failure: the `web` preset had no toolchain file, so `cmake --preset web`
// produced an ordinary native executable. Every "the web build is clean"
// claim in that period was vacuous, and nothing anywhere noticed. The preset
// now hard-errors without EMSDK, but asserting the output shape is what
// actually makes the guarantee, so it is asserted rather than assumed.
async function checkArtifacts(root) {
    const listing = existsSync(root) ? await readdir(root) : null;
    const hint = 'Build it first:  emcmake cmake --preset web && cmake --build --preset web';
    if (listing === null) {
        throw new Error(`${root} does not exist.\n${hint}`);
    }

    const required = ['fps_client.html', 'fps_client.js', 'fps_client.wasm', 'fps_client.data'];
    const missing = required.filter((f) => !listing.includes(f));
    if (missing.length > 0) {
        const native = listing.includes('fps_client') ? '\nThere IS a `fps_client` with no ' +
                'extension here, which is what a NATIVE build leaves behind -- the Emscripten ' +
                'toolchain file was probably not used.'
                                                      : '';
        throw new Error(
            `${root} is missing ${missing.join(', ')}.\nContents: ${listing.join(', ')}` +
            `${native}\n${hint}`);
    }

    // \0asm, then a little-endian u32 version.
    const head = await readFile(join(root, 'fps_client.wasm'));
    const magic = head.subarray(0, 4);
    if (!(magic[0] === 0x00 && magic[1] === 0x61 && magic[2] === 0x73 && magic[3] === 0x6d)) {
        throw new Error(
            `fps_client.wasm is not a WebAssembly module (starts with ` +
            `${[...magic].map((b) => b.toString(16).padStart(2, '0')).join(' ')}, ` +
            'expected 00 61 73 6d)');
    }
    const version = head.readUInt32LE(4);
    if (version !== 1) {
        throw new Error(`fps_client.wasm declares WebAssembly version ${version}, expected 1`);
    }
    log(`artifacts: wasm v${version}, ${(head.length / 1e6).toFixed(1)} MB`);
}

// ImGui draws into WebGL, so there are no DOM buttons to select. Drive the
// canvas at a fixed CSS size and confirm each transition in the running client.
async function checkUi(cdp, sessionId, waitFor, read, nextMap = false, consoleLines = []) {
    const send = (method, params) => cdp.send(method, params, sessionId);
    const click = async (x, y) => {
        await send('Input.dispatchMouseEvent', { type: 'mouseMoved', x, y });
        for (const type of ['mousePressed', 'mouseReleased']) {
            await send('Input.dispatchMouseEvent', { type, x, y, button: 'left', clickCount: 1 });
        }
    };
    const escape = async () => {
        for (const type of ['rawKeyDown', 'keyUp']) {
            await send('Input.dispatchKeyEvent', {
                type, key: 'Escape', code: 'Escape', windowsVirtualKeyCode: 27,
            });
        }
    };
    if (SCREENSHOTS) await mkdir(SCREENSHOTS, { recursive: true });
    const expect = async (name, screen = name) => {
        // A button may change state after drawing the previous screen. Wait
        // for the new screen to render before the capture or next click.
        let firstFrame;
        const ready = await waitFor((v) => {
            if (v?.ui !== screen) return false;
            firstFrame ??= v.frames;
            return v.frames >= firstFrame + 2;
        }, 10_000);
        if (SCREENSHOTS) {
            const { data } = await send('Page.captureScreenshot', { format: 'png' });
            const filename = ready ? `${name}.png` : `failed-${name}.png`;
            await writeFile(join(SCREENSHOTS, filename), Buffer.from(data, 'base64'));
        }
        if (!ready) {
            throw new Error(`UI step ${name}: expected ${screen}, saw ${(await read())?.ui}`);
        }
        log(`UI ${name}: ${ready.ui} at frame ${ready.frames}`);
    };

    if (!PWA) {
        await expect('tutorial-offer');
        await click(284, 395);
        await expect('first-lesson', 'tutorial');
        await escape();
    }
    await expect('lobby');
    const classes = async (phase) => {
        const steps = JSON.parse(await readFile(new URL('../tests/client/classes.json', import.meta.url)));
        for (const [name, x, y] of steps[phase]) {
            await click(x, y);
            await expect(name, name === 'class-range' ? 'practice' : 'classes');
            if (name === 'class-copy' || name === 'class-reset') {
                const { result } = await send('Runtime.evaluate', {
                    expression: "localStorage.getItem('fps.settings.v1')", returnByValue: true,
                });
                const lines = result.value.split('\n');
                const rifle = '0,5,1,0,0,0,0,7,0,0,0,0';
                const second = name === 'class-copy' ? rifle : '1,5,2,1,0,0,0,0,0,0,0,0';
                if (!lines.includes('class.0=' + rifle) || !lines.includes('class.1=' + second) ||
                    !lines.includes('selected_class=1')) throw new Error(name + ': unexpected presets');
            }
        }
        if (phase !== 'resume') return;
        if (!consoleLines.some(l => l.text.includes('Firing range rifle ammo=45 reload=2.25')))
            throw new Error('The restored range rifle does not match the extended magazine preview');
        await escape();
        await expect('class-pause', 'pause');
        await click(232, 450);
        await expect('class-leave', 'confirm');
        await click(232, 450);
        await expect('class-return', 'lobby');
    };
    if (nextMap === 'restore-class') {
        await click(645, 40);
        await expect('class-restart', 'classes');
        const profile = await send('Runtime.evaluate', {
            expression: "localStorage.getItem('fps.settings.v1')", returnByValue: true,
        });
        const layout = profile.result.value.split('\n');
        for (const key of ['hud_scale=1.5', 'hud_performance=1', 'hud_position.0=100,0',
                           'hud_team_palette=1', 'hud_hit_colour=1']) {
            if (!layout.includes(key)) throw new Error('Layout did not survive restart: ' + key);
        }
        await classes('resume');
        return;
    }
    if (nextMap === 'again') {
        await expect('lobby-restored','lobby');
        await click(380, 636);
        await expect('lobby-history', 'history');
        await escape();
        await expect('lobby-again', 'lobby');
        await click(181, 636);
        await expect('play-again', 'match');
        return;
    }
    if (nextMap) {
        await click(232, 527);
        await expect('bots');
        await click(464, 238);
        await expect('second-map', 'bots');
        await click(232, 510);
        await expect('second-map-match', 'match');
        return;
    }
    await click(387, 119);
    await expect('tutorial-again', 'tutorial');
    await escape();
    await expect('skip-tutorial', 'lobby');
    await click(381, 40);
    await expect('settings');
    await click(400, 205);
    await expect('settings-audio');
    await click(109, 205);
    await expect('settings-general', 'settings');
    await click(373, 437);
    await expect('settings-aim', 'settings');
    await click(373, 477);
    await expect('settings-both', 'settings');
    await click(458, 437);
    await expect('settings-reset-aim', 'settings');
    const savedControls = await send('Runtime.evaluate', {
        expression: "localStorage.getItem('fps.settings.v1')", returnByValue: true,
    });
    const options = savedControls.result.value.split('\n');
    if (!options.includes('toggle_aim=0') || !options.includes('toggle_crouch=1'))
        throw new Error('Resetting aim changed the independent crouch setting');
    await click(458, 477);
    await expect('settings-reset-both', 'settings');
    await click(362, 205);
    await expect('settings-hud');
    await click(425, 328);
    await expect('settings-hud-max', 'settings-hud');
    await click(388, 502);
    await expect('settings-hud-performance', 'settings-hud');
    await click(284, 251);
    await expect('settings-hud-position', 'settings-hud');
    await click(425, 394);
    await expect('settings-hud-vitals', 'settings-hud');
    await click(416, 251);
    await expect('settings-hud-colours', 'settings-hud');
    await click(406, 309);
    await expect('settings-hud-team', 'settings-hud');
    await click(406, 404);
    await expect('settings-hud-hit', 'settings-hud');
    await click(517, 40);
    await expect('controls');
    await click(645, 40);
    await expect('classes');
    await classes('edit');
    if (!PWA) {
        await classes('resume');
        await click(645, 40);
        await expect('class-reopen', 'classes');
    }
    await click(258, 40);
    await expect('play', 'lobby');
    await click(232, 471);
    await expect('join-room');
    await escape();
    await expect('room-back', 'lobby');
    await click(387, 415);
    await expect('surf-courses');
    await escape();
    await expect('surf-back', 'lobby');
    await click(380, 583);
    await expect('editor');
    await click(282, 133);
    await expect('editor-test', 'match');
    await escape();
    await expect('editor-pause', 'pause');
    await click(232, 450);
    await expect('editor-confirm', 'confirm');
    await click(232, 450);
    await expect('editor-return', 'editor');
    await escape();
    await expect('editor-back', 'lobby');
    // Headless Chrome has no permission dialog. Simulate both the older
    // pointerlockerror path and a rejected promise, then allow a click.
    // The client still handles the real menu, mouse events and Escape.
    const evaluate = async expression => {
        const { result, exceptionDetails } = await send('Runtime.evaluate', {
            expression, returnByValue: true, awaitPromise: true,
        });
        if (exceptionDetails) throw new Error(exceptionDetails.exception?.description ?? expression);
        return result.value;
    };
    await evaluate(`(() => {
        const canvas = Module.canvas;
        const mock = window.lockTest = { requests: 0, clicks: 0, armed: false };
        canvas.requestPointerLock = () => {
            if (!mock.armed) return;
            if (++mock.requests === 1)
                return Promise.reject(new DOMException('Denied', 'NotAllowedError'));
            Object.defineProperty(document, 'pointerLockElement', { configurable: true, value: canvas });
            document.dispatchEvent(new Event('pointerlockchange'));
        };
        document.exitPointerLock = () => {
            delete document.pointerLockElement;
            document.dispatchEvent(new Event('pointerlockchange'));
        };
        mock.fire = () => ++mock.clicks;
    })()`);
    await click(232, 583);
    await expect('practice');
    const [x, y] = await evaluate(`(() => {
        document.dispatchEvent(new Event('pointerlockerror'));
        const button = document.getElementById('capture-mouse');
        if (!button.offsetWidth || button.textContent !== 'Retry mouse capture')
            throw new Error('Missing pointer lock retry');
        lockTest.armed = true;
        Module.canvas.addEventListener('mousedown', lockTest.fire);
        const rect = button.getBoundingClientRect();
        return [rect.x + rect.width / 2, rect.y + rect.height / 2];
    })()`);
    await click(x, y);
    await expect('capture-blocked', 'practice');
    if (!await evaluate("lockTest.requests === 1 && !!document.getElementById('capture-mouse').offsetWidth"))
        throw new Error('Denied capture must wait for another click');
    await click(x, y);
    await expect('capture-retried', 'practice');
    if (!await evaluate(`lockTest.requests === 2 && !lockTest.clicks &&
        document.pointerLockElement === Module.canvas && document.getElementById('capture').hidden`))
        throw new Error('Retry did not capture the mouse or also fired into the game');
    await escape();
    await expect('pause');
    await evaluate(`(() => {
        document.getElementById('capture-mouse').click();
        if (!document.getElementById('capture').hidden || lockTest.requests !== 2)
            throw new Error('Pointer lock requested in the pause menu');
        if (document.pointerLockElement === Module.canvas) document.exitPointerLock();
        Module.canvas.removeEventListener('mousedown', lockTest.fire);
        delete Module.canvas.requestPointerLock;
        delete document.exitPointerLock;
        delete window.lockTest;
    })()`);
    log('Mouse capture denial, retry without firing and menu release passed');
    await click(232, 371);
    await expect('resume', 'practice');
    await escape();
    await expect('paused-again', 'pause');
    await click(232, 450);
    await expect('confirm');
    await click(232, 450);
    await expect('return', 'lobby');
    await click(232, 527);
    await expect('bots');
    await click(232, 510);
    await expect('local-match', 'match');
    await escape();
    await expect('local-pause', 'pause');
    await click(232, 371);
    await expect('local-resume', 'match');
}

// The client times the same frame sequence as desktop. Listen to the
// console instead of running JS on the page between measured frames.
async function saveFrameStudy(consoleLines, fatal, read, waitFor, capture) {
    const marker = 'FrameStudy ';
    // Software rendering on Cold Store can take several seconds per frame.
    // Keep the sample count fixed and leave headroom for the final capture.
    const deadline = Date.now() + 12 * 60_000;
    let line;
    while (!fatal() && Date.now() < deadline) {
        line = consoleLines.find(l => l.text.includes(marker + '{'));
        if (line) break;
        await sleep(250);
    }
    if (!line) throw new Error('Client did not complete the frame study');
    const result = JSON.parse(line.text.slice(line.text.indexOf(marker) + marker.length));
    const { frames, median_ms, p95_ms } = result;
    if (frames !== 72 || !Number.isFinite(median_ms) || median_ms <= 0 ||
        !Number.isFinite(p95_ms) || p95_ms < median_ms)
        throw new Error('Expected 72 frames and valid median and p95 frame times');

    // Leave time for the compositor to display the frozen end pose before
    // requesting a PNG. The readback cannot contribute to either percentile.
    const last = await read();
    const end = last && await waitFor(v => v && v.frames >= last.frames + 2, 60_000);
    const expected = HORDE ? 'Horde instanced actors=48' : `Map: ${MAP}`;
    if (end?.ui !== (HORDE ? 'horde' : 'practice') ||
        !consoleLines.some(l => l.text.includes(expected)))
        throw new Error(`Missing benchmark scene: ${expected}`);

    const name = `web-${HORDE ? 'horde' : 'map'}-${flag('--quality')}-${FRAME_STUDY}`;
    const { data } = await capture();
    const image = Buffer.from(data, 'base64');
    if (image.readUInt32BE(16) !== 1280 || image.readUInt32BE(20) !== 720)
        throw new Error('Expected a 1280x720 frame study capture');
    await mkdir(SCREENSHOTS, { recursive: true });
    await writeFile(join(SCREENSHOTS, name + '.png'), image);
    await writeFile(join(SCREENSHOTS, name + '.json'), JSON.stringify(result) + '\n');
    log(name, JSON.stringify(result));
}

async function main() {
    if (has('--delay-ms')) {
        if (!has('--measure') || PWA || !Number.isSafeInteger(DELAY_MS) || DELAY_MS < 0) {
            throw new Error('Use --measure --delay-ms N with a nonnegative integer');
        }
        log(`adding ${DELAY_MS} ms before each HTTP response`);
    }
    if (has('--screenshots') &&
        (!(UI || CONNECT || FRAME_STUDY || SURF) || !SCREENSHOTS || SCREENSHOTS.startsWith('--'))) {
        throw new Error('Use --surf, --ui, --connect or --frame-study with --screenshots DIR to save captures');
    }
    await checkArtifacts(ROOT);

    const { server, site, port } = await startFileServer(ROOT);
    const profileDir = await mkdtemp(join(tmpdir(), 'fps-web-smoke-'));
    let chrome;
    let cdp;
    const cleanup = async () => {
        cdp?.close();
        chrome?.child.kill();
        server.close();
        await rm(profileDir, { recursive: true, force: true }).catch(() => {});
    };

    try {
        chrome = await launchChrome(profileDir);
        const version = await (await fetch(`http://127.0.0.1:${chrome.port}/json/version`)).json();
        cdp = await Cdp.connect(version.webSocketDebuggerUrl);

        const { targetId } = await cdp.send('Target.createTarget', { url: 'about:blank' });
        const { sessionId } = await cdp.send('Target.attachToTarget', { targetId, flatten: true });

        // Everything the page says, plus everything the browser says about the
        // page. Shader compile failures surface on both: our own log::error
        // text via printErr, and Chrome's own WebGL diagnostics via Log.
        const consoleLines = [];
        const exceptions = [];
        cdp.handlers.push((msg) => {
            if (msg.sessionId !== sessionId) return;
            if (msg.method === 'Runtime.consoleAPICalled') {
                const text = msg.params.args
                    .map((a) => a.value ?? a.description ?? a.unserializableValue ?? '')
                    .join(' ');
                consoleLines.push({ level: msg.params.type, text });
                vlog(`console.${msg.params.type}:`, text);
            } else if (msg.method === 'Log.entryAdded') {
                const { level, text, source } = msg.params.entry;
                consoleLines.push({ level, text: `[${source}] ${text}` });
                vlog(`log.${level}:`, text);
            } else if (msg.method === 'Runtime.exceptionThrown') {
                const d = msg.params.exceptionDetails;
                const text = d.exception?.description ?? d.text;
                exceptions.push(text);
                vlog('exception:', text);
            } else if (msg.method === 'Page.javascriptDialogOpening' && CONNECT &&
                       msg.params.message.includes('is a custom server')) {
                // --connect names the server on purpose, and this throwaway
                // profile has no recovery code to give away.
                log('accepting the custom-server prompt');
                cdp.send('Page.handleJavaScriptDialog', { accept: true }, sessionId);
            }
        });
        await cdp.send('Runtime.enable', {}, sessionId);
        await cdp.send('Log.enable', {}, sessionId);
        await cdp.send('Page.enable', {}, sessionId);
        if (UI || MEASURE || FRAME_STUDY) {
            await cdp.send('Emulation.setDeviceMetricsOverride', {
                width: 1280, height: 720, deviceScaleFactor: 1, mobile: false,
            }, sessionId);
        }

        // Regression test for the startup race, which a plain headless load
        // does not reproduce: with a fixed window size Chrome has laid the
        // canvas out long before the module boots, so the client never sees
        // the 0-height canvas that broke it in a real browser.
        //
        // The starve is lifted from out here, once the client has been seen
        // running at zero height, rather than on a timer inside the page. A
        // timer would be a coin flip -- on a slow runner the module can boot
        // after it fires, and the check would quietly degrade into the
        // ordinary one while still reporting a pass.
        if (ZERO_CANVAS) {
            log('holding the canvas at zero height (startup-race regression test)');
            await cdp.send('Page.addScriptToEvaluateOnNewDocument', {
                source: `document.addEventListener('DOMContentLoaded', () => {
                    const s = document.createElement('style');
                    s.id = 'fps-smoke-starve';
                    s.textContent =
                        '#wrap { height: 0 !important; } #canvas { height: 0 !important; }';
                    document.head.appendChild(s);
                });`,
            }, sessionId);
        }

        if (ZOMBIE_RUN || CALLOUTS) {
            // Keep the 60 Hz server advancing on a software rasterizer.
            // This leaves the game's tick rate and difficulty untouched.
            await cdp.send('Emulation.setDeviceMetricsOverride', {
                width: 480, height: 270, deviceScaleFactor: 1, mobile: false,
            }, sessionId);
        }
        const bots = CALLOUTS === 'duel' ? 1 : (ZOMBIE_RUN || CALLOUTS) ? 3 : Number(flag('--bots', 0));
        const page = new URL(`http://127.0.0.1:${port}/${PAGE}`);
        if (SURF) page.searchParams.set('surf', COURSE === 'lab' ? '1' : COURSE);
        if (bots) page.searchParams.set('bots', String(bots));
        if (ZOMBIE_RUN) page.searchParams.set('mode', 'zombies');
        if (CALLOUTS) page.searchParams.set('mode', CALLOUTS);
        if (has('--quality')) {
            const quality = flag('--quality', '');
            if (!['off', 'low', 'high'].includes(quality)) throw new Error('Invalid --quality');
            page.searchParams.set('quality', quality);
        }
        if (MAP || HORDE) page.searchParams.set('benchmark', '1');
        if (CONNECT) {
            page.searchParams.set('connect', CONNECT);
            // A real browser creates a profile. Use the same unranked name as ws_smoke.py.
            page.searchParams.set('name', 'smoketest');
        }
        const url = page.href;
        if ((MAP || HORDE || CONNECT) && !FRAME_STUDY) {
            await cdp.send('Page.addScriptToEvaluateOnNewDocument', {
                source: `
                    window.webglDraws = 0;
                    const gl = WebGL2RenderingContext.prototype;
                    for (const name of ['drawElements', 'drawArrays', 'drawElementsInstanced',
                                        'drawArraysInstanced', 'drawRangeElements']) {
                        const draw = gl[name];
                        gl[name] = function (...args) {
                            ++window.webglDraws;
                            return draw.apply(this, args);
                        };
                    }`,
            }, sessionId);
        }
        const read = async () => {
            const { result } = await cdp.send(
                'Runtime.evaluate', { expression: READ_SMOKE, returnByValue: true }, sessionId);
            return result.value ?? null;
        };

        // Step 1: the module has to come up and produce the fingerprint, which
        // is published on frame 30. A client that dies during startup -- the
        // 0x0-canvas failure -- never gets here.
        const fatal = () =>
            exceptions.length > 0 || consoleLines.some((l) => l.text.includes('] [ERROR]'));

        const waitFor = async (predicate, timeoutMs) => {
            const until = Date.now() + timeoutMs;
            while (Date.now() < until) {
                // A client that has already logged an error is not going to
                // recover; waiting out the full timeout just to say so turns
                // a clear failure into a slow one.
                if (fatal()) return null;
                const value = await read();
                if (predicate(value)) return value;
                await sleep(250);
            }
            return null;
        };

        if (MEASURE) {
            if (MAP || bots || ZERO_CANVAS || has('--ui')) {
                throw new Error('Run --measure or --pwa separately from --map, --bots, --zero-canvas and --ui');
            }
            const failures = [];
            try {
                await checkVisits({
                    url, site, log, root: ROOT, pwa: PWA, timeout: STARTUP_TIMEOUT_MS, fatal,
                    send: (method, params) => cdp.send(method, params, sessionId),
                    checkUi: nextMap => checkUi(cdp, sessionId, waitFor, read, nextMap, consoleLines),
                });
            } catch (err) {
                failures.push(err.message);
            }
            return report(failures, consoleLines, exceptions);
        }

        log(`loading ${url}`);
        await cdp.send('Page.navigate', { url }, sessionId);
        let starved = null;
        if (ZERO_CANVAS) {
            // The client must survive booting against a 0-height canvas. It
            // cannot render anything useful yet, so all that is required here
            // is that it reached its frame loop at all.
            starved = await waitFor((v) => v && v.frames >= 1, STARTUP_TIMEOUT_MS);
            if (!starved) {
                return report(
                    ['the client did not reach its frame loop with a 0-height canvas -- ' +
                     'a degenerate drawable size must be survived, not rejected'],
                    consoleLines, exceptions);
            }
            log(`survived the zero-height boot (frame ${starved.frames}); restoring the canvas`);
            await cdp.send(
                'Runtime.evaluate', {
                    expression: `(() => {
                        document.getElementById('fps-smoke-starve')?.remove();
                        // Restoring the layout is not enough on its own: SDL
                        // re-reads the canvas size from a window resize
                        // event, and changing an element's computed style does
                        // not raise one. In a real browser the size arrives
                        // with a resize; here it has to be asked for.
                        window.dispatchEvent(new Event('resize'));
                    })()`,
                },
                sessionId);
        }

        // Normally the fingerprint is published at frame 30 or later. Frame
        // studies take the readback during warmup to avoid skewing samples.
        const smoke = await waitFor((v) => v && v.distinctColors > 0, STARTUP_TIMEOUT_MS);

        const failures = [];

        if (!smoke) {
            const last = await read();
            failures.push(
                last ? `reached frame ${last.frames} but never produced a fingerprint -- ` +
                           'the frame loop stalled after starting'
                     : fatal() ? 'the client failed during startup and never rendered a frame'
                               : `no frame rendered within ${STARTUP_TIMEOUT_MS / 1000}s -- ` +
                                     'the client did not reach its frame loop');
        } else {
            log(`started: frames=${smoke.frames} elapsed=${smoke.seconds.toFixed(1)}s`);
            log(`pixels:  ${smoke.distinctColors} distinct colours, ` +
                `mean luma ${smoke.meanLuma.toFixed(3)}`);

            if (smoke.distinctColors < MIN_DISTINCT_COLORS) {
                failures.push(
                    `the frame has ${smoke.distinctColors} distinct colours ` +
                    `(need >= ${MIN_DISTINCT_COLORS}) -- the renderer produced a flat image, ` +
                    'which is what a failed shader compile looks like');
            }

            if (FRAME_STUDY) {
                try {
                    await saveFrameStudy(consoleLines, fatal, read, waitFor, () =>
                        cdp.send('Page.captureScreenshot', { format: 'png' }, sessionId));
                } catch (err) {
                    failures.push(err.message);
                }
                return report(failures, consoleLines, exceptions);
            }

            // Step 2: frame rate, measured with the client's own monotonic
            // clock so a busy CI host cannot skew it the way a JS timer would.
            if (SETTLE_MS > 0) {
                log(`settling for ${SETTLE_MS / 1000}s...`);
                await sleep(SETTLE_MS);
            }
            log(`measuring frame rate for ${MEASURE_MS / 1000}s...`);
            const before = await read();
            await sleep(MEASURE_MS);
            const after = await read();
            const dFrames = after.frames - before.frames;
            const dSeconds = after.seconds - before.seconds;
            const fps = dSeconds > 0 ? dFrames / dSeconds : 0;
            log(`fps:     ${fps.toFixed(1)} (${dFrames} frames in ${dSeconds.toFixed(1)}s)`);
            if (HORDE) {
                if (after.ui !== 'horde' || !consoleLines.some(l => l.text.includes(`Horde ${HORDE} actors=48`)) ||
                    !(after.draws > before.draws && dFrames > 0)) {
                    throw new Error('Incomplete horde benchmark');
                }
                const draws = (after.draws - before.draws) / dFrames;
                log(`Horde ${HORDE} ${flag('--quality')} 48 actors, ${draws.toFixed(1)} draws/frame, ${(1000 / fps).toFixed(2)} ms/frame`);
            }
            if (MAP) {
                if ((!bots && after.ui !== 'practice') ||
                    !consoleLines.some((line) => line.text.includes(`Map: ${MAP}`)) ||
                    !(after.draws > before.draws && dFrames > 0)) {
                    throw new Error(`No measured draws for ${MAP}`);
                }
                const draws = (after.draws - before.draws) / dFrames;
                log(`${MAP}  ${draws.toFixed(1)} draws/frame, ${(1000 / fps).toFixed(2)} ms/frame`);
            }
            if (SURF) {
                if (after.ui !== 'surf' || dFrames < 1 ||
                    !consoleLines.some(line => line.text.includes(`Surf practice: maps/surf_${COURSE}.glb`))) {
                    failures.push(`Expected a running Surf session on ${COURSE}`);
                }
                if (SCREENSHOTS) {
                    await mkdir(SCREENSHOTS, { recursive: true });
                    const { data } = await cdp.send('Page.captureScreenshot', { format: 'png' }, sessionId);
                    await writeFile(join(SCREENSHOTS, `surf-${COURSE}.png`), Buffer.from(data, 'base64'));
                }
            }
            if (CONNECT && dFrames > 0) {
                const draws = (after.draws - before.draws) / dFrames;
                log(`${CONNECT}  ${draws.toFixed(1)} draws/frame on the ${after.ui} screen`);
                if (SCREENSHOTS) {
                    const { data } = await cdp.send(
                        'Page.captureScreenshot', { format: 'png' }, sessionId);
                    await writeFile(join(SCREENSHOTS, 'connect.png'), Buffer.from(data, 'base64'));
                }
            }
            if (!MAP && fps > 0) log(`mean frame time: ${(1000 / fps).toFixed(2)} ms`);
            if (fps < MIN_FPS) {
                failures.push(
                    `${fps.toFixed(2)} fps (need >= ${MIN_FPS}) -- this threshold is set low ` +
                    'enough that only a pathological regression trips it');
            }
            if (bots) {
                // Survival creates its bot waves after the player's join.
                const expected = CALLOUTS === 'survival' ? 'Local survival on' : `: ${bots} bots, skill`;
                if (CALLOUTS) {
                    const calls = consoleLines.filter(l => l.text.includes(`Match audio: mode=${CALLOUTS} `));
                    for (const call of calls) log(call.text);
                    if (!calls.some(l => l.text.includes('cue=match_start caption=Begin!')))
                        failures.push(`No opening caption for ${CALLOUTS}`);
                }
                // A short Survival or party match can finish inside the sample
                // window. Require both a real summary and its result cue.
                const completed = CALLOUTS && after.ui === 'scoreboard' &&
                    consoleLines.some(l => l.text.includes('Match summary received:')) &&
                    consoleLines.some(l => l.text.includes(`Match audio: mode=${CALLOUTS} `) &&
                        /cue=(victory|defeat|draw) /.test(l.text));
                if ((after.ui !== 'match' && !completed) || !consoleLines.some(l => l.text.includes(expected)))
                    failures.push(`Expected a bot match (${expected}), got ${after.ui}`);
                if (ZOMBIE_RUN && !failures.length) {
                    const started = consoleLines.some(l => l.text.includes("Local match on 'maps/coldstore.glb': 3 bots"));
                    if (!started) failures.push('Cold Store did not load');
                    else {
                        // SwiftShader can need several real minutes for one round.
                        // Require progress throughout the same unmodified match.
                        let advancedAt = Date.now();
                        let highest = 0;
                        let index = 0;
                        const finished = () => {
                            for (; index < consoleLines.length; ++index) {
                                const line = consoleLines[index].text;
                                const entry = line.match(/Zombies round ([0-9]+):/);
                                if (entry && Number(entry[1]) > highest) {
                                    highest = Number(entry[1]);
                                    advancedAt = Date.now();
                                    log(`Offline Cold Store with three allies reached round ${highest}`);
                                }
                                if (line.includes('Match summary received:') || highest >= 10) return true;
                            }
                            return Date.now() - advancedAt > 15 * 60_000;
                        };
                        const complete = await waitFor(finished, 90 * 60_000);
                        if (!complete || highest < 10)
                            failures.push(`Expected round 10 in one offline run, last round ${highest}`);
                    }
                }
                if (has('--full-match') && !failures.length) {
                    const result = () => consoleLines.find(l =>
                        l.text.includes(`Match summary received: ${bots + 1} players`));
                    if (await waitFor(() => result(), 480000)) log(result().text);
                    else failures.push('No complete local match summary');
                }
            }
            if (UI) {
                try {
                    await checkUi(cdp, sessionId, waitFor, read, false, consoleLines);
                } catch (err) {
                    failures.push(err.message);
                }
            }
        }

        if (KEEP_OPEN) {
            log('--keep-open: leaving the browser running, ^C to stop');
            await new Promise(() => {});
        }

        return report(failures, consoleLines, exceptions);
    } finally {
        await cleanup();
    }
}

process.exitCode = await main().catch((err) => {
    console.error(`[web-smoke] ${err.message}`);
    return 1;
});
