// SPDX-License-Identifier: GPL-3.0-or-later
// Opaque-origin blob workers lack WebGPU. Build all geometry on the application
// pthread and allow only one outstanding GPU submission per window. JUCE keeps
// collecting dirty regions while waiting for the page to acknowledge completion.
if (ENVIRONMENT_IS_PTHREAD) {
  const peers = new Set(), busy = new Set();
  let paintCalls = 0;
  globalThis.SurgeWorkerCanvas = {
    count() { return peers.size; },
    paints() { return paintCalls; },
    idle() { return busy.size === 0; },
    prepare(id) { peers.add(id); },
    ready(id) { return busy.has(id) ? 0 : 1; },
    submitted(id) { ++paintCalls; busy.add(id); },
    remove(id) { peers.delete(id); busy.delete(id); },
  };
  addEventListener('message', event => {
    if (event.data?.vectorPresented) {
      busy.delete(event.data.vectorPresented);
      return;
    }
    if (typeof event.data?.surgePageHidden === 'boolean') {
      globalThis.surgePageHidden = event.data.surgePageHidden;
      return;
    }
    if (event.data?.surgeCall) {
      const {id, name, returnType, argTypes, args} = event.data.surgeCall;
      try {
        const value = Module.ccall(name, returnType, argTypes, args);
        postMessage({surgeReply: {id, value}});
      } catch (error) {
        postMessage({surgeReply: {id, error: String(error)}});
      }
      return;
    }
    if (event.data?.surgeMessage instanceof ArrayBuffer) {
      const bytes = new Uint8Array(event.data.surgeMessage);
      const pointer = Module._surge_wclap_ui_buffer(bytes.length);
      if (!pointer) { postMessage({surgeFailure: 'An incoming plugin message exceeded the editor limit'}); return; }
      HEAPU8.set(bytes, pointer);
      Module._surge_wclap_ui_receive(pointer, bytes.length);
      postMessage({surgeMessageDone: true});
      return;
    }
  });
}
