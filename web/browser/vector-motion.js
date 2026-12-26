// SPDX-License-Identifier: AGPL-3.0-only
// Draw only the live layer here. JUCE owns layout, hit testing and all static
// plots. Read the newest DSP frame before its buffer transfers to the worker.
globalThis.VectorMotion = (() => {
  const gold = '#ffc900', mint = '#58efd5', white = '#fff8d7';
  const layer = document.createElement('canvas');
  layer.id = 'vector-motion';
  layer.style.pointerEvents = 'none';
  layer.setAttribute('aria-hidden', 'true');
  const ctx = layer.getContext('2d');
  const clamp = x => Math.max(0, Math.min(1, x));
  // One packet of visual latency lets a 120/144/240 Hz display draw real
  // intermediate values without changing audio processing or the wire rate.
  const interval = 1000 / 60;
  // Follow slower delivery under load. Limit buffering and avoid jumping
  // backwards when the host sends several snapshots at once.
  let delay = interval;
  const sample = () => ({time: 0, phase: 0, stage: 0, envelopePhase: 0, cutoff: [0, 0], morph: [0, 0, 0]});
  const history = Array.from({length: 4}, sample), voice = sample();
  let cursor = 0, size = 0, started = 0, lastId, cycle = 0;
  let view, pending = null, audible = false, lastPacket = -Infinity;
  // A short stereo ring keeps the scope window continuous across packets.
  const pcm = new Float32Array(16384);
  let written = 0, audioTime = 0, rate = 48000, silentSamples = 0;
  const clear = () => ctx.clearRect(0, 0, 1440, 924);
  function request() {
    if (pending === null && !document.hidden) pending = requestAnimationFrame(draw);
  }
  function stop() {
    if (pending !== null) cancelAnimationFrame(pending);
    pending = null;
    size = written = silentSamples = 0;
    audible = false;
    lastId = undefined;
    clear();
  }
  function configure(next) {
    if (!next.visible || view?.page !== next.page || view?.scene !== next.scene ||
        view?.lfo !== next.lfo || view?.envelope !== next.envelope) stop();
    view = next;
    if (!view.visible) return;
    if (view.page === 0) {
      // Cache the expensive filter response geometry. Only its translation
      // changes with each voice sample.
      for (const curve of view.curves.slice(0, 2)) {
        const p = curve.points;
        if (!p.length) continue;
        const line = new Path2D();
        line.moveTo(600, p[1]);
        for (let j = 0; j < p.length; j += 2) line.lineTo(p[j], p[j + 1]);
        line.lineTo(1938, p[p.length - 1]);
        curve.line = line;
        curve.area = new Path2D(line);
        curve.area.lineTo(1938, 282);
        curve.area.lineTo(600, 282);
      }
    }
    clear();
    request();
  }
  function interpolate(now) {
    const target = now - delay;
    let b = history[cursor], a = b;
    for (let i = 1; i < size && a.time > target; i++) {
      b = a;
      a = history[(cursor - i + history.length) % history.length];
    }
    const w = a.time < b.time ? clamp((target - a.time) / (b.time - a.time)) : 1;
    // Phase is unwrapped on input, including the third-to-first cycle seam.
    voice.phase = (a.phase + (b.phase - a.phase) * w) % 3;
    voice.stage = b.stage;
    voice.envelopePhase = a.stage === b.stage ?
      a.envelopePhase + (b.envelopePhase - a.envelopePhase) * w : b.envelopePhase;
    for (let i = 0; i < 2; i++) voice.cutoff[i] = a.cutoff[i] + (b.cutoff[i] - a.cutoff[i]) * w;
    for (let i = 0; i < 3; i++) voice.morph[i] = a.morph[i] + (b.morph[i] - a.morph[i]) * w;
  }
  function receive(type, buffer) {
    if (type === 67 && buffer.byteLength >= 20) {
      const hz = new DataView(buffer).getFloat64(4, true);
      if (hz > 0 && Number.isFinite(hz) && rate !== hz) { rate = hz; written = 0; }
      return;
    }
    if (!view?.visible || document.hidden || view.page > 2) return;
    if (view.page === 1) {
      if (type !== 66 || buffer.byteLength < 12 || (buffer.byteLength - 4) % 8) return;
      const block = new Float32Array(buffer, 4);
      // Hosts may continue streaming silence. Drain the last visible window,
      // then let the compositor sleep until the next non-silent sample.
      let end = block.length;
      while (end && Math.abs(block[end - 1]) < 1e-7) end--;
      silentSamples = end ? block.length - end : silentSamples + block.length;
      if (!end && (!written || silentSamples >= 4096)) {
        if (written) stop();
        return;
      }
      const now = performance.now();
      if (now - audioTime > 100) written = 0;
      const length = Math.min(block.length, pcm.length);
      const offset = written % pcm.length, split = Math.min(length, pcm.length - offset);
      pcm.set(block.subarray(block.length - length, block.length - length + split), offset);
      if (split < length) pcm.set(block.subarray(block.length - length + split));
      written += length;
      lastPacket = audioTime = now;
      request();
      return;
    }
    // VectorLiveState.h: 4-byte protocol header, Frame, then count Voice records.
    const base = 4 + 312, stride = 96;
    if (type !== 72 || buffer.byteLength < base) return;
    const data = new DataView(buffer);
    const count = data.getUint32(4, true);
    if (count > 64 || buffer.byteLength !== base + count * stride) return;
    const f = n => data.getFloat32(n, true);
    const now = performance.now();
    if (view.page === 2) {
      const playing = Math.max(f(20), f(24)) > 0.0001;
      if (!playing || !view.fx.length) {
        if (audible) stop();
        return;
      }
      audible = true;
      lastPacket = now;
      request();
      return;
    }
    let best = -1;
    for (let i = 0; i < count; i++) {
      const p = base + i * stride;
      if (data.getUint8(p + 2) !== view.scene) continue;
      // Prefer a held note to a more recent release tail.
      if (best < 0 || data.getUint8(p + 3) > data.getUint8(best + 3) ||
          (data.getUint8(p + 3) === data.getUint8(best + 3) &&
           data.getUint32(p + 4, true) > data.getUint32(best + 4, true))) best = p;
    }
    if (best < 0) {
      if (size) stop();
      return;
    }
    const id = data.getUint32(best + 4, true);
    const eg = best + (view.envelope ? 40 : 28);
    const phase = clamp(f(view.lfo < 6 ? best + 52 + view.lfo * 4 : 28 + 48 * view.scene + (view.lfo - 6) * 4));
    if (lastId !== id) {
      lastId = id;
      started = now;
      delay = interval;
      cycle = size = 0;
    } else if (now - lastPacket > 100) {
      size = 0;
    } else if (history[cursor].phase - cycle - phase > .5) cycle++;
    if (size) {
      const gap = Math.min(40, now - lastPacket);
      delay = Math.max(interval, delay + (gap - delay) * .12);
    }
    cursor = (cursor + 1) % history.length;
    size = Math.min(size + 1, history.length);
    const next = history[cursor];
    next.time = lastPacket = now;
    next.phase = cycle + phase;
    next.stage = data.getInt32(eg, true);
    next.envelopePhase = clamp(f(eg + 8));
    for (let i = 0; i < 2; i++) next.cutoff[i] = f(best + 76 + 4 * i);
    for (let i = 0; i < 3; i++) next.morph[i] = f(best + 84 + 4 * i);
    request();
  }
  function dot(x, y, colour, radius = 4) {
    ctx.fillStyle = colour;
    ctx.beginPath();
    ctx.arc(x, y, radius, 0, Math.PI * 2);
    ctx.fill();
  }
  function head(x, y, top, height, colour) {
    const gradient = ctx.createLinearGradient(x - 46, 0, x, 0);
    gradient.addColorStop(0, colour + '00');
    gradient.addColorStop(1, colour + '45');
    ctx.fillStyle = gradient;
    ctx.fillRect(x - 46, top, 46, height);
    ctx.fillStyle = colour;
    ctx.fillRect(x - .8, top, 1.6, height);
    dot(x, y, colour + '42', 10);
    dot(x, y, colour, 5);
    dot(x, y, white, 2.7);
  }
  function at(points, x) {
    let lo = 0, hi = points.length / 2 - 1;
    while (hi - lo > 1) {
      const mid = (lo + hi) >> 1;
      if (points[mid * 2] < x) lo = mid;
      else hi = mid;
    }
    const a = lo * 2, b = hi * 2;
    return points[a + 1] + (points[b + 1] - points[a + 1]) *
      clamp((x - points[a]) / (points[b] - points[a] || 1));
  }
  function clip(x, y, w, h) {
    ctx.save();
    ctx.beginPath();
    ctx.rect(x, y, w, h);
    ctx.clip();
  }
  function dial(x, y, value) {
    const angle = 4.9 * clamp(value) - 2.45;
    x += 16 * Math.sin(angle);
    y -= 16 * Math.cos(angle);
    dot(x, y, '#101010', 5);
    dot(x, y, mint, 3.5);
    dot(x, y, white, 1.6);
  }
  function table(t, index) {
    const x = 95 + 303 * index, pos = clamp(voice.morph[index]);
    if (!Number.isFinite(pos)) return;
    dial(x + 36, 342, pos);
    const frame = pos * (t.count - 1), row = Math.floor(frame);
    const a = row * t.steps, b = Math.min(row + 1, t.count - 1) * t.steps;
    if (t.mode === 1 || t.mode === 2 || t.mode === 6 || t.mode === 7) {
      clip(x, 138, 300, t.mode === 7 ? 60 : 127);
      ctx.translate(x, 116);
      ctx.beginPath();
      for (let k = 0; k < t.steps; k++) {
        const sample = t.samples[a + k] + (frame - row) * (t.samples[b + k] - t.samples[a + k]);
        const u = k / (t.steps - 1);
        if (t.mode === 1) ctx.lineTo(6 + 206 * u + 75 * pos, 121 - 74 * pos - sample * 23);
        else if (t.mode === 2) ctx.lineTo(6 + 284 * u, 125 - 80 * pos - sample * 20);
        else ctx.lineTo(6 + 284 * u, t.mode === 7 ? 52 - sample * 26 : 86 - sample * 53);
      }
      ctx.strokeStyle = gold + '42'; ctx.lineWidth = 7; ctx.stroke();
      ctx.strokeStyle = gold; ctx.lineWidth = 2.4; ctx.stroke();
      ctx.restore();
    }
    ctx.fillStyle = '#0c0c0d';
    ctx.fillRect(x, 116, 165, 21);
    ctx.fillStyle = gold;
    ctx.font = '12px sans-serif';
    ctx.textAlign = 'center';
    ctx.fillText('Frame ' + (1 + Math.round(pos * (t.total - 1))) + ' / ' + t.total, x + 83, 131);
    dot(x + 5 + 287 * pos, 262, white, 3);
  }
  function filter(curve, i) {
    const p = curve.points;
    if (p.length < 4 || !Number.isFinite(voice.cutoff[i])) return;
    const colour = i ? mint : gold;
    const shift = (voice.cutoff[i] - curve.cutoff) * 338 * Math.log10(2) / 36;
    const x = 1100 + 338 * clamp((Math.log10(22) + voice.cutoff[i] * Math.log10(2) / 12) / 3);
    clip(1100, 123, 338, 159);
    ctx.save();
    ctx.translate(shift, 0);
    ctx.strokeStyle = colour; ctx.lineWidth = 2.5; ctx.stroke(curve.line);
    ctx.fillStyle = colour + '29'; ctx.fill(curve.area);
    ctx.restore();
    head(x, at(p, x - shift), 124, 157, colour);
    ctx.restore();
    if (view.filter === i) dial(1132, 342, (voice.cutoff[i] + 60) / 130);
  }
  function modulation(now) {
    const age = Math.max(0, now - started - delay) / 1000;
    for (let i = 0; i < 2; i++) {
      const p = view.curves[i + 2]?.points;
      if (!p?.length) continue;
      const start = p[0], end = p[p.length - 2];
      let x;
      if (view.timeline) {
        if (age > 2) return;
        x = start + (end - start) * age / 2;
      } else if (i) {
        x = start + (end - start) * voice.phase / 3;
      } else {
        // Match the gate and release segments used by Panel::updateCurves.
        // During decay Surge's phase is a level, not elapsed time.
        const gate = view.attack + view.decay + .35;
        const t = voice.stage >= 3 ? gate + (1 - voice.envelopePhase) * view.release :
          voice.stage === 0 ? voice.envelopePhase * view.attack : Math.min(gate, age);
        x = start + (end - start) * t / (gate + view.release);
      }
      const top = view.timeline ? (i ? 576 : 518) : 518, height = view.timeline ? 58 : 151;
      clip(start - 2, top, end - start + 4, height);
      head(x, at(p, x), top, height, i ? mint : gold);
      ctx.restore();
    }
  }
  function mix(now) {
    // Scroll through captured stereo frames, never blend unrelated waveforms.
    const lag = Math.round(Math.max(0, audioTime + interval - now) * rate / 1000);
    const end = Math.max(Math.min(written / 2, 2048), written / 2 - lag);
    const count = Math.min(end, 2048);
    clip(736, 705, 680, 86);
    ctx.fillStyle = '#101011';
    ctx.fillRect(736, 705, 680, 86);
    ctx.font = '12px sans-serif'; ctx.textAlign = 'left'; ctx.fillStyle = mint;
    ctx.fillText('Stereo output', 743, 721);
    for (let ch = 0; ch < 2; ch++) {
      ctx.beginPath();
      for (let i = 0; i < count; i++) {
        const index = (2 * (end - count + i) + ch) % pcm.length;
        ctx.lineTo(736 + 680 * i / count, 757 - 32 * Math.tanh(6 * pcm[index]));
      }
      ctx.lineWidth = 1.4; ctx.strokeStyle = ch ? mint : gold; ctx.stroke();
    }
    ctx.restore();
  }
  function draw(now) {
    pending = null;
    const canvas = globalThis.SurgeHost?.mainCanvas;
    if (!canvas || !view?.visible || document.hidden) return;
    if (!layer.isConnected) canvas.after(layer);
    for (const prop of ['width', 'height', 'left', 'top'])
      if (layer.style[prop] !== canvas.style[prop]) layer.style[prop] = canvas.style[prop];
    if (layer.width !== canvas.width || layer.height !== canvas.height) {
      layer.width = canvas.width; layer.height = canvas.height;
      ctx.setTransform(layer.width / 1440, 0, 0, layer.height / 924, 0, 0);
    }
    if (!size && !written && !audible) return;
    // The host can suspend the DSP without sending a final silent packet.
    if (now - lastPacket > 400) return stop();
    if (view.page === 0 && size) {
      interpolate(now);
      view.tables.forEach((t, i) => {
        ctx.clearRect(94 + i * 303, 115, 302, 153);
        ctx.clearRect(108 + i * 303, 319, 46, 46);
        table(t, i);
      });
      ctx.clearRect(1099, 122, 340, 161);
      ctx.clearRect(1109, 319, 46, 46);
      for (let i = 0; i < 2; i++) filter(view.curves[i], i);
      ctx.clearRect(186, 517, 912, 153);
      modulation(now);
    } else if (view.page === 1 && written) mix(now);
    else if (view.page === 2 && audible) {
      view.fx.forEach(({lines, seconds}, slot) => {
        const y = 54 + slot * 120;
        ctx.clearRect(408, y - 1, 220, 105);
        clip(409, y, 218, 103);
        ctx.translate(409, y); ctx.scale(1.06, 1.52);
        const x = 5 + 196 * ((now / 1000 % seconds) / seconds);
        head(x, at(lines[0], x), 0, 68, gold);
        for (const p of lines.slice(1)) dot(x, at(p, x), mint, 2.6);
        ctx.restore();
      });
    }
    request();
  }
  document.addEventListener('visibilitychange', () => { if (document.hidden) stop(); });
  window.addEventListener('pagehide', stop);
  return {configure, receive};
})();
