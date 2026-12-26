// SPDX-License-Identifier: AGPL-3.0-only
// Draw only the live layer here. JUCE owns layout, hit testing and all static
// plots. Read the newest DSP frame before its buffer transfers to the worker.
globalThis.VectorMotion = (() => {
  const gold = 0xff00c9ff, mint = 0xffd5ef58, white = 0xffd7f8ff;
  const layer = document.createElement('canvas');
  layer.id = 'vector-motion';
  layer.style.pointerEvents = 'none';
  layer.setAttribute('aria-hidden', 'true');
  // A single instanced draw covers line segments, discs, trails and filled
  // filter strips. Coordinates stay in design units across zoom and DPI changes.
  const code = `
    struct V {
      @builtin(position) pos:vec4f,
      @location(0) xy:vec2f,
      @location(1) @interpolate(flat) ends:vec4f,
      @location(2) @interpolate(flat) clip:vec4f,
      @location(3) @interpolate(flat) color:vec4f,
      @location(4) @interpolate(flat) radius:f32,
    }
    @vertex fn vs(@builtin(vertex_index) i:u32, @location(0) e:vec4f,
                  @location(1) clip:vec4f, @location(2) color:vec4f, @location(3) r:f32) -> V {
      let u = vec2f(f32(i&1u),f32(i>>1u));
      var xy = mix(e.xy,e.zw,u);
      if r > 0. {
        let d = e.zw-e.xy;
        let axis = d/max(length(d),0.0001);
        let dir = select(vec2f(1,0),axis,length(d)>0.0001);
        xy = mix(e.xy,e.zw,u.x) + (dir*(2*u.x-1)+vec2f(-dir.y,dir.x)*(2*u.y-1))*(r+1.);
      }
      if r == -2. { xy.y = mix(mix(e.y,e.w,u.x),282.,u.y); }
      return V(vec4f((xy/vec2f(1440,924)*2-1)*vec2f(1,-1),0,1),xy,e,clip,color,r);
    }
    @fragment fn fs(v:V) -> @location(0) vec4f {
      if any(v.xy<v.clip.xy) || any(v.xy>=v.clip.zw) { discard; }
      var a = v.color.a;
      let d = v.ends.zw-v.ends.xy;
      let p = v.xy-v.ends.xy;
      if v.radius > 0. {
        let dist = length(p-d*clamp(dot(p,d)/max(dot(d,d),0.00001),0.,1.));
        a *= clamp(v.radius+0.5-dist,0.,1.);
      }
      if v.radius == -1. { a *= p.x/d.x; }
      return vec4f(v.color.rgb*a,a);
    }`;
  let context, pipeline, count = 0, inFlight = 0;
  let plotted = false;
  const buffers = {};
  let vertices = new Float32Array(10 * 8192), words = new Uint32Array(vertices.buffer);
  const full = [0,0,1440,924];
  let bounds = full;
  async function init() {
    context = VectorGPU.surface(layer);
    pipeline = await VectorGPU.pipeline(code, [{arrayStride:40, stepMode:'instance', attributes:[
      {shaderLocation:0,offset:0,format:'float32x4'},
      {shaderLocation:1,offset:16,format:'float32x4'},
      {shaderLocation:2,offset:32,format:'unorm8x4'},
      {shaderLocation:3,offset:36,format:'float32'}]}]);
  }
  function emit(x,y,x2,y2,colour,radius = 0) {
    if (count === vertices.length) {
      const expanded = new Float32Array(count*2);
      expanded.set(vertices);
      vertices = expanded;
      words = new Uint32Array(vertices.buffer);
    }
    vertices[count++] = x;
    vertices[count++] = y;
    vertices[count++] = x2;
    vertices[count++] = y2;
    vertices.set(bounds,count);
    count += 4;
    words[count++] = colour;
    vertices[count++] = radius;
  }
  function present() {
    const device = VectorGPU.device;
    if (!device || !pipeline) return;
    const encoder = device.createCommandEncoder();
    const pass = VectorGPU.pass(encoder,context.getCurrentTexture().createView(),'clear');
    if (count) {
      const data = VectorGPU.upload(buffers,'motion',GPUBufferUsage.VERTEX,vertices.buffer,0,count*4);
      pass.setPipeline(pipeline);
      pass.setVertexBuffer(0,data);
      pass.draw(4,count/10);
    }
    pass.end();
    device.queue.submit([encoder.finish()]);
    plotted = count > 0;
    ++inFlight;
    device.queue.onSubmittedWorkDone().then(() => --inFlight, () => --inFlight);
    count = 0;
  }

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
  const clear = () => { count = 0; if (plotted) present(); };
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
    emit(x,y,x,y,colour,radius);
  }
  function head(x, y, top, height, colour) {
    emit(x-46,top,x,top+height,colour & 0x45ffffff,-1);
    emit(x-.8,top,x+.8,top+height,colour);
    dot(x,y,colour & 0x42ffffff,10);
    dot(x,y,colour,5);
    dot(x,y,white,2.7);
  }
  // Five-column glyphs for the two changing readouts. Batch lit runs with
  // the plots, avoiding font loading and text layout on the frame clock.
  const glyphs = {
    '0':[62,81,73,69,62], '1':[0,66,127,64,0], '2':[66,97,81,73,70],
    '3':[33,65,73,77,51], '4':[24,20,18,127,16], '5':[39,69,69,69,57],
    '6':[60,74,73,73,48], '7':[1,113,9,5,3], '8':[54,73,73,73,54],
    '9':[6,73,73,41,30], '/':[32,16,8,4,2], F:[127,9,9,9,1],
    r:[124,8,4,4,8], a:[32,84,84,84,120], m:[124,4,24,4,120],
    e:[56,84,84,84,24], S:[38,73,73,73,50], t:[4,63,68,64,32],
    o:[56,68,68,68,56], u:[60,64,64,32,124], p:[124,20,20,20,8],
  };
  function label(text,x,y,colour) {
    for (const ch of text) {
      if (glyphs[ch]) glyphs[ch].forEach((bits,i) => {
        for (let j = 0; j < 7; j++) {
          if (!(bits & (1<<j))) continue;
          const start = j;
          while (bits & (2<<j)) j++;
          emit(x+i,y+start,x+i+1,y+j+1,colour);
        }
      });
      x += 6;
    }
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
    bounds = [x,y,x+w,y+h];
  }
  function dial(x, y, value) {
    const angle = 4.9 * clamp(value) - 2.45;
    x += 16 * Math.sin(angle);
    y -= 16 * Math.cos(angle);
    dot(x, y, 0xff101010, 5);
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
      for (const glow of [true,false]) {
        let px, py;
        for (let k = 0; k < t.steps; k++) {
          const sample = t.samples[a+k] + (frame-row)*(t.samples[b+k]-t.samples[a+k]);
          const u = k/(t.steps-1);
          const sx = x + 6 + (t.mode === 1 ? 206*u + 75*pos : 284*u);
          const sy = 116 + (t.mode === 1 ? 121-74*pos-sample*23 :
            t.mode === 2 ? 125-80*pos-sample*20 : t.mode === 7 ? 52-sample*26 : 86-sample*53);
          if (k) emit(px,py,sx,sy,glow ? gold & 0x42ffffff : gold,glow ? 3.5 : 1.2);
          px = sx;
          py = sy;
        }
      }
      bounds = full;
    }
    emit(x,116,x+165,137,0xff0d0c0c);
    const text = 'Frame ' + (1 + Math.round(pos * (t.total - 1))) + ' / ' + t.total;
    label(text,x+83-text.length*3,122,gold);
    dot(x + 5 + 287 * pos, 262, white, 3);
  }
  function filter(curve, i) {
    const p = curve.points;
    if (p.length < 4 || !Number.isFinite(voice.cutoff[i])) return;
    const colour = i ? mint : gold;
    const shift = (voice.cutoff[i] - curve.cutoff) * 338 * Math.log10(2) / 36;
    const x = 1100 + 338 * clamp((Math.log10(22) + voice.cutoff[i] * Math.log10(2) / 12) / 3);
    clip(1100, 123, 338, 159);
    let px = 600+shift, py = p[1];
    for (let j = 0; j <= p.length; j += 2) {
      const sx = j === p.length ? 1938+shift : p[j]+shift;
      const sy = j === p.length ? py : p[j+1];
      if (sx >= 1098 && px <= 1440) {
        emit(px,py,sx,sy,colour & 0x29ffffff,-2);
        emit(px,py,sx,sy,colour,1.25);
      }
      px = sx;
      py = sy;
    }
    head(x, at(p, x - shift), 124, 157, colour);
    bounds = full;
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
      bounds = full;
    }
  }
  function mix(now) {
    // Scroll through captured stereo frames, never blend unrelated waveforms.
    const lag = Math.round(Math.max(0, audioTime + interval - now) * rate / 1000);
    const end = Math.max(Math.min(written / 2, 2048), written / 2 - lag);
    const count = Math.min(end, 2048);
    clip(736, 705, 680, 86);
    emit(736,705,1416,791,0xff111010);
    label('Stereo output',743,713,mint);
    for (let ch = 0; ch < 2; ch++) {
      let px, py;
      for (let i = 0; i < count; i++) {
        const index = (2 * (end - count + i) + ch) % pcm.length;
        const x = 736 + 680 * i / count, y = 757 - 32 * Math.tanh(6 * pcm[index]);
        if (i) emit(px,py,x,y,ch ? mint : gold,.7);
        px = x;
        py = y;
      }
    }
    bounds = full;
  }
  function draw(now) {
    pending = null;
    const canvas = globalThis.SurgeHost?.mainCanvas;
    if (!canvas || !view?.visible || document.hidden || !VectorGPU.device) return;
    // Skip late frames under GPU contention. Interpolate from the newest
    // telemetry when a slot opens instead of queueing stale animation.
    if (inFlight >= 2) return request();
    if (!layer.isConnected) canvas.after(layer);
    for (const prop of ['width', 'height', 'left', 'top'])
      if (layer.style[prop] !== canvas.style[prop]) layer.style[prop] = canvas.style[prop];
    if (layer.width !== canvas.width || layer.height !== canvas.height) {
      layer.width = canvas.width; layer.height = canvas.height;
    }
    if (!size && !written && !audible) return;
    // The host can suspend the DSP without sending a final silent packet.
    if (now - lastPacket > 400) return stop();
    if (view.page === 0 && size) {
      interpolate(now);
      view.tables.forEach(table);
      for (let i = 0; i < 2; i++) filter(view.curves[i], i);
      modulation(now);
    } else if (view.page === 1 && written) mix(now);
    else if (view.page === 2 && audible) {
      view.fx.forEach(({lines, seconds}, slot) => {
        const y = 54 + slot * 120;
        clip(409, y, 218, 103);
        const x = 5 + 196 * ((now / 1000 % seconds) / seconds);
        const sx = 409 + 1.06*x;
        head(sx, y+1.52*at(lines[0], x), y, 103, gold);
        for (let i = 1; i < lines.length; ++i) dot(sx, y+1.52*at(lines[i], x), mint, 2.6);
        bounds = full;
      });
    }
    present();
    request();
  }
  document.addEventListener('visibilitychange', () => { if (document.hidden) stop(); });
  window.addEventListener('pagehide', stop);
  return {init, configure, receive};
})();
