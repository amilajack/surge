// SPDX-License-Identifier: AGPL-3.0-only
// One device per editor. All peers and the transparent motion surface use it.
globalThis.VectorGPU = (() => {
  const shader = `
    struct Brush {
      kind:u32, base:u32, w:u32, h:u32,
      xx:f32, xy:f32, x0:f32, yx:f32, yy:f32, y0:f32,
    }
    @group(0) @binding(0) var<uniform> size:vec2f;
    @group(0) @binding(1) var<storage,read> brushes:array<Brush>;
    @group(0) @binding(2) var<storage,read> texels:array<u32>;
    struct Vertex {
      @builtin(position) pos:vec4f,
      @location(0) color:vec4f,
      @location(1) @interpolate(flat) brush:u32,
    }
    @vertex fn vs(@builtin(vertex_index) i:u32, @location(0) rect:vec4u,
                  @location(1) color:vec4f, @location(2) brush:u32) -> Vertex {
      let xy = rect.xy + rect.zw * vec2u(i & 1u, i >> 1u);
      return Vertex(vec4f((vec2f(xy)/size*2-1)*vec2f(1,-1),0,1),color.bgra,brush);
    }
    fn sampleAt(b:Brush, xy:vec2i) -> vec4f {
      let dim = vec2i(i32(b.w),i32(b.h));
      var p = clamp(xy,vec2i(0),dim-1);
      if b.kind == 4u { p = (xy % dim + dim) % dim; }
      return unpack4x8unorm(texels[b.base + u32(p.y)*b.w + u32(p.x)]).bgra;
    }
    @fragment fn fs(v:Vertex) -> @location(0) vec4f {
      if v.brush == 0u { return v.color; }
      let b = brushes[v.brush-1u];
      let p = vec3f(v.pos.xy - select(0.,0.5,b.kind<=2u),1);
      let uv = vec2f(dot(p,vec3f(b.xx,b.xy,b.x0)),dot(p,vec3f(b.yx,b.yy,b.y0)));
      if b.kind <= 2u {
        let f = clamp(select(uv.x,length(uv),b.kind==2u),0.,1.);
        return v.color * unpack4x8unorm(texels[b.base+u32(round(f*255.))]).bgra;
      }
      let a = vec2i(floor(uv-0.5));
      let w = fract(uv-0.5);
      return v.color * mix(mix(sampleAt(b,a),sampleAt(b,a+vec2i(1,0)),w.x),
                           mix(sampleAt(b,a+vec2i(0,1)),sampleAt(b,a+1),w.x),w.y);
    }`;
  const composite = `
    @group(0) @binding(0) var layer:texture_2d<f32>;
    struct LayerVertex { @builtin(position) pos:vec4f, @location(0) opacity:f32 }
    @vertex fn vs(@builtin(vertex_index) i:u32, @builtin(instance_index) a:u32) -> LayerVertex {
      return LayerVertex(vec4f(vec2f(f32(i&1u),f32(i>>1u))*2-1,0,1),f32(a)/65535.);
    }
    @fragment fn fs(v:LayerVertex) -> @location(0) vec4f {
      return textureLoad(layer,vec2i(v.pos.xy),0)*v.opacity;
    }`;
  const peers = new Map();
  const over = {srcFactor:'one', dstFactor:'one-minus-src-alpha'};
  let device, format, normal, replace, merge, failure, stopped = false;
  function pipeline(code, buffers, blend = {color:over, alpha:over}) {
    const module = device.createShaderModule({code});
    return device.createRenderPipelineAsync({layout:'auto', primitive:{topology:'triangle-strip'},
      vertex:{module, entryPoint:'vs', buffers},
      fragment:{module, entryPoint:'fs', targets:[{format, blend:blend || undefined}]}});
  }
  async function start(fail) {
    failure = error => {
      if (stopped) return;
      stopped = true;
      fail(new Error('WebGPU: ' + (error.message || error)));
    };
    const adapter = await navigator.gpu.requestAdapter();
    if (!adapter) throw new Error('Vector requires a WebGPU adapter');
    device = await adapter.requestDevice();
    device.lost.then(info => failure(info.message || 'device lost'));
    device.addEventListener('uncapturederror', event => failure(event.error));
    format = navigator.gpu.getPreferredCanvasFormat();
    const buffers = [{arrayStride:16, stepMode:'instance', attributes:[
      {shaderLocation:0, offset:0, format:'uint16x4'},
      {shaderLocation:1, offset:8, format:'unorm8x4'},
      {shaderLocation:2, offset:12, format:'uint32'}]}];
    [normal, replace, merge] = await Promise.all([
      pipeline(shader, buffers), pipeline(shader, buffers, null),
      pipeline(composite, []), VectorMotion.init()]);
  }
  function surface(canvas) {
    const context = canvas.getContext('webgpu');
    if (!context) throw new Error('WebGPU canvas unavailable');
    context.configure({device,format,alphaMode:'premultiplied',
      usage:GPUTextureUsage.RENDER_ATTACHMENT | GPUTextureUsage.COPY_DST | GPUTextureUsage.COPY_SRC});
    return context;
  }
  function remove(canvas) {
    const peer = peers.get(canvas);
    if (!peer) return;
    for (const buffer of Object.values(peer.buffers)) buffer.destroy();
    for (const layer of peer.layers) layer.destroy();
    peer.context.unconfigure();
    peers.delete(canvas);
  }
  function upload(buffers, name, usage, data, offset, length, minimum = 4) {
    let buffer = buffers[name];
    if (!buffer || buffer.size < length) {
      buffer?.destroy();
      buffer = buffers[name] = device.createBuffer({
        size:Math.max(minimum, 2 ** Math.ceil(Math.log2(length || 1))),
        usage:usage | GPUBufferUsage.COPY_DST});
    }
    if (length) device.queue.writeBuffer(buffer, 0, data, offset, length);
    return buffer;
  }
  function bind(pipeline, resources) {
    return device.createBindGroup({layout:pipeline.getBindGroupLayout(0),
      entries:resources.map((resource,binding) => ({binding,resource}))});
  }
  function pass(encoder, view, loadOp) {
    return encoder.beginRenderPass({colorAttachments:[{view,loadOp,storeOp:'store',clearValue:[0,0,0,0]}]});
  }
  function paint(canvas, heap, rects, count, brushes, n, texels, m, commands, k) {
    if (stopped) return;
    try {
      const {width,height} = canvas;
      let peer = peers.get(canvas);
      if (!peer || peer.width !== width || peer.height !== height) {
        remove(canvas);
        peer = {context:surface(canvas), buffers:{}, layers:[],width,height};
        peers.set(canvas, peer);
        upload(peer.buffers,'size',GPUBufferUsage.UNIFORM,new Float32Array([width,height]).buffer,0,8);
      }
      const {buffers,layers} = peer;
      const instances = upload(buffers,'rects',GPUBufferUsage.VERTEX,heap,rects,count*16);
      upload(buffers,'brushes',GPUBufferUsage.STORAGE,heap,brushes,n*40,40);
      upload(buffers,'texels',GPUBufferUsage.STORAGE,heap,texels,m*4);
      const resources = [buffers.size,buffers.brushes,buffers.texels].map(buffer => ({buffer}));
      const encoder = device.createCommandEncoder();
      const opacity = [];
      const open = clear => {
        const texture = layers[opacity.length] ??= device.createTexture({size:[width,height],format,
          usage:GPUTextureUsage.RENDER_ATTACHMENT | GPUTextureUsage.COPY_SRC | GPUTextureUsage.TEXTURE_BINDING});
        return pass(encoder,texture.createView(),clear ? 'clear' : 'load');
      };
      let render = open(!layers.length);
      const ops = new Uint32Array(heap.buffer,commands,k*3);
      const floats = new Float32Array(heap.buffer,commands,k*3);
      let first = 0, mode = normal;
      for (let i = 0; i <= k*3; i += 3) {
        const end = i === k*3 ? count : ops[i];
        if (end > first) {
          render.setPipeline(mode);
          render.setBindGroup(0,bind(mode,resources));
          render.setVertexBuffer(0,instances);
          render.draw(4,end-first,0,first);
        }
        first = end;
        if (i === k*3) break;
        const op = ops[i+1];
        if (op < 2) mode = op ? replace : normal;
        else {
          render.end();
          if (op === 2) {
            opacity.push(floats[i+2]);
            render = open(true);
          } else {
            const layer = layers[opacity.length], a = opacity.pop();
            render = open(false);
            render.setPipeline(merge);
            render.setBindGroup(0,bind(merge,[layer.createView()]));
            render.draw(4,1,0,Math.round(a*65535));
          }
        }
      }
      render.end();
      encoder.copyTextureToTexture({texture:layers[0]}, {texture:peer.context.getCurrentTexture()}, [width,height]);
      device.queue.submit([encoder.finish()]);
      device.queue.onSubmittedWorkDone().then(() => {
        if (peers.get(canvas) === peer)
          SurgeWclapPage.worker.postMessage({vectorPresented:canvas.id});
      },failure);
    } catch (error) { failure(error); }
  }
  return {start, paint, remove, surface, pipeline, upload, pass,
    get device() { return stopped ? null : device; }};
})();
