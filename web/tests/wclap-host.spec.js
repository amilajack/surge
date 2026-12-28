// SPDX-License-Identifier: GPL-3.0-or-later
// The Vector WCLAP in a minimal webview host (web/tests/wclap-host): module.wasm
// in a DSP worker, audio through an AudioWorklet, and the editor page in a
// sandboxed srcdoc frame (opaque origin, no network) built from get_resource.
// Package the bundle first: web/scripts/package-wclap.py. Headless; with
// SURGE_TEST_SILENT_OUTPUT=1 Chrome renders audio to a silent output.
import {test, expect} from '@playwright/test';
import {spawn} from 'node:child_process';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import {root, juceHash} from './helpers/wclap.js';

const bundle = process.env.SURGE_WCLAP_BUNDLE || path.join(root, 'build-wclap/vector.wclap');
const ready = fs.existsSync(path.join(bundle, 'ui/index.html'));
const port = 18000 + (process.pid % 1000);
const origin = `http://127.0.0.1:${port}`;
const VOLUME = juceHash('volume');
let server, directory, page;
const frameRequests = [];

test.describe.configure({mode: 'serial'});

test.beforeAll(async ({browser}) => {
  if (!ready) return;
  // The host, the host library and the bundle under one isolated origin.
  directory = fs.mkdtempSync(path.join(os.tmpdir(), 'surge-wclap-host-'));
  fs.symlinkSync(path.join(root, 'web/tests/wclap-host'), path.join(directory, 'host'));
  fs.symlinkSync(path.join(root, 'web/wclap/host'), path.join(directory, 'lib'));
  fs.symlinkSync(bundle, path.join(directory, 'bundle'));
  server = spawn('python3', [path.join(root, 'web/scripts/serve.py'), '--directory', directory, '--port', String(port)], {stdio: 'ignore'});
  await expect.poll(() => fetch(origin + '/host/index.html').then(r => r.status).catch(() => 0), {timeout: 10000}).toBe(200);
  page = await browser.newPage({viewport: {width: 1680, height: 1120}});
  page.setDefaultTimeout(30000);
  // Every request the editor frame makes (blob: and data: URLs are not network).
  page.on('request', request => {
    if (request.frame() !== page.mainFrame() && !/^(blob|data):/.test(request.url())) frameRequests.push(request.url());
  });
  await page.goto(origin + '/host/index.html');
  await page.locator('#start').click();
});

test.afterAll(async () => {
  await page?.close();
  server?.kill();
  if (directory) fs.rmSync(directory, {recursive: true, force: true});
});

test.beforeEach(() => test.skip(!ready, 'Package the WCLAP bundle first (web/scripts/package-wclap.py).'));

const call = (method, args) => page.evaluate(([method, args]) => wclapHost.call(method, args), [method, args]);
// The editor frame, once it has the plug-in's snapshot.
async function editor() {
  let found = null;
  await expect.poll(async () => {
    found = page.frames().find(frame => frame !== page.mainFrame());
    return found ? found.evaluate(() => globalThis.Module?._surge_wclap_ui_connected?.() ?? 0).catch(() => 0) : 0;
  }, {timeout: 60000}).toBe(1);
  return found;
}
const patchName = frame => frame.evaluate(() => Module.ccall('surge_browser_patch_name', 'string', [], []));
// The editor's own (stand-in) value of a desktop parameter id.
const editorValue = (frame, id) => frame.evaluate(id => {
  const info = JSON.parse(Module.ccall('surge_wam_parameter_info', 'string', [], []));
  const index = info.findIndex(entry => entry.id === id);
  return Module.HEAPF32[(Module._surge_wam_parameter_values() >> 2) + index];
}, id);
const metaName = bytes => /<meta name="([^"]*)"/.exec(Buffer.from(bytes).toString('latin1'))?.[1];

test('the host opens the editor page from get_resource in a sandboxed, isolated frame', async () => {
  const frame = await editor();
  const worker = await frame.evaluate(async () => ({
    juce: await SurgeWclapPage.call('surge_browser_ui_thread_is_worker', 'number'),
    canvases: await SurgeWclapPage.call('surge_browser_worker_canvas_count', 'number'),
  }));
  expect(worker.juce).toBe(1);
  expect(worker.canvases).toBeGreaterThan(0);
  // A connected worker may still be loading fonts for its first visible frame.
  await expect.poll(() => frame.evaluate(() =>
    SurgeWclapPage.call('surge_browser_worker_paint_calls', 'number')), {timeout: 60000}).toBeGreaterThan(0);
  const iframe = page.locator('#window iframe');
  await expect(iframe).toHaveAttribute('sandbox', 'allow-scripts');
  expect(await frame.evaluate(() => ({origin: self.origin, isolated: crossOriginIsolated, page: location.href,
    csp: document.querySelector('meta[http-equiv="Content-Security-Policy"]')?.content}))).toEqual({
    origin: 'null', isolated: true, page: 'about:srcdoc', csp: expect.stringContaining("default-src 'none'")});
  expect(await patchName(frame)).toBe('Init Wavetable');
  // The page reached nothing but get_resource: no network request left the frame.
  expect(frameRequests).toEqual([]);
  // The editor asked for its size and the host resized the window to it.
  const editorSize = await frame.evaluate(() => {
    const canvas = SurgeHost.mainCanvas;
    return [Math.round(canvas.getBoundingClientRect().width), Math.round(canvas.getBoundingClientRect().height)];
  });
  expect(editorSize[0] / editorSize[1]).toBeCloseTo(1440 / 924, 2);
  await expect.poll(async () => [Number(await iframe.getAttribute('width')), Number(await iframe.getAttribute('height'))])
    .toEqual(editorSize);
  if (process.env.VECTOR_SCREENSHOT) await iframe.screenshot({path: process.env.VECTOR_SCREENSHOT});
});

test('the Vector header, performance strip and keyboard occupy separate regions', async () => {
  const frame = await editor();
  const iframe = page.locator('#window iframe');
  await expect.poll(async () => {
    const png = await iframe.screenshot();
    return page.evaluate(async base64 => {
      const bytes = Uint8Array.from(atob(base64), c => c.charCodeAt(0));
      const bitmap = await createImageBitmap(new Blob([bytes], {type: 'image/png'}));
      const ctx = new OffscreenCanvas(1440, 924).getContext('2d');
      ctx.drawImage(bitmap, 1, 1, bitmap.width - 2, bitmap.height - 2, 0, 0, 1440, 924);
      bitmap.close();
      const pixel = (x, y) => [...ctx.getImageData(x, y, 1, 1).data].slice(0, 3);
      return [pixel(37, 22), pixel(116, 13), pixel(24, 844), pixel(194, 874), pixel(1350, 850)];
    }, png.toString('base64'));
  }, {timeout: 30000}).toEqual([[0, 214, 160], [255, 201, 0], [255, 201, 0], [65, 65, 69], [38, 38, 39]]);
  const fileButton = await frame.locator('#user-files').boundingBox();
  const panel = await iframe.boundingBox();
  expect(fileButton.y + fileButton.height).toBeLessThan(panel.y + panel.height * 46 / 924);
});

// Pixels of the editor window in its 1440 x 924 design space.
async function region(x, y, w, h) {
  const png = await page.locator('#window iframe').screenshot();
  return page.evaluate(async ([base64, x, y, w, h]) => {
    const bytes = Uint8Array.from(atob(base64), c => c.charCodeAt(0));
    const bitmap = await createImageBitmap(new Blob([bytes], {type: 'image/png'}));
    const ctx = new OffscreenCanvas(1440, 924).getContext('2d');
    ctx.drawImage(bitmap, 1, 1, bitmap.width - 2, bitmap.height - 2, 0, 0, 1440, 924);
    bitmap.close();
    const data = ctx.getImageData(x, y, w, h).data, pixels = [];
    for (let i = 0; i < data.length; i += 4) pixels.push([data[i], data[i + 1], data[i + 2]]);
    return pixels;
  }, [png.toString('base64'), x, y, w, h]);
}

test('the loading cover lifts on a painted editor', async ({browser}) => {
  const fresh = await browser.newPage({viewport: {width: 1680, height: 1120}});
  try {
    await fresh.goto(origin + '/host/index.html');
    await fresh.locator('#start').click();
    const frame = () => fresh.frames().find(f => f !== fresh.mainFrame());
    // Watch while the editor still loads. Note how much the worker had painted
    // when the cover lifted.
    await expect.poll(() => frame()?.evaluate(() => {
      const cover = document.getElementById('wclap-status');
      if (!cover || cover.hidden) return false;
      new MutationObserver(() => {
        if (cover.hidden) globalThis.liftedAt ??= {
          connected: Module._surge_wclap_ui_connected(),
          paints: SurgeWclapPage.call('surge_browser_worker_paint_calls', 'number')};
      }).observe(cover, {attributes: true});
      return true;
    }).catch(() => false), {timeout: 10000, intervals: [20]}).toBe(true);
    await expect.poll(() => frame().evaluate(() => !!globalThis.liftedAt), {timeout: 25000}).toBe(true);
    const lifted = await frame().evaluate(async () => ({...liftedAt, paints: await liftedAt.paints}));
    expect(lifted.connected).toBe(1);
    expect(lifted.paints).toBeGreaterThan(0);
  } finally {
    await fresh.close();
  }
});

test('the matrix shows routed depths and leaves unrouted cells blank', async () => {
  const frame = await editor();
  // The initial patch can rebuild the panel, which drops a click.
  await expect(async () => {
    await frame.getByRole('button', {name: 'Matrix', exact: true}).dispatchEvent('click');
    await expect(frame.getByRole('button', {name: 'Routing list', exact: true})).toBeAttached({timeout: 1500});
  }).toPass({timeout: 15000});
  const mint = pixels => pixels.filter(([r, g, b]) => g > 180 && b > 160 && r < 140).length;
  // Row 8 is macro 2, which the first patch routes to the filter 1 cutoff in column 1.
  await expect.poll(async () => mint(await region(191, 330, 97, 14)), {timeout: 30000}).toBeGreaterThan(20);
  expect(mint(await region(441, 330, 97, 14))).toBe(0);
  await frame.getByRole('button', {name: 'Osc', exact: true}).dispatchEvent('click');
});

test('the classic controls fill the window, stay open across a rebuild, and lead back', async () => {
  const frame = await editor();
  const back = frame.getByRole('button', {name: 'Vector', exact: true});
  // Leaving the matrix can still be rebuilding the panel, which drops a click.
  await expect(async () => {
    if (!(await back.count()))
      await frame.getByRole('button', {name: 'More', exact: true}).dispatchEvent('click');
    await expect(back).toHaveCount(1, {timeout: 1500});
  }).toPass({timeout: 15000});
  // The classic effect column is light. Unscaled, this area was empty panel.
  const light = async () => {
    const pixels = await region(1200, 600, 60, 160);
    return pixels.filter(([r, g, b]) => Math.min(r, g, b) > 150).length / pixels.length;
  };
  await expect.poll(light, {timeout: 30000}).toBeGreaterThan(0.5);
  const {box, canvas} = await frame.evaluate(() => ({canvas: SurgeHost.mainCanvas.getBoundingClientRect().height,
    box: document.querySelector('[aria-label="Vector"]')?.getBoundingClientRect().bottom}));
  if (box) expect(box).toBeLessThanOrEqual(canvas);
  // A patch load rebuilds the editor.
  const patch = fs.readFileSync(path.join(root, 'resources/data/patches_factory/Templates/Init Saw.fxp')).subarray(60);
  const original = await call('saveState');
  expect(await page.evaluate(bytes => wclapHost.call('loadState', {bytes: new Uint8Array(bytes)}), [...patch])).toBe(true);
  await expect.poll(() => patchName(frame), {timeout: 30000}).toBe('Init Saw');
  await page.waitForTimeout(500);
  await expect(back).toHaveCount(1);
  expect(await page.evaluate(bytes => wclapHost.call('loadState', {bytes: new Uint8Array(bytes)}), Object.values(original))).toBe(true);
  await expect.poll(() => patchName(frame), {timeout: 30000}).toBe('Init Wavetable');
  await back.dispatchEvent('click');
  await expect(frame.getByRole('button', {name: 'Matrix', exact: true})).toBeAttached();
});

test('a browser without WebGPU explains why the editor cannot open', async ({browser}) => {
  const unsupported = await browser.newPage();
  try {
    await unsupported.goto(origin + '/host/index.html');
    const html = fs.readFileSync(path.join(bundle, 'ui/index.html'), 'utf8').replace('<script>',
      '<script>Object.defineProperty(navigator,"gpu",{value:undefined,configurable:true})</script><script>');
    await unsupported.evaluate(srcdoc => {
      const iframe = document.createElement('iframe');
      iframe.id = 'unsupported-editor';
      iframe.setAttribute('sandbox', 'allow-scripts');
      iframe.setAttribute('allow', 'cross-origin-isolated');
      iframe.srcdoc = srcdoc;
      document.body.append(iframe);
    }, html);
    await expect(unsupported.frameLocator('#unsupported-editor').locator('#wclap-message'))
      .toContainText('Vector requires WebGPU');
  } finally {
    await unsupported.close();
  }
});

test('notes play through the DSP and the editor shows meters, voices and keys', async () => {
  const frame = await editor();
  await call('stats');
  // Extend decay so the note cannot finish before
  // the first frame on a busy test runner.
  const id = juceHash('a_env1_decay');
  const original = (await call('param', {id})).value;
  await call('automate', {id, value: 0.75});
  await expect.poll(() => editorValue(frame, 'a_env1_decay'), {timeout: 20000}).toBeCloseTo(0.75, 5);
  await expect(frame.locator('#vector-motion')).toBeAttached();
  // Sample the actual composited layer while a note is held. A single
  // note-on repaint or a marker frozen at the same position must fail.
  const moving = frame.evaluate(async () => {
    const layer = document.getElementById('vector-motion');
    const ctx = layer.getContext('webgpu');
    const {device} = VectorGPU;
    const positions = new Set();
    const finish = GPUCommandEncoder.prototype.finish;
    const acquire = ctx.getCurrentTexture.bind(ctx);
    let texture, pending;
    ctx.getCurrentTexture = () => (texture = acquire());
    const buffer = device.createBuffer({size:1536,usage:GPUBufferUsage.MAP_READ | GPUBufferUsage.COPY_DST});
    GPUCommandEncoder.prototype.finish = function(...args) {
      if (texture && !pending) {
        this.copyTextureToBuffer({texture,origin:[187,525]},
          {buffer,bytesPerRow:1536},[357,1]);
        pending = Promise.resolve().then(async () => {
          await buffer.mapAsync(GPUMapMode.READ);
          const pixels = new Uint8Array(buffer.getMappedRange());
          const x = pixels.findIndex((v,i) => i % 4 === 3 && v > 100);
          if (x >= 0) positions.add(x);
          buffer.unmap();
          pending = false;
        });
      }
      texture = null;
      return finish.apply(this,args);
    };
    const end = performance.now() + 5000;
    while (performance.now() < end && positions.size < 4)
      await new Promise(resolve => setTimeout(resolve, 35));
    GPUCommandEncoder.prototype.finish = finish;
    delete ctx.getCurrentTexture;
    await pending;
    buffer.destroy();
    return positions.size;
  });
  await call('note', {key: 60, velocity: 0.8, on: true});
  await expect.poll(async () => (await call('stats')).peak, {timeout: 10000}).toBeGreaterThan(0.01);
  await expect.poll(() => frame.evaluate(() => Module._surge_wclap_ui_meter())).toBeGreaterThan(0);
  await expect.poll(() => frame.evaluate(() => Module._surge_browser_active_voices())).toBeGreaterThan(0);
  expect(await moving).toBeGreaterThanOrEqual(4);
  await call('automate', {id, value: original});
  await call('note', {key: 60, on: false});
  await expect.poll(() => frame.evaluate(() => Module._surge_browser_active_voices()), {timeout: 15000}).toBe(0);
});

test('project scale follows the parent window and never alters note input', async () => {
  const frame = await editor();
  const send = mask => page.locator('#window iframe').evaluate((iframe, mask) =>
    iframe.contentWindow.postMessage({type: 'sonata.vector.scale', mask}, '*'), mask);
  const read = () => frame.evaluate(() =>
    SurgeWclapPage.call('vector_project_scale', 'number', ['number'], [-1]));
  await send(0xab5);
  await expect.poll(read).toBe(0xab5);
  await send(0x1001);
  await send('0');
  await frame.evaluate(() => window.postMessage({type: 'sonata.vector.scale', mask: 0xfff}, '*'));
  // C sharp remains playable under C major.
  await call('note', {key: 61, velocity: 0.8, on: true});
  await expect.poll(() => frame.evaluate(() => Module._surge_browser_active_voices())).toBeGreaterThan(0);
  expect(await read()).toBe(0xab5);
  await call('note', {key: 61, on: false});
  await send(0x5ad);
  await expect.poll(read).toBe(0x5ad);
  await send(0);
  await expect.poll(read).toBe(0);
});

test('the host theme recolors the page and the running editor, whole or not at all', async () => {
  const frame = await editor();
  const names = ['base', 'rail', 'panel', 'raised', 'selection', 'ink', 'muted', 'accent', 'accentText',
    'mod', 'modText', 'signal', 'error', 'number', 'string'];
  const light = Object.fromEntries(names.map((name, i) => [name, ['#f6f8fa', '#ffffff', '#eff2f5', '#d1d9e0', '#bbdfff',
    '#1f2328', '#59636e', '#0969da', '#0969da', '#1b7c83', '#1b7c83', '#1a7f37', '#cf222e', '#0550ae', '#953800'][i]]));
  const dark = Object.fromEntries(names.map((name, i) => [name, ['#0c0c0d', '#19191a', '#262627', '#414145', '#334155',
    '#d4d4d7', '#a3a3ac', '#ffc900', '#ffc900', '#5eead4', '#5eead4', '#00d6a0', '#ff8585', '#a9bcff', '#ffab83'][i]]));
  const send = message => page.locator('#window iframe').evaluate((iframe, message) =>
    iframe.contentWindow.postMessage({type: 'sonata.vector.theme', ...message}, '*'), message);
  // Quiet fills in design units: the patch line, a macro's panel and the well behind the filter plot.
  const fills = async () => {
    const png = await page.locator('#window iframe').screenshot();
    return page.evaluate(async base64 => {
      const bytes = Uint8Array.from(atob(base64), c => c.charCodeAt(0));
      const bitmap = await createImageBitmap(new Blob([bytes], {type: 'image/png'}));
      const ctx = new OffscreenCanvas(1440, 924).getContext('2d');
      ctx.drawImage(bitmap, 1, 1, bitmap.width - 2, bitmap.height - 2, 0, 0, 1440, 924);
      const at = (x, y) => '#' + Array.from(ctx.getImageData(x, y, 1, 1).data.slice(0, 3), v => v.toString(16).padStart(2, '0')).join('');
      return {rail: at(668, 32), panel: at(1104, 895), base: at(1300, 122)};
    }, png.toString('base64'));
  };
  const revision = () => frame.evaluate(() => SurgeWclapPage.call('vector_theme', 'number', ['string'], ['']));
  const before = await revision();
  await send({scheme: 'light', colors: light});
  await expect.poll(revision).toBe(before + 1);
  await expect.poll(fills, {timeout: 20000}).toEqual({rail: light.rail, panel: light.panel, base: light.base});
  expect(await frame.evaluate(() => [getComputedStyle(document.body).backgroundColor, document.documentElement.style.colorScheme]))
    .toEqual(['rgb(246, 248, 250)', 'light']);
  if (process.env.VECTOR_LIGHT_SCREENSHOT) await page.locator('#window iframe').screenshot({path: process.env.VECTOR_LIGHT_SCREENSHOT});
  // A color that is missing or not a color leaves the whole theme out.
  await send({scheme: 'dark', colors: {...dark, ink: 'red'}});
  await send({scheme: 'dark', colors: {...dark, string: undefined}});
  await send({scheme: 'dim', colors: dark});
  await send({scheme: 'light', colors: light});
  expect(await revision()).toBe(before + 1);
  await send({scheme: 'dark', colors: dark});
  await expect.poll(fills, {timeout: 20000}).toEqual({rail: dark.rail, panel: dark.panel, base: dark.base});
  // Code typed into an open editor stays, and can still be applied.
  const press = name => frame.getByRole('button', {name, exact: true}).first().dispatchEvent('click');
  await press('Global');
  // The Osc page has a Formula button too, for the LFO's shape.
  await expect(frame.getByRole('button', {name: 'Shortcuts', exact: true})).toBeAttached();
  await press('Formula');
  const apply = frame.getByRole('button', {name: 'Apply', exact: true}).last();
  await expect(apply).toBeDisabled();
  const box = await page.locator('#window iframe').boundingBox();
  await page.mouse.click(box.x + 1 + 690 * (box.width - 2) / 1440, box.y + 1 + 350 * (box.height - 2) / 924);
  await page.keyboard.type('-- mine');
  await expect(apply).toBeEnabled();
  await send({scheme: 'light', colors: light});
  await expect.poll(revision).toBe(before + 3);
  await expect.poll(async () => (await fills()).rail, {timeout: 20000}).toBe(light.rail);
  await expect(apply).toBeEnabled();
  await send({scheme: 'dark', colors: dark});
  await expect.poll(async () => (await fills()).rail, {timeout: 20000}).toBe(dark.rail);
  await apply.dispatchEvent('click');
  await expect(apply).toBeDisabled();
  await frame.getByRole('button', {name: 'close', exact: true}).last().dispatchEvent('click');
  await expect(async () => {
    await press('Osc');
    await expect(frame.getByRole('button', {name: 'Timeline', exact: true})).toBeAttached({timeout: 1500});
  }).toPass({timeout: 15000});
});

test('wheel assignment opens the matrix without moving the target', async () => {
  const frame = await editor();
  const iframe = page.locator('#window iframe');
  const button = name => frame.getByRole('button', {name, exact: true});
  const press = name => button(name).dispatchEvent('click');
  await press('Timeline');
  const box = await iframe.boundingBox();
  const move = (x, y) => page.mouse.move(box.x + 1 + x * (box.width - 2) / 1440,
    box.y + 1 + y * (box.height - 2) / 924);
  const id = juceHash('a_filter1_cutoff');
  const original = (await call('param', {id})).value;
  for (const drag of [false, true]) {
    await expect(button('Timeline')).toBeAttached();
    await move(69, 913);
    await page.mouse.down();
    if (!drag) {
      await page.mouse.up();
      await expect(frame.getByRole('button', {name: /^Cancel /})).toBeAttached();
    }
    await move(1132, 316);
    if (!drag) await page.mouse.down();
    await page.mouse.up();
    await expect(button('Routing list')).toBeAttached();
    expect((await call('param', {id})).value).toBe(original);
    await press('Osc');
  }
  await press('Timeline');
});

test('keyboard monitors output and maps both filter flags through host automation', async () => {
  const frame = await editor();
  const iframe = page.locator('#window iframe');
  const mode = async name => {
    const option = frame.getByRole('menuitem', {name, exact: true});
    await expect(async () => {
      if (!await frame.getByRole('menu').count()) {
        const bounds = await iframe.boundingBox();
        await page.mouse.click(bounds.x + 1 + 1043 * (bounds.width - 2) / 1440,
          bounds.y + 1 + 818 * (bounds.height - 2) / 924);
      }
      await expect(option).toBeAttached({timeout: 1500});
    }).toPass({timeout: 20000});
    await option.dispatchEvent('click');
    await expect(frame.getByRole('menu')).toHaveCount(0);
  };
  const frames = () => frame.evaluate(() => Module._surge_wclap_ui_scope_frames());
  const before = await frames();
  await mode('Output spectrum');
  await call('note', {key: 69, velocity: 0.9, on: true});
  await expect.poll(frames, {timeout: 30000}).toBeGreaterThan(before + 16384);
  if (process.env.VECTOR_STRIP_SCREENSHOTS)
    await iframe.screenshot({path: path.join(process.env.VECTOR_STRIP_SCREENSHOTS, 'spectrum.png')});
  await mode('Stereo scope');
  const start = await frames();
  await expect.poll(frames, {timeout: 30000}).toBeGreaterThan(start + 4096);
  await call('note', {key: 69, on: false});
  await mode('Filter response');
  const box = await iframe.boundingBox();
  const move = (x, y) => page.mouse.move(box.x + 1 + x * (box.width - 2) / 1440,
    box.y + 1 + y * (box.height - 2) / 924);
  for (let i = 1; i <= 2; ++i) {
    const id = juceHash('a_filter' + i + '_cutoff');
    const original = (await call('param', {id})).value;
    const y = i === 1 ? 849 : 884;
    await move(250, y);
    await page.mouse.down();
    await move(i === 1 ? 700 : 1100, y);
    await page.mouse.up();
    const result = expect.poll(async () => (await call('param', {id})).value, {timeout: 10000});
    if (i === 1) await result.toBeLessThan(original - 0.05);
    else await result.toBeGreaterThan(original + 0.02);
    await call('automate', {id, value: original});
  }
  await mode('Keys');
});

test('the oscilloscope streams the plug-in output while it is open', async () => {
  const frame = await editor();
  const before = await frame.evaluate(() => Module._surge_wclap_ui_scope_frames());
  await frame.locator('canvas').first().focus();
  await page.keyboard.press('Alt+o');
  await expect(frame.getByRole('group', {name: 'Oscilloscope', exact: true})).toBeAttached();
  await call('note', {key: 64, velocity: 0.8, on: true});
  await expect.poll(() => frame.evaluate(() => Module._surge_wclap_ui_scope_frames()), {timeout: 10000}).toBeGreaterThan(before + 4800);
  await call('note', {key: 64, on: false});
  await page.keyboard.press('Alt+o');
  await expect(frame.getByRole('group', {name: 'Oscilloscope', exact: true})).toHaveCount(0);
});

test('dragging a knob in the editor changes the DSP and reaches the host as automation', async () => {
  const frame = await editor();
  await call('stats');
  const before = (await call('param', {id: VOLUME})).value;
  // Vector's main volume is in the top strip. The underlying skin's
  // slider belongs to the extended editor and has different bounds.
  const box = await page.locator('#window iframe').boundingBox();
  const start = {x: box.x + 1 + 1325 * (box.width - 2) / 1440,
    y: box.y + 1 + 22 * (box.height - 2) / 924};
  await page.mouse.move(start.x, start.y);
  await page.mouse.down();
  await page.mouse.move(start.x, start.y + 60, {steps: 12});
  await page.mouse.up();
  await expect.poll(async () => (await call('param', {id: VOLUME})).value).toBeLessThan(before - 0.01);
  // The host recorded the edit with a gesture, as it would from a desktop plug-in.
  // The worker can deliver gesture-end after the last parameter update.
  const events = [];
  await expect.poll(async () => {
    events.push(...(await call('stats')).outEvents.filter(event => event.id === VOLUME));
    return events.map(event => event.type);
  }).toEqual(expect.arrayContaining([7, 5, 8]));
  // Compare the committed value after gesture-end. The first changed
  // DSP value can still be one of the twelve intermediate mouse moves.
  const dsp = (await call('param', {id: VOLUME})).value;
  expect(await editorValue(frame, 'volume')).toBeCloseTo(dsp, 5);
});

test('host automation moves the editor controls', async () => {
  const frame = await editor();
  await call('automate', {id: VOLUME, value: 0.31});
  await expect.poll(() => editorValue(frame, 'volume')).toBeCloseTo(0.31, 5);
  await call('automate', {id: juceHash('macro_2'), value: 0.6});
  await expect.poll(() => editorValue(frame, 'macro_2')).toBeCloseTo(0.6, 5);
  // Nothing echoes back to the host.
  expect((await call('stats')).outEvents.filter(event => event.id === VOLUME && event.type === 5)).toEqual([]);
});

test('loading a patch in the editor changes the DSP through state', async () => {
  const frame = await editor();
  await frame.evaluate(() => Module.ccall('surge_browser_request_patch', 'number', ['string'],
    ['/factory/patches_factory/Templates/Init Sine.fxp']));
  await expect.poll(() => patchName(frame), {timeout: 30000}).toBe('Init Sine');
  await expect.poll(async () => metaName(await call('saveState')), {timeout: 10000}).toBe('Init Sine');
  // A structural edit made in the editor (a tuning, through its own loader, which
  // records no undo step) also reaches the DSP, after the patch load has settled.
  await page.waitForTimeout(2500);
  await frame.evaluate(async () => {
    await SurgeFactory.library.install('tuning_library/SCL/35.1 CET - Wendy Carlos - Gamma.scl', FS);
    Module.ccall('surge_browser_load_tuning', 'number', ['string'], ['/factory/tuning_library/SCL/35.1 CET - Wendy Carlos - Gamma.scl']);
  });
  await expect.poll(async () => Buffer.from(await call('saveState')).toString('latin1'), {timeout: 10000})
    .toMatch(/<hasTuning v="1"/);
});

test('a filtered preset plots both responses and keeps the editor worker responsive', async () => {
  const frame = await editor();
  // Bell 2 uses LP and HP kernels. A SIMD call through a JS exception
  // trampoline previously stopped the worker on its first filter plot.
  const patch = fs.readFileSync(path.join(root, 'resources/data/patches_factory/Plucks/Bell 2.fxp')).subarray(60);
  expect(await page.evaluate(bytes => wclapHost.call('loadState', {bytes: new Uint8Array(bytes)}), [...patch])).toBe(true);
  await expect.poll(() => patchName(frame), {timeout: 30000}).toBe('Bell 2');
  const paints = () => frame.evaluate(() => SurgeWclapPage.call('surge_browser_worker_paint_calls', 'number'));
  const initial = await paints();
  await frame.getByRole('button', {name: 'FILTER 2', exact: true}).dispatchEvent('click');
  await expect.poll(paints, {timeout: 20000}).toBeGreaterThan(initial);
  await expect(frame.locator('#wclap-status')).toBeHidden();
  await frame.getByRole('button', {name: 'FILTER 1', exact: true}).dispatchEvent('click');
});

test('a host state load updates the editor, and reopening the window restores the patch', async () => {
  let frame = await editor();
  const fm2 = fs.readFileSync(path.join(root, 'resources/data/patches_factory/Templates/Init FM2.fxp')).subarray(60);
  expect(await page.evaluate(bytes => wclapHost.call('loadState', {bytes: new Uint8Array(bytes)}), [...fm2])).toBe(true);
  await expect.poll(() => patchName(frame)).toBe('Init FM2');
  await page.evaluate(() => wclapHost.reopen());
  frame = await editor();
  expect(await patchName(frame)).toBe('Init FM2');
  expect(frameRequests).toEqual([]);
  expect(await editorValue(frame, 'volume')).toBeCloseTo((await call('param', {id: VOLUME})).value, 5);
});

test('a quiet plug-in the host let sleep wakes when the editor opens, and the output meter shows the host state', async () => {
  await page.evaluate(() => wclapHost.closeWindow());
  // Silent with no editor: the host stops processing it.
  await expect.poll(async () => (await call('stats')).asleep, {timeout: 10000}).toBe(true);
  const before = (await call('stats')).wakes;
  await page.evaluate(() => wclapHost.openWindow());
  const frame = await editor();
  // Opening the editor asks the host to process: meters, CPU and voices run, and the
  // meter shows the output, before any note plays.
  await expect.poll(async () => (await call('stats')).wakes).toBeGreaterThan(before);
  await expect.poll(() => frame.evaluate(() => Module._surge_wclap_ui_audio_active())).toBe(1);
  await page.waitForTimeout(500);
  expect((await call('stats')).asleep, 'a visible editor keeps it awake').toBe(false);
  // Hidden, the host may let it sleep again, and the meter says the output stopped.
  expect(await call('guiHide')).toBe(true);
  await expect.poll(async () => (await call('stats')).asleep, {timeout: 10000}).toBe(true);
  await expect.poll(() => frame.evaluate(() => Module._surge_wclap_ui_audio_active())).toBe(0);
  expect(await call('guiShow')).toBe(true);
  await expect.poll(() => frame.evaluate(() => Module._surge_wclap_ui_audio_active())).toBe(1);
});

test('the host resizes the window and the editor zooms to fit; the host scale sizes the canvas', async () => {
  const frame = await editor();
  // 1400 x 900 adjusts to the largest zoom that fits: 97 %.
  expect(await page.evaluate(() => wclapHost.setSize(1400, 900))).toMatchObject({ok: true, width: 1396, height: 896});
  const size = await page.evaluate(() => wclapHost.setSize(2160, 1386));
  expect(size, '150 %, which adjusts to itself').toMatchObject({ok: true, width: 2160, height: 1386});
  const canvasSize = () => frame.evaluate(() => {
    const canvas = SurgeHost.mainCanvas;
    return {css: [parseInt(canvas.style.width), parseInt(canvas.style.height)], pixels: [canvas.width, canvas.height]};
  });
  await expect.poll(async () => (await canvasSize()).css, {timeout: 30000}).toEqual([2160, 1386]);
  await expect.poll(async () => /<instanceZoomFactor v="(\d+)"/.exec(Buffer.from(await call('saveState')).toString('latin1'))?.[1]).toBe('150');
  // The editor's answer was the host's own size: no request back.
  expect((await page.evaluate(() => wclapHost.events())).filter(event => event.name === 'resize').at(-1)).toBeUndefined();
  expect(await call('guiSetScale', {scale: 2})).toBe(true);
  await expect.poll(async () => (await canvasSize()).pixels, {timeout: 30000}).toEqual([4320, 2772]);
  expect(await call('guiSetScale', {scale: 1})).toBe(true);
  await expect.poll(async () => (await canvasSize()).pixels, {timeout: 30000}).toEqual([2160, 1386]);
  await page.evaluate(() => wclapHost.setSize(1440, 924));
  await expect.poll(async () => (await canvasSize()).css, {timeout: 30000}).toEqual([1440, 924]);
});

test('a structural edit in the editor reaches the DSP as the part it changed, not as a reload', async () => {
  const frame = await editor();
  const states = await frame.evaluate(() => Module._surge_wclap_ui_states_sent());
  const deltas = await frame.evaluate(() => Module._surge_wclap_ui_deltas_sent());
  // The extended editor owns the macro context menu.
  // The initial patch can rebuild the panel while the worker handles a click.
  const back = frame.getByRole('button', {name: 'Vector', exact: true});
  await expect(async () => {
    if (!(await back.count()))
      await frame.getByRole('button', {name: 'More', exact: true}).dispatchEvent('click');
    await expect(back).toHaveCount(1, {timeout: 1500});
  }).toPass({timeout: 30000});
  // Rename macro 1 through its menu, as a user does.
  const macro = frame.getByRole('group', {name: 'Macro 1', exact: true});
  await expect(async () => {
    const box = await macro.boundingBox();
    await page.mouse.click(box.x + box.width / 2, box.y + box.height / 2, {button: 'right'});
    await expect(frame.getByRole('menu')).toHaveCount(1, {timeout: 1000});
  }).toPass();
  await frame.getByRole('menu').last().locator('[aria-label="Rename Macro..."]').first().dispatchEvent('click');
  await frame.getByRole('textbox', {name: 'Value', exact: true}).fill('Wobble');
  await frame.getByRole('button', {name: 'OK', exact: true}).dispatchEvent('click');
  await expect.poll(async () => Buffer.from(await call('saveState')).toString('latin1'), {timeout: 10000})
    .toMatch(/<entry i="0" bipolar="0" v="[^"]*" label="Wobble"/);
  expect(await frame.evaluate(() => Module._surge_wclap_ui_deltas_sent())).toBeGreaterThan(deltas);
  expect(await frame.evaluate(() => Module._surge_wclap_ui_states_sent()), 'no complete state, no reload').toBe(states);
});

test('user patches saved in the editor go to the plug-in user folder, come back with the window, and are presets', async () => {
  let frame = await editor();
  await frame.getByRole('button', {name: 'Save Patch', exact: true}).dispatchEvent('click');
  await frame.getByRole('textbox', {name: 'patch name', exact: true}).fill('Kept');
  await frame.getByRole('textbox', {name: 'patch category', exact: true}).fill('WCLAP Tests');
  await frame.getByRole('button', {name: 'OK', exact: true}).dispatchEvent('click');
  const where = '/Patches/WCLAP Tests/Kept.fxp';
  await expect.poll(async () => (await call('userFiles')).find(file => file.path === where)?.size ?? 0, {timeout: 15000}).toBeGreaterThan(92);
  // The plug-in indexes it as a user preset.
  const presets = await call('presets', {location: '/user' + where});
  expect(presets.locations.map(location => location.location)).toContain('/user/Patches');
  expect(presets.presets).toMatchObject([{name: 'Kept', flags: 2}]);
  // A new window (another editor page) starts with it.
  await page.evaluate(() => wclapHost.reopen());
  frame = await editor();
  expect(await frame.evaluate(path => Module.FS.analyzePath('/user' + path).exists, where)).toBe(true);
  const saved = Buffer.from(Object.values(await call('userFile', {path: where})));
  expect(Buffer.from(await frame.evaluate(path => [...Module.FS.readFile('/user' + path)], where)).equals(saved)).toBe(true);
});

test('closing immediately after Save Patch drains dirty user files before reopening', async () => {
  let frame = await editor();
  await frame.getByRole('button', {name: 'Save Patch', exact: true}).dispatchEvent('click');
  await frame.getByRole('textbox', {name: 'patch name', exact: true}).fill('Immediate');
  await frame.getByRole('textbox', {name: 'patch category', exact: true}).fill('WCLAP Close');
  await frame.getByRole('button', {name: 'OK', exact: true}).dispatchEvent('click');
  const where = '/Patches/WCLAP Close/Immediate.fxp';
  await frame.waitForFunction(path => {
    if (!Module.FS.analyzePath('/user' + path).exists) return false;
    const bytes=Module.FS.readFile('/user'+path);
    return bytes.length>60 && new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength).getUint32(56,false)+60===bytes.length;
  }, where, {polling: 5});
  const expected = await frame.evaluate(path => [...Module.FS.readFile('/user' + path)], where);
  await page.evaluate(() => wclapHost.reopen());
  frame = await editor();
  expect(await frame.evaluate(path => [...Module.FS.readFile('/user' + path)], where)).toEqual(expected);
  expect(Buffer.from(Object.values(await call('userFile', {path: where})))).toEqual(Buffer.from(expected));
});

test('same-timestamp writes and replacement inodes persist through the actual mounted filesystem', async () => {
  let frame = await editor();
  await frame.evaluate(async () => {
    const path='/user/same-tick.bin';
    Module.FS.writeFile(path,new Uint8Array([1]));
    const time=Module.FS.stat(path).mtime;
    await SurgeBrowser.flush();
    Module.FS.writeFile(path,new Uint8Array([2]));Module.FS.utime(path,time,time);
    await SurgeBrowser.flush();
  });
  expect(Buffer.from(Object.values(await call('userFile',{path:'/same-tick.bin'})))).toEqual(Buffer.from([2]));
  await frame.evaluate(async () => {
    const path='/user/same-tick.bin',time=Module.FS.stat(path).mtime;
    Module.FS.unlink(path);Module.FS.writeFile(path,new Uint8Array([3]));Module.FS.utime(path,time,time);
    await SurgeBrowser.flush();
  });
  expect(Buffer.from(Object.values(await call('userFile',{path:'/same-tick.bin'})))).toEqual(Buffer.from([3]));
  await page.evaluate(() => wclapHost.reopen());frame=await editor();
  expect(await frame.evaluate(()=>[...Module.FS.readFile('/user/same-tick.bin')])).toEqual([3]);
});

test('failed user-file saves can be downloaded before explicit discard and reload', async () => {
  let frame=await editor();
  const opened=await frame.evaluate(()=>performance.timeOrigin);
  await frame.evaluate(async()=>{
    await SurgeBrowser.flush();
    const userFiles=wclapHost.userFiles;
    wclapHost.userFiles=request=>request.op==='apply'?Promise.reject(new Error('User-file conflict: recovery.bin changed in another editor')):userFiles(request);
    Module.FS.writeFile('/user/recovery.bin',new Uint8Array([7,8,9]));
    await SurgeBrowser.flush().catch(()=>{});
  });
  await expect.poll(()=>frame.evaluate(()=>SurgeBrowser.storageState)).toBe('error');
  expect(await frame.evaluate(()=>performance.timeOrigin)).toBe(opened);
  await frame.locator('#user-files').click();
  await expect(frame.getByRole('button',{name:'Download this folder',exact:true})).toBeDisabled();
  const downloading=page.waitForEvent('download');
  await frame.getByRole('button',{name:'Download recovery.bin',exact:true}).click();
  const download=await downloading,stream=await download.createReadStream(),chunks=[];
  for await(const chunk of stream)chunks.push(chunk);
  expect(Buffer.concat(chunks)).toEqual(Buffer.from([7,8,9]));
  expect(download.suggestedFilename()).toBe('recovery.bin');
  await expect(frame.getByRole('dialog',{name:'User files',exact:true}).getByRole('status')).toHaveText(/Download started.*Unsaved changes remain/);
  expect(await frame.evaluate(()=>SurgeBrowser.storageState)).toBe('error');
  expect(await frame.evaluate(()=>[...Module.FS.readFile('/user/recovery.bin')])).toEqual([7,8,9]);
  await frame.getByRole('button',{name:'Close user files',exact:true}).click();
  await frame.getByRole('button',{name:'Discard unsaved files and reload',exact:true}).click();
  await expect.poll(()=>frame.evaluate(()=>performance.timeOrigin).catch(()=>opened)).not.toBe(opened);
  frame=await editor();
  expect(await frame.evaluate(()=>Module.FS.analyzePath('/user/recovery.bin').exists)).toBe(false);
  expect((await call('userFiles')).some(file=>file.path==='/recovery.bin')).toBe(false);
});

test('factory skins switch on the worker editor without stopping it', async () => {
  const frame = await editor();
  const openSkins = async () => {
    const skins = frame.getByRole('menuitem', {name: 'Skins', exact: true});
    // Applying a skin rebuilds the controls on the worker. Retry opening the
    // menu until accessibility has published the replacement button.
    await expect(async () => {
      if (!await skins.count())
        await frame.getByRole('button', {name: 'Main Menu', exact: true}).dispatchEvent('click');
      await expect(skins).toBeAttached({timeout: 1000});
    }).toPass({timeout: 10000});
    await skins.dispatchEvent('click');
  };
  for (const name of ['Surge Dark', 'Surge Classic', 'Surge Dark', 'Surge Classic']) {
    const serial = await frame.evaluate(() => SurgeFactory.skinSerial);
    await openSkins();
    await frame.getByRole('menuitem', {name, exact: true}).dispatchEvent('click');
    // Classic is embedded; only the factory skin starts a download.
    await expect.poll(() => frame.evaluate(() => SurgeFactory.skinSerial)).toBe(serial + (name === 'Surge Dark' ? 1 : 0));
    await expect.poll(() => frame.evaluate(() => SurgeFactory.skinRequests.size), {timeout: 60000}).toBe(0);
    await expect(frame.locator('#file-status')).toHaveText('');
    await expect(frame.locator('#wclap-status')).toBeHidden();
    await expect(frame.getByRole('menu')).toHaveCount(0);
    await expect(async () => {
      await openSkins();
      await expect(frame.getByRole('menuitemcheckbox', {name: name + ' (Checked)', exact: true})).toBeChecked({timeout: 1000});
    }).toPass({timeout: 10000});
    await frame.locator('body').press('Escape');
    await expect(frame.getByRole('menu')).toHaveCount(0);
    expect(await frame.evaluate(() => SurgeWclapPage.call('surge_browser_ui_thread_is_worker', 'number'))).toBe(1);
  }
});

test('losing the WebGPU device shows a retry message and leaves audio running', async () => {
  const frame = await editor();
  await frame.evaluate(() => VectorGPU.device.destroy());
  await expect(frame.locator('#wclap-status')).toBeVisible();
  await expect(frame.locator('#wclap-message')).toContainText('WebGPU');
  await call('note', {key:60, velocity:.8, on:true});
  try {
    await expect.poll(async () => (await call('stats')).peak, {timeout:10000}).toBeGreaterThan(.001);
  } finally {
    await call('note', {key:60, on:false});
  }
});
