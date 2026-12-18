// A completed build is the default for *new navigations*. Open games keep
// their own manifest, including map hashes, even if the worker restarts.
const scope = self.registration.scope;
const prefix = 'fps:' + scope + ':';
const current = scope + '__current';
const pin = id => scope + '__client/' + id;
const core = [
  'fps_client.html', 'fps_client.js', 'fps_client.data', 'fps_client.wasm',
  'pwa.js', 'app.webmanifest', 'icon-192.png', 'icon-512.png', 'favicon.ico',
  'maps/arena01.glb'
];
const mapFile = /^maps\/[a-zA-Z0-9_-]+\.glb$/;
const hash = /^[0-9a-f]{64}$/;

self.addEventListener('install', event => event.waitUntil(self.skipWaiting()));
self.addEventListener('activate', event => event.waitUntil(self.clients.claim()));

async function read(state, key) {
  const response = await state.match(key);
  return response && response.json();
}

// Browser integrity checking covers both HTTP cache hits and a deploy
// changing underneath a download. Never store a redirect or a partial file.
async function download(build, name, cache) {
  const digest = build.files[name];
  if (!hash.test(digest)) throw new Error('Unknown file: ' + name);
  const bytes = digest.match(/../g).map(pair => parseInt(pair, 16));
  const response = await fetch(scope + name, {
    cache, redirect: 'error', integrity: 'sha256-' + btoa(String.fromCharCode(...bytes))
  });
  if (response.status !== 200) throw new Error('Unavailable: ' + name);
  return response;
}

async function stage(previous, fresh) {
  const response = await fetch(scope + 'build.json', { cache: 'no-store', redirect: 'error' });
  if (!response.ok) throw new Error('No build manifest');
  const build = await response.json();
  if (!hash.test(build.id) || !core.every(name => hash.test(build.files[name]))) {
    throw new Error('Invalid build manifest');
  }
  if (!fresh && build.id === previous?.id) return previous;

  const cache = await caches.open(prefix + build.id);
  const old = previous && await caches.open(prefix + previous.id);
  await Promise.all(core.map(async name => {
    const key = scope + name;
    let file;
    if (!fresh && previous?.files[name] === build.files[name]) {
      file = await old.match(key);
    }
    // On first install the browser just downloaded the game. Use its HTTP
    // cache if the bytes match. Retry stale entries directly from the CDN.
    if (!fresh && !previous) {
      try { file = await download(build, name, 'force-cache'); } catch {}
    }
    await cache.put(key, file || await download(build, name, 'reload'));
  }));
  return build;
}

async function prune(state, build) {
  const keep = new Set([prefix + 'state', prefix + build.id]);
  const keys = await state.keys();
  const tabs = await self.clients.matchAll({ includeUncontrolled: true });
  for (const key of keys) {
    if (key.url === current) continue;
    const pinned = await read(state, key);
    // A navigation in another tab can have a resultingClientId before
    // matchAll sees its document. Recheck that pin on the next poll.
    if (pinned && (Date.now() < pinned.keepUntil || tabs.some(tab => pin(tab.id) === key.url))) {
      keep.add(prefix + pinned.id);
    } else {
      await state.delete(key);
    }
  }
  for (const name of await caches.keys()) {
    if (name.startsWith(prefix) && !keep.has(name)) await caches.delete(name);
  }
}

async function check(client, fresh) {
  const state = await caches.open(prefix + 'state');
  const previous = await read(state, current);
  let build;
  try {
    build = await stage(previous, fresh);
    // A single write publishes the build, only after every core file is safe.
    if (build !== previous) await state.put(current, Response.json(build));
  } catch (error) {
    if (fresh || !previous) throw error;
    build = previous; // Offline or mid-deploy. Keep playing the complete build.
  }
  const playing = await read(state, pin(client));
  if (!playing) await state.put(pin(client), Response.json(build));
  await prune(state, build);
  return { ready: true, update: !!playing && playing.id !== build.id };
}

// Serialize staging and cleanup across tabs without blocking fetches.
let checks = Promise.resolve();
self.addEventListener('message', event => {
  const port = event.ports[0];
  if (!port || event.data?.type !== 'fps-check') return;
  checks = checks.then(() => check(event.source.id, event.data.fresh))
    .then(result => port.postMessage(result), () => port.postMessage({ ready: false }));
  event.waitUntil(checks);
});

async function serve(event, name) {
  const state = await caches.open(prefix + 'state');
  const navigation = event.request.mode === 'navigate';
  const playing = !navigation && event.clientId && await read(state, pin(event.clientId));
  const build = playing || await read(state, current);
  if (!build) return fetch(event.request); // First visit, before staging completes.
  if (navigation && event.resultingClientId) {
    await state.put(pin(event.resultingClientId), Response.json({ ...build, keepUntil: Date.now() + 60000 }));
  }
  const cache = await caches.open(prefix + build.id);
  const hit = await cache.match(scope + name);
  if (hit) return hit;
  // Other arenas are downloaded on demand. A changed arena on the CDN must
  // fail to load in an old match instead of silently changing its geometry.
  const file = await download(build, name, 'reload');
  // A full cache should not prevent joining an online match.
  try { await cache.put(scope + name, file.clone()); } catch {}
  return file;
}

self.addEventListener('fetch', event => {
  const request = event.request;
  if (request.method !== 'GET' || !request.url.startsWith(scope)) return;
  const url = new URL(request.url);
  const name = url.pathname.slice(new URL(scope).pathname.length);
  if (request.mode === 'navigate' && (!name || name === 'fps_client.html')) {
    event.respondWith(serve(event, 'fps_client.html'));
  } else if (!url.search && (core.includes(name) || mapFile.test(name))) {
    event.respondWith(serve(event, name));
  }
});
