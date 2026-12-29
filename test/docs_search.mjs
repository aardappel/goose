// Run with: node --test test/docs_search.mjs
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import test from 'node:test';
import { setImmediate } from 'node:timers/promises';
import { runInNewContext } from 'node:vm';

const script = readFileSync(new URL('../docs/site/search.js', import.meta.url), 'utf8');
const item = { title: 'Tutorial', heading: '', content: 'Learn Goose', url: 'tutorial.html' };

// Drive the same listeners the site installs, with explicitly settled fetches.
function setup() {
  const input = new EventTarget();
  input.blur = () => {};
  const results = { style: {}, innerHTML: '' };
  const doc = new EventTarget();
  doc.querySelector = () => ({ appendChild() {} });
  doc.createElement = () => ({ contains: target => target === input });
  doc.getElementById = id => id === 'doc-search' ? input : results;
  const requests = [];
  const fetch = () => new Promise((resolve, reject) => requests.push({ resolve, reject }));
  runInNewContext(script, { document: doc, fetch, root: '', searchFile: 'index.json',
                            console: { error() {} } });
  function type(query) {
    input.value = query;
    input.dispatchEvent(new Event('input'));
  }
  function respond(items) {
    requests.at(-1).resolve({ ok: true, json: async () => items });
    return setImmediate();
  }
  return { input, results, doc, requests, type, respond };
}

test('coalesces loads, retries after failure, and searches the latest query', async () => {
  const { input, results, requests, type, respond } = setup();
  type('tutorial');
  input.dispatchEvent(new Event('focus'));
  assert.equal(requests.length, 1);
  assert.match(results.innerHTML, /Loading/);

  requests[0].reject(new Error('offline'));
  await setImmediate();
  assert.match(results.innerHTML, /unavailable/i);
  assert.equal(requests.length, 1);

  type('missing');
  type('goose');
  assert.equal(requests.length, 2);
  await respond([item]);
  assert.match(results.innerHTML, /href="tutorial.html"/);
  type('missing');
  assert.match(results.innerHTML, /No results found/);
  assert.equal(requests.length, 2);
});

for (const dismiss of ['Escape', 'outside click']) {
  test(`${dismiss} keeps delayed results closed until the next interaction`, async () => {
    const { input, results, doc, type, respond } = setup();
    type('goose');
    if (dismiss === 'Escape') {
      input.dispatchEvent(Object.assign(new Event('keydown'), { key: 'Escape' }));
    } else {
      doc.dispatchEvent(new Event('click'));
    }
    await respond([item]);
    assert.equal(results.style.display, 'none');
    input.dispatchEvent(new Event('focus'));
    assert.equal(results.style.display, 'block');
    assert.match(results.innerHTML, /href="tutorial.html"/);
  });
}
