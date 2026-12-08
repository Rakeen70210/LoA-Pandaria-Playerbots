// Load one URL in the Wowhead tab of the debug browser (see wowhead_fetch.mjs) and save the rendered HTML.
// node navget.mjs URL OUTFILE : load URL in the wowhead tab, save outerHTML
import fs from 'node:fs';
const [url, out] = process.argv.slice(2);
const tabs = await (await fetch('http://127.0.0.1:9222/json/list')).json();
const t = tabs.find(t => t.type === 'page' && t.url.includes('wowhead'));
const ws = new WebSocket(t.webSocketDebuggerUrl); await new Promise(r => ws.onopen = r);
let s = 0; const w = new Map(); ws.onmessage = m => { const d = JSON.parse(m.data); if (w.has(d.id)) { w.get(d.id)(d); w.delete(d.id); } };
const c = (m, p) => new Promise(r => { const i = ++s; w.set(i, r); ws.send(JSON.stringify({ id: i, method: m, params: p })); });
const ev = async e => (await c('Runtime.evaluate', { expression: e, returnByValue: true })).result?.result?.value;
await c('Page.navigate', { url });
for (let i = 0; i < 60; i++) {
  await new Promise(r => setTimeout(r, 2000));
  const st = await ev('document.readyState + "|" + document.title');
  if (st && st.startsWith('complete')) { fs.writeFileSync(out, await ev('document.documentElement.outerHTML')); console.log(st); break; }
}
ws.close();
