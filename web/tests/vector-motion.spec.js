// SPDX-License-Identifier: AGPL-3.0-only
import {test, expect} from '@playwright/test';
import path from 'node:path';
import {root} from './helpers/wclap.js';

// Inspect the GPU instance stream with independent, deterministic display and
// packet clocks. Count distinct drawn positions, not just callback invocations.
test.beforeEach(async ({page}) => {
  await page.setContent('<canvas width="1440" height="924"></canvas>');
  await page.evaluate(() => {
    const callbacks = new Map();
    let serial = 0, now = 0;
    Object.defineProperty(performance, 'now', {value: () => now});
    window.requestAnimationFrame = cb => { callbacks.set(++serial, cb); return serial; };
    window.cancelAnimationFrame = key => callbacks.delete(key);
    window.SurgeHost = {mainCanvas: document.querySelector('canvas')};
    // Stub only the device boundary. The host suite reads real GPU pixels.
    window.GPUBufferUsage = {VERTEX: 1};
    window.VectorGPU = {
      surface: () => ({getCurrentTexture: () => ({createView() {}})}),
      pipeline: async () => ({}),
      device: {
        createCommandEncoder: () => ({finish() {}}),
        queue: {submit() {}, onSubmittedWorkDone: () => ({then(done) { done(); }})},
      },
      pass: () => ({setPipeline() {}, setVertexBuffer() {}, draw() {}, end() {}}),
      upload(buffers, name, usage, data, offset, length) {
        const vertices = new Float32Array(data,offset,length/4);
        const colors = new Uint32Array(data,offset,length/4);
        clock.drawn = [];
        clock.heads = [];
        for (let i = 0; i < vertices.length; i += 10) {
          const [x, y, x2, y2] = vertices.slice(i, i+4), radius = vertices[i+9];
          clock.drawn.push({x, y, x2, y2, radius, alpha: colors[i+8] >>> 24, rgb: colors[i+8] & 0xffffff});
          if (radius === 10) clock.heads.push(clock.x = x);
        }
      },
    };
    window.clock = {
      pending: () => callbacks.size,
      tick(t) {
        now = t;
        clock.drawn = [];
        clock.heads = [];
        const queue = Array.from(callbacks.values());
        callbacks.clear();
        for (const cb of queue) cb(t);
      },
      live(t, phase, id = 1, {stage = 0, cutoff = 0, morph = 0} = {}) {
        now = t;
        const buffer = new ArrayBuffer(id ? 412 : 316);
        const d = new DataView(buffer);
        d.setUint32(4, id ? 1 : 0, true);
        if (id) {
          d.setUint32(320, id, true);
          d.setFloat32(368, phase, true);
          d.setFloat32(20, .2, true);
          d.setInt32(344, stage, true);
          for (let i = 0; i < 2; i++) d.setFloat32(392 + 4*i, cutoff, true);
          for (let i = 0; i < 3; i++) d.setFloat32(400 + 4*i, morph, true);
        }
        VectorMotion.receive(72, buffer);
        structuredClone(buffer, {transfer: [buffer]});
      },
    };
  });
  await page.addScriptTag({path: path.join(root, 'web/browser/vector-motion.js')});
  await page.evaluate(async () => {
    await VectorMotion.init();
    const empty = {points: []};
    window.osc = {visible: true, page: 0, scene: 0, envelope: 0, lfo: 0,
      curves: [empty, empty, empty, {points: [661, 550, 1093, 550]}], tables: []};
    VectorMotion.configure(osc);
    clock.tick(0);
  });
});

for (const hz of [60, 90, 120, 144, 165, 240]) {
  test('60 Hz packets produce distinct positions at ' + hz + ' Hz', async ({page}) => {
    const result = await page.evaluate(hz => {
      let packet = 0, error = 0, queued = 0;
      const positions = new Set();
      for (let i = 0; i <= hz; i++) {
        const t = i * 1000 / hz;
        while (packet * 1000 / 60 <= t + 1e-6) {
          clock.live(packet * 1000 / 60, packet / 100);
          packet++;
        }
        queued = Math.max(queued, clock.pending());
        clock.tick(t);
        if (t > 20) {
          positions.add(clock.x);
          error = Math.max(error, Math.abs(clock.x - (661 + 144 * (t * .06 - 1) / 100)));
        }
      }
      return {count: positions.size, error, queued};
    }, hz);
    expect(result.queued).toBe(1);
    expect(result.count).toBe(hz - Math.floor(hz * .02));
    expect(result.error).toBeLessThan(.001);
  });
}

test('a host theme colors the live layer, and the next frame shows it', async ({page}) => {
  const rgb = await page.evaluate(() => {
    const seen = () => [...new Set(clock.drawn.map(item => item.rgb))];
    clock.live(0, .2);
    clock.tick(20);
    const before = seen();
    VectorMotion.theme({accent: '#0969da', mod: '#1b7c83', ink: '#1f2328', base: '#f6f8fa', panel: '#eff2f5'});
    clock.tick(21);
    return {before, after: seen()};
  });
  // Words are ABGR.
  const themed = [0xda6909, 0x837c1b, 0x28231f, 0xfaf8f6, 0xf5f2ef];
  expect(rgb.after.length).toBeGreaterThan(0);
  for (const color of rgb.after) expect(themed).toContain(color);
  for (const color of rgb.before) expect(themed).not.toContain(color);
});

test('phase wraps forward, voice changes snap and idle playback stops', async ({page}) => {
  const results = await page.evaluate(() => {
    clock.live(0, .95);
    clock.live(1000 / 60, .05);
    clock.tick(25);
    const wrapped = clock.x;
    clock.live(30, .25, 2);
    clock.tick(31);
    const changed = clock.x;
    clock.live(32, 0, 0);
    const silent = clock.pending();
    clock.live(40, .5);
    clock.tick(450);
    const stale = clock.pending();
    clock.live(460, .5);
    VectorMotion.configure({...osc, visible: false});
    return {wrapped, changed, silent, stale, hidden: clock.pending()};
  });
  expect(results.wrapped).toBeCloseTo(805, 3);
  expect(results.changed).toBeCloseTo(697, 3);
  expect([results.silent, results.stale, results.hidden]).toEqual([0, 0, 0]);
});

test('FX and scope draw between packets and stop when silent', async ({page}) => {
  const result = await page.evaluate(() => {
    VectorMotion.configure({...osc, page: 2, fx: [{lines: [[5, 34, 201, 34]], seconds: 2}]});
    clock.live(0, .5);
    clock.tick(0);
    const start = clock.x;
    clock.tick(1000 / 144);
    const moved = clock.x > start;
    clock.live(10, 0, 0);
    const idle = clock.pending();
    VectorMotion.configure({...osc, page: 1});
    const block = new Float32Array(2049);
    block.fill(.15, 1);
    VectorMotion.receive(66, block.buffer);
    structuredClone(block.buffer, {transfer: [block.buffer]});
    clock.tick(12);
    const active = clock.pending();
    VectorMotion.receive(66, new ArrayBuffer(4 + 4096 * 4));
    return {moved, idle, active, stopped: clock.pending()};
  });
  expect(result).toEqual({moved: true, idle: 0, active: 1, stopped: 0});
});

test('a busy GPU drops stale frames and resumes at the newest phase', async ({page}) => {
  const result = await page.evaluate(() => {
    const done = [];
    VectorGPU.device.queue.onSubmittedWorkDone = () => ({then(cb) { done.push(cb); }});
    for (let i = 0; i < 10; ++i) {
      clock.live(i * 20, i / 20);
      clock.tick(i * 20);
    }
    const blocked = {count:done.length, x:clock.x};
    done.shift()();
    clock.tick(200);
    return {blocked, count:done.length, x:clock.x};
  });
  expect(result.blocked.count).toBe(2);
  expect(result.count).toBe(2);
  expect(result.x).toBeGreaterThan(result.blocked.x + 50);
});

// Draw the frame shown a moment after a run of packets.
const play = (page, view, packets, extra) => page.evaluate(({view, packets, extra}) => {
  VectorMotion.configure({...osc, ...view});
  for (let i = 0; i < packets.length; i++) {
    clock.live(i * 1000 / 60, packets[i], 1, extra);
    clock.tick(i * 1000 / 60);
  }
  clock.tick((packets.length - 1) * 1000 / 60 + 20);
  return {x: clock.x, heads: clock.heads, drawn: clock.drawn};
}, {view, packets, extra});
const ramp = (from, to, step) => Array.from({length: Math.round((to - from) / step) + 1},
  (_, i) => (from + i * step) % 1);
const empty = {points: []};
const lfo = extra => ({curves: [empty, empty, empty, {points: [661, 550, 1093, 550], ...extra}]});
const wavetable = {visible: true, mode: 0, count: 3, total: 256, steps: 3, position: .5,
  samples: [0, .5, 1, 0, -.5, -1, 1, 0, 1]};
// Everything but the playhead: traces, dial markers and dots.
const traces = ({drawn}) => drawn.filter(d => d.y < 510);

test('an unmodulated wavetable and filter add nothing to the static plots', async ({page}) => {
  const curve = {points: [1100, 150, 1300, 150, 1438, 280], cutoff: 12, base: 12, dial: .5};
  const view = {filter: 0, tables: [wavetable], curves: [curve, empty, empty, lfo().curves[3]]};
  const still = await play(page, view, [.1, .11, .12], {morph: .5, cutoff: 12});
  expect(still.heads).toHaveLength(1);
  expect(traces(still)).toEqual([]);
  const moved = traces(await play(page, view, [.1, .11, .12], {morph: .6, cutoff: 24}));
  expect(moved.filter(d => d.x >= 1096).length).toBeGreaterThan(3);
  expect(moved.filter(d => d.x < 640).length).toBeGreaterThan(3);
  expect(Math.max(...moved.map(d => d.alpha))).toBe(255);
});

test('live traces fade in from the static plot instead of popping on', async ({page}) => {
  const alpha = async morph => Math.max(0, ...traces(await play(page, {tables: [wavetable]},
    [.1, .11, .12], {morph})).map(d => d.alpha));
  const near = await alpha(.501), far = await alpha(.6);
  expect(near).toBeGreaterThan(0);
  expect(near).toBeLessThan(120);
  expect(far).toBe(255);
});

test('the filter trace slides the full response, past both plot edges', async ({page}) => {
  // The response is published around mid-plot, so its slope is there to show
  // even when the filter's own cutoff sits at the right edge.
  const curve = {points: [1100, 150, 1269, 158, 1350, 280, 1438, 280], cutoff: 6, base: 66, dial: 1};
  const {drawn} = await play(page, {filter: 0, curves: [curve, empty, empty, lfo().curves[3]]},
    [.1, .11, .12], {cutoff: 30});
  const lines = drawn.filter(d => d.x >= 1090 && d.y < 300 && Math.abs(d.radius - .7) < .01);
  expect(Math.min(...lines.map(d => d.x))).toBeLessThanOrEqual(1100);
  expect(Math.max(...lines.map(d => d.x2))).toBeGreaterThanOrEqual(1438);
  expect(Math.max(...lines.map(d => d.y2))).toBe(280);
});

test('the LFO playhead starts at the start phase and leaves the fade-in once', async ({page}) => {
  // One cycle is 144 design units.
  const quarter = await play(page, lfo({phase: .25}), [.25, .25, .25]);
  expect(quarter.x).toBeCloseTo(661, 3);
  const early = await play(page, lfo({shaped: true}), ramp(0, 1.5, .05));
  expect(early.x).toBeGreaterThan(661 + 144 * 1.4);
  expect(early.x).toBeLessThan(661 + 144 * 1.51);
  await page.evaluate(() => clock.live(5000, 0, 0));
  const settled = await play(page, lfo({shaped: true}), ramp(0, 4.5, .05));
  expect(settled.x).toBeGreaterThan(661 + 144 * 2.4);
  await page.evaluate(() => clock.live(9000, 0, 0));
  const looped = await play(page, lfo(), ramp(0, 4.5, .05));
  expect(looped.x).toBeLessThan(661 + 144 * 1.51);
});

test('a held note keeps the timeline envelope at its release marker', async ({page}) => {
  const points = [361, 520, 1093, 520];
  const heads = await page.evaluate(points => {
    const none = {points: []};
    VectorMotion.configure({...osc, timeline: true, curves: [none, none, {points}, none]});
    const at = (from, to, stage) => {
      for (let t = from; t <= to; t += 50) { clock.live(t, 0, 1, {stage}); clock.tick(t); }
      return clock.heads.slice();
    };
    return [at(0, 3000, 2), at(3050, 3250, 3), at(3300, 4500, 3)];
  }, points);
  const x = t => 361 + 732 * t / 2;
  expect(heads[0]).toHaveLength(1);
  expect(heads[0][0]).toBeCloseTo(x(1.4), 3);
  expect(heads[1][0]).toBeGreaterThan(x(1.55));
  expect(heads[1][0]).toBeLessThan(x(1.7));
  // The release has left the two-second window.
  expect(heads[2]).toEqual([]);
});

test('the stereo scope holds a steady tone still and fits its level', async ({page}) => {
  const frames = await page.evaluate(() => {
    VectorMotion.configure({...osc, page: 1});
    let n = 0;
    const result = [];
    for (let i = 0; i < 12; i++) {
      const block = new Float32Array(1 + 2 * 512);
      for (let k = 0; k < 512; k++, n++)
        block[1 + 2*k] = block[2 + 2*k] = .1 * Math.sin(2 * Math.PI * n / 137);
      const t = i * 512 / 48;
      clock.tick(t);
      VectorMotion.receive(66, block.buffer);
      clock.tick(t + 3);
      if (i > 8) result.push(clock.drawn.filter(d => Math.abs(d.radius - .7) < .01).map(d => d.y));
    }
    return result;
  });
  for (const y of frames.slice(1))
    expect(Math.max(...y.map((v, i) => Math.abs(v - frames[0][i])))).toBeLessThan(3.5);
  expect(Math.min(...frames[0])).toBeLessThan(730);
});
