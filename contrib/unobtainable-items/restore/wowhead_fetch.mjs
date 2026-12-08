// Fetch Wowhead pages through a real browser (Edge/Chrome started with --remote-debugging-port=9222 and a Wowhead tab
// open), so Cloudflare lets them through. Requests run as same-origin fetch() inside that tab, one at a time, slowly.
//
// usage: node wowhead_fetch.mjs IDS.txt [kind=item] [site=mop-classic] [delayMs=2500] [mode=nav|fetch]
// mode nav (default) loads each page in the tab like a person would (ads blocked); that lets Wowhead's AWS WAF
// script renew its token by itself. mode fetch is faster but gets a human check every ~20 pages.
// writes cache/wowhead-<site>/<kind>/<id>.html (skips ids already cached; 404 pages are cached as "404")
import fs from 'node:fs';
import path from 'node:path';

const [idsFile, kind = 'item', site = 'mop-classic', delay = '2500', mode = 'nav'] = process.argv.slice(2);
const dir = path.join(path.dirname(new URL(import.meta.url).pathname), 'cache', `wowhead-${site}`, kind);
fs.mkdirSync(dir, { recursive: true });
const ids = fs.readFileSync(idsFile, 'utf8').split(/\s+/).filter(Boolean)
  .filter(id => !fs.existsSync(path.join(dir, `${id}.html`)));

const tabs = await (await fetch('http://127.0.0.1:9222/json/list')).json();
const tab = tabs.find(t => t.type === 'page' && t.url.startsWith('https://www.wowhead.com/'));
if (!tab) throw new Error('open a www.wowhead.com tab in the debug browser first');
const ws = new WebSocket(tab.webSocketDebuggerUrl);
await new Promise((ok, bad) => { ws.onopen = ok; ws.onerror = bad; });
let seq = 0; const wait = new Map();
ws.onmessage = m => { const d = JSON.parse(m.data); if (wait.has(d.id)) { wait.get(d.id)(d); wait.delete(d.id); } };
const call = (method, params) => new Promise(r => { const id = ++seq; wait.set(id, r); ws.send(JSON.stringify({ id, method, params })); });

const sleep = ms => new Promise(r => setTimeout(r, ms));
await call('Network.enable', {});
await call('Network.setBlockedURLs', { urls: ['*doubleclick*', '*googlesyndication*', '*criteo*', '*adnxs*', '*amazon-adsystem*',
  '*inmobi*', '*marphezis*', '*rubiconproject*', '*pubmatic*', '*openx*', '*casalemedia*', '*taboola*', '*quantserve*',
  '*scorecardresearch*', '*.mp4', '*video*', '*googletagmanager*', '*google-analytics*', '*prebid*', '*adsafeprotected*'] });
const evalv = async expr => (await call('Runtime.evaluate', { expression: expr, returnByValue: true, awaitPromise: true })).result?.result?.value;
async function navGet(url) {
  // Wowhead's AWS WAF has a rate rule (~30 pages in a few minutes -> "confirm you are human"). When it fires, back off
  // 5 minutes and try again; solving it in the browser tab ends the wait early.
  for (let round = 0; round < 12; round++) {
    await call('Page.navigate', { url });
    for (let t = 0; t < 150; t++) {
      await sleep(2000);
      const v = await evalv(`JSON.stringify([document.readyState, document.title, location.href])`);
      if (!v) continue;
      const [state, title, href] = JSON.parse(v);
      if (/confirm you are human|Human Verification/i.test(title)) {
        if (t === 0) console.error(`${new Date().toISOString()} rate-limited at ${url}, backing off (round ${round + 1})`);
        if (t >= 150 - 1) break;
        continue;                              // keep polling: a human may solve it in the tab
      }
      if (state === 'complete' || (state === 'interactive' && t >= 3)) {
        const html = await evalv('document.documentElement.outerHTML');
        if (!html) continue;
        if (href.includes('/' + kind + '=') && /<h1/.test(html)) return [200, html];
        return [404, ''];
      }
    }
  }
  return [0, ''];
}
let done = 0, fails = 0;
for (const id of ids) {
  const url = `https://www.wowhead.com/${site}/${kind}=${id}`;
  const expr = `fetch(${JSON.stringify(url)}, {credentials: 'include'}).then(async r => JSON.stringify([r.status, await r.text()]))`;
  let ok = false;
  let blocked = 0;
  if (mode === 'nav') {
    const [status, body] = await navGet(url);
    if (status) { fs.writeFileSync(path.join(dir, `${id}.html`), status === 404 ? '404' : body); ok = true; }
    else console.error(`${id}: timed out`);
  }
  for (let attempt = 0; mode === 'fetch' && attempt < 4 && !ok; attempt++) {
    const r = await call('Runtime.evaluate', { expression: expr, awaitPromise: true, returnByValue: true });
    const v = r.result?.result?.value;
    if (v) {
      const [status, body] = JSON.parse(v);
      if (status === 200 || status === 404) {
        fs.writeFileSync(path.join(dir, `${id}.html`), status === 404 ? '404' : body);
        ok = true;
      } else if (status === 403 || status === 405 || /Human Verification|confirm you are human/.test(body.slice(0, 3000))) {
        // AWS WAF human check: show it in the tab and wait (without giving up) until someone solves it
        if (!blocked++) {
          console.error(`${new Date().toISOString()} ${id}: HTTP ${status} human verification - solve it in the browser tab`);
          await call('Page.navigate', { url });
          await call('Page.bringToFront', {});
        }
        await sleep(20000);
        attempt--;
      } else {
        console.error(`${id}: HTTP ${status}`);
        await sleep(15000 * (attempt + 1));
      }
    } else {
      console.error(`${id}: ${JSON.stringify(r.result?.exceptionDetails?.exception?.description || r).slice(0, 200)}`);
      await sleep(10000);
    }
  }
  if (!ok) fails++;
  if (++done % 50 === 0) console.error(`${done}/${ids.length} (${fails} failed)`);
  await sleep(+delay + Math.random() * 1000);
}
console.error(`done ${done}, failed ${fails}`);
ws.close();
