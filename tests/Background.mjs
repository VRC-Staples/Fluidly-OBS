import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {setImmediate} from 'node:timers/promises';
import {test} from 'node:test';
import {createContext, Script} from 'node:vm';

// Run after `node tools/BuildShader.mjs`. Execute the shipping scripts under a
// controlled Image lifecycle, without simulating WebGL or loading local files.
const html = readFileSync(new URL('../build/Fluidly-OBS.html', import.meta.url), 'utf8');
const scripts = Array.from(html.matchAll(/<script>([\s\S]*?)<\/script>/g), match => match[1]);
assert.equal(scripts.length, 3);
new Script(scripts.join('\n'), {filename: 'Fluidly-OBS.html'});
const [host, , shader] = scripts;
const start = shader.indexOf('      function applySetting(');
const end = shader.indexOf('      function setBackgroundColor(', start);
assert.ok(start >= 0 && end > start, 'Cannot locate the generated shader settings');
const script = new Script(host + shader.slice(start, end), {filename: 'Fluidly-OBS background'});

function fixture(origin = 'http://absolute') {
  const handlers = new Map();
  const requests = [], warnings = [], revoked = [];
  const backdrop = {style: {backgroundImage: ''}};
  const config = {TRANSPARENT: false};
  const properties = {backgroundOpacity: {value: 100}, reduced: {value: true}};
  class Image {
    set src(url) {
      this.url = url;
      this.loaded = this.onload;
      this.failed = this.onerror;
      requests.push(this);
    }
    removeAttribute(name) {
      assert.equal(name, 'src');
      this.cancelled = true;
    }
    decode() {
      this.decoding = Promise.withResolvers();
      return this.decoding.promise;
    }
    async ready(width = 640, height = 480) {
      this.naturalWidth = width;
      this.naturalHeight = height;
      this.loaded();
      await setImmediate();
    }
    async succeed() {
      await this.ready();
      assert.ok(this.decoding, 'Current request should reach decode');
      this.decoding.resolve();
      await setImmediate();
    }
  }
  const sandbox = createContext({
    window: {fluidReady: true, addEventListener: (name, fn) => handlers.set(name, fn)},
    console: {warn: (...args) => warnings.push(args.join(' '))},
    location: {origin}, Image, backdrop, config, properties, requestDraw() {},
    URL: {createObjectURL: () => 'blob:test', revokeObjectURL: url => revoked.push(url)},
    hostOrder: ['backgroundFile', 'backgroundOpacity'],
    validated: (_, value) => value,
    setValue(key, value) {
      properties[key].value = value;
      sandbox.applySetting(key, value);
    },
  });
  script.runInContext(sandbox);
  return {
    requests, warnings, revoked,
    settings: detail => handlers.get('fluidlySettings')({detail}),
    select: backgroundFile => handlers.get('fluidlySettings')({detail: {backgroundFile}}),
    picker: file => { sandbox.file = file; return new Script('loadImage(file)').runInContext(sandbox); },
    shown(image, transparent = Boolean(image)) {
      assert.equal(backdrop.style.backgroundImage, image ? `url("${image.url}")` : '');
      assert.equal(config.TRANSPARENT, transparent);
    },
  };
}

const a = 'D:\\Pictures\\A # café.png';
const b = 'D:\\Pictures\\Private B.JPG';
const c = 'E:/Other/C.webp';

async function showA(f) {
  f.select(a);
  assert.equal(f.requests.length, 1);
  assert.equal(f.requests[0].url, 'http://absolute/D:/Pictures/A%20%23%20caf%C3%A9.png');
  await f.requests[0].succeed();
  f.shown(f.requests[0]);
}

test('successful replacement, opacity without reload, and clear restore the color fallback', async () => {
  const f = fixture();
  await showA(f);
  f.settings({backgroundFile: a, backgroundOpacity: 0});
  f.shown(f.requests[0], false);
  f.settings({backgroundFile: b, backgroundOpacity: 75});
  f.shown();
  assert.equal(f.requests.length, 2);
  await f.requests[1].succeed();
  f.shown(f.requests[1]);
  f.select('  ');
  f.shown();
  f.select('');
  f.shown();
  assert.equal(f.requests.length, 2);
  assert.deepEqual(f.warnings, []);
});

test('invalid and unsupported replacements clear A without requesting a URL', async () => {
  for (const invalid of [null, 42, 'D:/Private/B.gif', 'D:/Private/B.svg', 'D:Private/B.png',
    'Private/B.png', 'https://example.test/Private/B.png', '//server/Private/B.png',
    'D:/Private/../B.png', 'D:/Private/./B.png', 'D:/Private//B.png', 'D:/Private ./B.png',
    'D:/Private/B?.png', 'D:/Private/\ud800.png']) {
    const f = fixture();
    await showA(f);
    f.select(invalid);
    f.shown();
    await setImmediate();
    f.select(invalid);
    await setImmediate();
    assert.equal(f.requests.length, 1, JSON.stringify(invalid));
    assert.equal(f.warnings.length, 1, JSON.stringify(invalid));
    assert.match(f.warnings[0], /Background image must be a local PNG, JPEG or WebP/);
    assert.doesNotMatch(f.warnings[0], /Private|https?:|[A-Z]:[\\/]/i);
  }
  const f = fixture('https://example.test');
  f.select(a);
  await setImmediate();
  assert.equal(f.requests.length, 0);
  assert.equal(f.warnings.length, 1);
});

test('dimension limits reject wide, tall and over-32-MP replacements before decode', async () => {
  for (const [width, height] of [[8193, 100], [100, 8193], [8000, 4001]]) {
    const f = fixture();
    await showA(f);
    f.select(b);
    await f.requests[1].ready(width, height);
    f.shown();
    f.select(b);
    assert.equal(f.requests.length, 2);
    assert.equal(f.requests[1].decoding, undefined);
    assert.equal(f.warnings.length, 1);
    assert.match(f.warnings[0], /exceeds 32 MP or 8192 pixels/);
  }
  const f = fixture();
  f.select(a);
  await f.requests[0].ready(8000, 4000);
  f.requests[0].decoding.resolve();
  await setImmediate();
  f.shown(f.requests[0]);
});

test('missing and decode-failed B get one same-path retry, then can be selected again after clear', async () => {
  const f = fixture();
  await showA(f);
  f.select(b);
  f.shown();
  for (let i = 0; i < 5; i++) f.select(b);
  assert.equal(f.requests.length, 2, 'Replays must not overlap the pending request');
  f.requests[1].failed(new Error(`Missing ${b}`));
  await setImmediate();
  f.shown();
  f.select(b);
  assert.equal(f.requests.length, 3);
  assert.equal(f.requests[2].url, f.requests[1].url);
  await f.requests[2].ready();
  f.requests[2].decoding.reject(new Error(`Could not decode ${b}`));
  await setImmediate();
  for (let i = 0; i < 5; i++) f.select(b);
  f.shown();
  assert.equal(f.requests.length, 3, 'No further requests after the retry fails');
  assert.equal(f.warnings.length, 1);
  assert.match(f.warnings[0], /Background image could not be loaded/);
  assert.doesNotMatch(f.warnings[0], /Private|Missing|https?:|[A-Z]:[\\/]/i);
  f.select('');
  f.select(b);
  assert.equal(f.requests.length, 4);
  await f.requests[3].succeed();
  f.shown(f.requests[3]);
});

test('a failed first decode can recover on replay without reloading after success', async () => {
  const f = fixture();
  f.select(b);
  await f.requests[0].ready();
  f.requests[0].decoding.reject(new Error('Corrupt'));
  await setImmediate();
  f.select(b);
  await f.requests[1].succeed();
  f.select(b);
  f.shown(f.requests[1]);
  assert.equal(f.requests.length, 2);
});

test('stale load, decode and error completions cannot replace C, restore after clear or arm a retry', async () => {
  const f = fixture();
  f.select(a);
  const [oldA] = f.requests;
  await oldA.ready();
  f.select(b);
  const oldB = f.requests[1];
  assert.equal(oldA.cancelled, true);
  f.select(c);
  assert.equal(oldB.cancelled, true);
  const active = f.requests[2];
  await active.succeed();
  oldA.decoding.resolve();
  await oldB.ready();
  f.shown(active);
  assert.equal(oldB.decoding, undefined);

  f.select(a);
  const clearedA = f.requests[3];
  await clearedA.ready();
  f.select('');
  clearedA.decoding.resolve();
  await setImmediate();
  f.shown();

  f.select(b);
  const staleB = f.requests[4];
  await staleB.ready();
  f.select(a);
  f.select(b);
  const newB = f.requests[6];
  staleB.decoding.reject(new Error(`Stale ${b}`));
  await setImmediate();
  f.select(b);
  assert.equal(f.requests.length, 7, 'A stale failure of the same path must not restart the current request');
  assert.deepEqual(f.warnings, []);
  await newB.succeed();
  f.shown(newB);
});

test('the upstream picker retains its 16 MiB and MIME gates and releases cleared blobs', async () => {
  const f = fixture();
  await showA(f);
  await f.picker({size: 16 * 1024 * 1024 + 1, type: 'image/png'});
  f.shown();
  await f.picker({size: 10, type: 'image/gif'});
  assert.equal(f.requests.length, 1);
  const done = f.picker({size: 16 * 1024 * 1024, type: 'image/png'});
  await f.requests[1].succeed();
  await done;
  f.shown(f.requests[1]);
  f.select('');
  f.shown();
  assert.deepEqual(f.revoked, ['blob:test']);
});
