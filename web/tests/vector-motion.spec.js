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
        for (let i = 0; i < vertices.length; i += 10)
          if (vertices[i+9] === 10) clock.x = vertices[i];
      },
    };
    window.clock = {
      pending: () => callbacks.size,
      tick(t) {
        now = t;
        const queue = Array.from(callbacks.values());
        callbacks.clear();
        for (const cb of queue) cb(t);
      },
      live(t, phase, id = 1) {
        now = t;
        const buffer = new ArrayBuffer(id ? 412 : 316);
        const d = new DataView(buffer);
        d.setUint32(4, id ? 1 : 0, true);
        if (id) {
          d.setUint32(320, id, true);
          d.setFloat32(368, phase, true);
          d.setFloat32(400, phase, true);
          d.setFloat32(20, .2, true);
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
