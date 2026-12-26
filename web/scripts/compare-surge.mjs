// SPDX-License-Identifier: GPL-3.0-or-later
// Instantiate both instruments in one host. Use the same source patch and
// deterministic host entropy, without relying on cross-compiler tolerances.
import {readFileSync} from 'node:fs';
import path from 'node:path';
import assert from 'node:assert/strict';
import {WclapModule} from '../wclap/host/clap-host.mjs';
import {nodeFiles} from '../wclap/host/wasi.mjs';
import {modulePath, PLUGIN_ID, renderFixture, root} from '../tests/helpers/wclap.js';

if (!process.argv[2]) throw Error('Pass the original Surge module.wasm path');
const upstream = path.resolve(process.argv[2]);
const load = async file => WclapModule.load({
  module: await WebAssembly.compile(readFileSync(file)),
  files: await nodeFiles(path.dirname(file)), seed: 1592614637,
});
const surge = await load(upstream);
const vector = await load(modulePath);
const originalId = 'org.surge-synth-team.surge-xt';
assert.equal(surge.descriptors()[0].id, originalId);
assert.equal(vector.descriptors()[0].id, PLUGIN_ID);
assert.notEqual(originalId, PLUGIN_ID);
for (const rate of [44100, 48000]) {
  for (const name of ['FM2', 'Saw', 'Modern', 'Sine', 'Wavetable']) {
    const patch = readFileSync(path.join(root, 'resources/data/patches_factory/Templates', 'Init ' + name + '.fxp')).subarray(60);
    const a = surge.createPlugin(originalId);
    const b = vector.createPlugin(PLUGIN_ID);
    try {
      for (const plugin of [a, b]) {
        plugin.activate(rate, 1, 4096);
        assert.ok(plugin.loadState(patch), name);
      }
      const reference = renderFixture(a, {rate});
      const current = renderFixture(b, {rate});
      for (const channel of ['left', 'right']) {
        const expected = reference[channel];
        const actual = current[channel];
        assert.ok(expected.some(v => v !== 0) && expected.every(Number.isFinite), name);
        const mismatch = expected.findIndex((sample, i) => !Object.is(sample, actual[i]));
        assert.equal(mismatch, -1, name + ' at ' + rate + ' Hz, ' + channel + ', first mismatch at sample ' + mismatch);
      }
      console.log(name, rate, 'identical');
    } finally {
      a.destroy();
      b.destroy();
    }
  }
}
