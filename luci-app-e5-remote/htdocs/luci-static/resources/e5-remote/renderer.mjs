export async function createRenderer(wasmBytes) {
    const { instance } = await WebAssembly.instantiate(wasmBytes, {});
    const wasm = instance.exports;
    wasm._initialize?.();
    wasm.start();

    function apply(packet) {
        const n = packet.byteLength;
        const p = wasm.malloc(n);
        if (!p) throw new Error('WASM 内存不足');
        try {
            new Uint8Array(wasm.memory.buffer, p, n).set(packet);
            wasm.apply(p, n);
        } finally {
            wasm.free(p);
        }
    }

    const backlights = ['off', 'on', 'cut'];
    let data;
    function present() {
        const area = wasm.present();
        const width = wasm.width();
        const height = wasm.height();
        const buffer = wasm.memory.buffer;
        // Growing WASM memory detaches all previous views.
        if (data?.buffer !== buffer)
            data = new Uint8ClampedArray(buffer, wasm.pixels(), width * height * 4);
        let dirty = null;
        if (area) {
            const [x, y, right, bottom] = new Int32Array(buffer, area, 4);
            dirty = [x, y, right - x + 1, bottom - y + 1];
        }
        return { width, height, data, backlight: backlights[wasm.backlight()], dirty };
    }

    return { apply, present };
}
