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
  let view, voice, pending = 0, timeout, audible = false, audio, lastId, cycle = 0;
  let started = 0, lastPhase = 0;
  const clear = () => ctx.clearRect(0, 0, 1440, 924);
  function request() {
    if (!pending && !document.hidden) pending = requestAnimationFrame(draw);
  }
  function configure(next) {
    if (view?.scene !== next.scene || view?.lfo !== next.lfo || !next.visible)
      lastId = voice = undefined;
    if (view?.page !== next.page || !next.visible) audio = undefined;
    view = next;
    clear();
    if (view.visible) request();
  }
  function receive(type, buffer) {
    if (!view?.visible || document.hidden || view.page > 2) return;
    if (type === 66 && view.page === 1 && buffer.byteLength >= 20 && (buffer.byteLength - 4) % 8 === 0) {
      audio = new Float32Array(buffer, 4).slice(-4096);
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
    audible = Math.max(f(20), f(24)) > 0.0001;
    let best = -1;
    for (let i = 0; i < count; i++) {
      const p = base + i * stride;
      if (data.getUint8(p + 2) !== view.scene) continue;
      // Prefer a held note to a more recent release tail.
      if (best < 0 || data.getUint8(p + 3) > data.getUint8(best + 3) ||
          (data.getUint8(p + 3) === data.getUint8(best + 3) &&
           data.getUint32(p + 4, true) > data.getUint32(best + 4, true))) best = p;
    }
    if (best < 0 && !voice && !audible && !audio) {
      if (view.page === 2) clear();
      return;
    }
    if (best < 0) {
      voice = lastId = undefined;
    } else {
      const id = data.getUint32(best + 4, true);
      const eg = best + (view.envelope ? 40 : 28);
      const phase = clamp(f(view.lfo < 6 ? best + 52 + view.lfo * 4 : 28 + 48 * view.scene + (view.lfo - 6) * 4));
      if (lastId !== id) {
        lastId = id;
        started = performance.now();
        cycle = 0;
      } else if (lastPhase - phase > .5) cycle = (cycle + 1) % 3;
      lastPhase = phase;
      voice = {phase, stage: data.getInt32(eg, true), envelopePhase: clamp(f(eg + 8)),
        cutoff: [f(best + 76), f(best + 80)], morph: [f(best + 84), f(best + 88), f(best + 92)]};
    }
    request();
    // A sleeping instrument or closing host may send no further frames.
    clearTimeout(timeout);
    timeout = setTimeout(() => { voice = lastId = audio = undefined; audible = false; clear(); }, 400);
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
    ctx.beginPath();
    ctx.moveTo(1100, p[1]);
    for (let j = 0; j < p.length; j += 2) ctx.lineTo(p[j] + shift, p[j + 1]);
    ctx.lineTo(1438, p[p.length - 1]);
    ctx.strokeStyle = colour; ctx.lineWidth = 2.5; ctx.stroke();
    ctx.lineTo(1438, 282); ctx.lineTo(1100, 282);
    ctx.fillStyle = colour + '29'; ctx.fill();
    head(x, at(p, x - shift), 124, 157, colour);
    ctx.restore();
    if (view.filter === i) dial(1132, 342, (voice.cutoff[i] + 60) / 130);
  }
  function modulation(now) {
    const age = (now - started) / 1000;
    for (let i = 0; i < 2; i++) {
      const p = view.curves[i + 2]?.points;
      if (!p?.length) continue;
      const start = p[0], end = p[p.length - 2];
      let x;
      if (view.timeline) {
        if (age > 2) return;
        x = start + (end - start) * age / 2;
      } else if (i) {
        x = start + (end - start) * (cycle + voice.phase) / 3;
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
  function mix() {
    if (!audio) return;
    clip(736, 705, 680, 86);
    ctx.fillStyle = '#101011';
    ctx.fillRect(736, 705, 680, 86);
    ctx.font = '12px sans-serif'; ctx.textAlign = 'left'; ctx.fillStyle = mint;
    ctx.fillText('Stereo output', 743, 721);
    for (let ch = 0; ch < 2; ch++) {
      ctx.beginPath();
      for (let i = 0; i < audio.length; i += 2)
        ctx.lineTo(736 + 680 * i / audio.length, 757 - 32 * Math.tanh(6 * audio[i + ch]));
      ctx.lineWidth = 1.4; ctx.strokeStyle = ch ? mint : gold; ctx.stroke();
    }
    ctx.restore();
  }
  function draw(now) {
    pending = 0;
    const canvas = globalThis.SurgeHost?.mainCanvas;
    if (!canvas || !view?.visible || document.hidden) return;
    if (!layer.isConnected) canvas.after(layer);
    for (const prop of ['width', 'height', 'left', 'top'])
      if (layer.style[prop] !== canvas.style[prop]) layer.style[prop] = canvas.style[prop];
    if (layer.width !== canvas.width || layer.height !== canvas.height) {
      layer.width = canvas.width; layer.height = canvas.height;
      ctx.setTransform(layer.width / 1440, 0, 0, layer.height / 924, 0, 0);
    }
    clear();
    if (view.page === 0 && voice) {
      view.tables.forEach(table);
      view.curves.slice(0, 2).forEach(filter);
      modulation(now);
    } else if (view.page === 1) mix();
    else if (view.page === 2 && audible) {
      view.fx.forEach(({lines, seconds}, slot) => {
        const y = 54 + slot * 120;
        clip(409, y, 218, 103);
        ctx.translate(409, y); ctx.scale(1.06, 1.52);
        const x = 5 + 196 * ((now / 1000 % seconds) / seconds);
        head(x, at(lines[0], x), 0, 68, gold);
        for (const p of lines.slice(1)) dot(x, at(p, x), mint, 2.6);
        ctx.restore();
      });
    }
  }
  document.addEventListener('visibilitychange', () => {
    if (document.hidden) { clear(); voice = audio = lastId = undefined; }
  });
  return {configure, receive};
})();
