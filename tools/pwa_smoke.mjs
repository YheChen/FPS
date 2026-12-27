// Extra checks for tools/web_smoke.mjs. Keep measurements comparable to
// pre-PWA builds, which expose the same frame telemetry in Module.fpsSmoke.
import { existsSync } from 'node:fs';
import { readFile } from 'node:fs/promises';
import { createHash } from 'node:crypto';
import assert from 'node:assert/strict';
import { join } from 'node:path';
import { setTimeout as sleep } from 'node:timers/promises';

// Exercise two deploys without rewriting build products. A changed script
// must actually execute. A new build.json alone proves nothing about reloads.
async function deploy(root, site, revision) {
    const digest = data => createHash('sha256').update(data).digest('hex');
    const build = JSON.parse(await readFile(join(root, 'build.json')));
    const script = 'fps_client.js';
    const body = await readFile(join(root, script), 'utf8');
    const changed = Buffer.from(body + '\nwindow.testRevision = ' + revision + ';\n');
    site.overrides.set(script, changed);
    build.files[script] = digest(changed);
    build.id = digest(JSON.stringify(build.files, Object.keys(build.files).sort()));
    site.overrides.set('build.json', Buffer.from(JSON.stringify(build)));
}

export async function checkVisits({ url, site, log, root, pwa, timeout, fatal, send, checkUi }) {
    const evaluate = async expression => {
        const { result, exceptionDetails } = await send('Runtime.evaluate', {
            expression, returnByValue: true, awaitPromise: true,
        });
        if (exceptionDetails) throw new Error(exceptionDetails.exception?.description ?? expression);
        return result.value;
    };
    const until = async (expression, label) => {
        const deadline = Date.now() + timeout;
        while (Date.now() < deadline && !fatal()) {
            // A just-replaced document can disappear between two polls.
            // Retry only the read, never the click or navigation.
            const value = await evaluate(expression).catch(error => {
                if (/Inspected target navigated or closed|Execution context was destroyed/.test(error.message))
                    return false;
                throw error;
            });
            if (value) return value;
            await sleep(100);
        }
        throw new Error('Did not reach ' + label);
    };

    // Measure inside Chrome. CDP polling and the time spent waiting for a
    // background cache fill must not enter the first lobby frame timestamp.
    await send('Page.addScriptToEvaluateOnNewDocument', {
        source: `requestAnimationFrame(function lobby() {
            if (['lobby', 'tutorial-offer'].includes(window.Module?.fpsSmoke?.ui)) window.menuMs = performance.now();
            else requestAnimationFrame(lobby);
        })`,
    });
    const hasWorker = pwa || existsSync(join(root, 'build.json'));
    const offlineReady = 'document.documentElement.dataset.offlineReady === "true"';
    const visit = async (name, target = url) => {
        const start = site.requests.length;
        const previous = await evaluate('performance.timeOrigin');
        const { errorText } = await send('Page.navigate', { url: target });
        if (errorText) throw new Error(name + ' navigation failed: ' + errorText);
        const ms = await until(`performance.timeOrigin !== ${previous} && window.menuMs`, name + ' lobby');
        if (hasWorker) await until(offlineReady, 'offline cache');
        const requests = site.requests.slice(start);
        const bytes = requests.reduce((sum, r) => sum + r.bytes, 0);
        const core = requests.reduce((sum, r) => sum + (r.rel.startsWith('fps_client.') ? r.bytes : 0), 0);
        const count = requests.length === 1 ? '1 request' : requests.length + ' requests';
        log(`${name}: ${Math.round(ms)} ms to menu, ${bytes} HTTP body bytes (${core} fps_client.*, ${count})`);
        return requests;
    };
    const first = await visit('first');
    if (pwa) assert.equal(await evaluate('Module.fpsSmoke.ui'), 'tutorial-offer');
    const repeat = await visit('repeat');
    if (pwa) assert.equal(await evaluate('Module.fpsSmoke.ui'), 'lobby');
    if (!pwa) return;

    const arenas = requests => requests.map(r => r.rel).filter(name => name.startsWith('maps/'));
    assert.deepEqual(arenas(first), ['maps/arena01.glb']);
    assert.deepEqual(arenas(repeat), []);
    for (const ext of ['html', 'js', 'data', 'wasm']) {
        const rel = 'fps_client.' + ext;
        assert.equal(first.filter(r => r.rel === rel && r.bytes).length, 1, 'first download of ' + rel);
        assert(!repeat.some(r => r.rel === rel), 'repeat visit contacted server for ' + rel);
    }

    const { installabilityErrors } = await send('Page.getInstallabilityErrors');
    assert.deepEqual(installabilityErrors, []);
    const app = await send('Page.getAppManifest');
    const manifest = JSON.parse(app.data);
    assert.equal(manifest.display, 'fullscreen');
    const startUrl = new URL(manifest.start_url, app.url);
    assert.equal(startUrl.origin, new URL(url).origin);
    log('Chrome installability passed, fullscreen start URL ' + startUrl.pathname);

    // CDP changes the tab's online state. The worker runs in another target,
    // so also cut off the origin, then launch from the manifest URL.
    await send('Network.enable');
    const network = async offline => {
        site.offline = offline;
        await send('Network.emulateNetworkConditions', {
            offline, latency: 0, downloadThroughput: -1, uploadThroughput: -1,
        });
    };
    await network(true);
    await visit('offline', startUrl.href);
    await checkUi(); // Includes both practice and starting a real bot match.
    await network(false);
    await visit('reconnected');
    await checkUi('restore-class');

    // The offline walkthrough saved a custom HUD, class edits and a profile.
    // Compare the complete settings file without printing its recovery key.
    const settingsDigest = async () => {
        const saved = await evaluate("localStorage.getItem('fps.settings.v1')");
        assert(saved?.includes('hud_scale=1.5') && saved.includes('profile_secret='),
               'missing custom layout or profile before checking upgrade persistence');
        return createHash('sha256').update(saved).digest('hex');
    };
    const previousSettings = await settingsDigest();
    await deploy(root, site, 2);
    await evaluate('window.dispatchEvent(new Event("online"))');
    await until('document.querySelector("#update")?.offsetWidth', 'update offer');
    assert.equal(await evaluate('window.testRevision'), undefined, 'update changed the running game');
    await evaluate('document.querySelector("#update").click()');
    await until('window.testRevision === 2 && window.menuMs', 'updated lobby');
    await until(offlineReady, 'updated cache');
    assert.equal(await settingsDigest(), previousSettings, 'background update changed preferences');
    log('Background update ran the changed client and retained settings');

    // Simulate a protocol bump before the next background check. Even an
    // unchanged wasm must come from the network on the forced reload.
    await deploy(root, site, 3);
    const start = site.requests.length;
    await evaluate('void window.fpsReloadFresh()');
    await until('window.testRevision === 3 && window.menuMs', 'forced update');
    assert(site.requests.slice(start).some(r => r.rel === 'fps_client.wasm' && r.bytes),
           'protocol reload did not fetch fresh wasm');
    assert.equal(await settingsDigest(), previousSettings, 'protocol update changed preferences');
    log('Protocol reload bypassed the cache and retained settings');

    const beforeMap = site.requests.length;
    await checkUi(true);
    assert.deepEqual(arenas(site.requests.slice(beforeMap)), ['maps/arena02.glb']);
    log('Selecting arena02 fetched just that map and started a match');

    await network(true);
    await visit('offline after update', startUrl.href);
    assert.equal(await evaluate('window.testRevision'), 3, 'offline launch reverted to an earlier build');
    const saved = await evaluate("localStorage.getItem('fps.settings.v1')");
    assert.match(saved, /local_match=\d+,\d+,\d+,maps\/arena02\.glb/);
    await checkUi('again');
    log('Offline relaunch used the updated client and saved arena02');
}
