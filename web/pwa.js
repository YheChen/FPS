(() => {
  const update = document.getElementById('update');
  const label = update.textContent;

  // The first download and first rendered frame never wait for the worker.
  // Registration is optional on plain HTTP and in storage-restricted browsers.
  async function worker() {
    if (!navigator.serviceWorker.controller) {
      await navigator.serviceWorker.register('sw.js', { updateViaCache: 'none' });
    }
    return (await navigator.serviceWorker.ready).active;
  }

  async function check(fresh = false) {
    const active = await worker();
    const channel = new MessageChannel();
    const result = await new Promise((resolve, reject) => {
      const timeout = setTimeout(() => {
        channel.port1.close();
        reject(new Error('Update timed out'));
      }, 60000);
      channel.port1.onmessage = event => {
        clearTimeout(timeout);
        channel.port1.close();
        resolve(event.data);
      };
      active.postMessage({ type: 'fps-check', fresh }, [channel.port2]);
    });
    if (!result.ready) throw new Error('Could not prepare offline build');
    document.documentElement.dataset.offlineReady = 'true';
    update.textContent = label;
    update.onclick = () => location.reload();
    update.hidden = !result.update;
  }

  // The protocol-mismatch action must fetch the server's actual build, even
  // if a previous update was staged or the build ID appears unchanged.
  window.fpsReloadFresh = async () => {
    try {
      await check(true);
      location.reload();
    } catch {
      // A normal reload under worker control would just reopen the stale
      // version. Keep the running game and offer a new attempt instead.
      if (navigator.serviceWorker?.controller) {
        update.textContent = 'Update failed — retry';
        update.onclick = window.fpsReloadFresh;
        update.hidden = false;
        return;
      }
      // Uncontrolled clients still get a new navigation. The CDN requires
      // revalidation of the unversioned JS, wasm and data on every load.
      const url = new URL(location.href);
      url.searchParams.set('fresh', Date.now());
      location.replace(url);
    }
  };

  function start() {
    if (!('serviceWorker' in navigator)) return;
    const refresh = () => check().catch(() => {});
    refresh();
    window.addEventListener('online', refresh);
    setInterval(() => { if (!document.hidden) refresh(); }, 60000);
  }

  if (Module.fpsSmoke) start();
  else window.addEventListener('fps-screen', start, { once: true });
})();
