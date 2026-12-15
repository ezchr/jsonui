import test from 'node:test';
import assert from 'node:assert/strict';
import { createWasmBridge, createFrameReader } from '../web/wasm-bridge.js';
import { emergencyGlyphs } from '../web/fallback-glyphs.js';

// Reproduce the production modularized ABI: no public HEAPU8, only the
// explicitly exported runtime writer. Actual WebAssembly.Memory grows here.
test('large UTF-8 document and host data use heap, survive memory growth, and free temporary buffers', () => {
    const memory = new WebAssembly.Memory({ initial: 1 });
    let next = 16;
    const released = [];
    const source = 'HUD 🌍 日本語 '.repeat(24000);
    const module = { _malloc(size) {
        const ptr = next; next += size;
        if (next > memory.buffer.byteLength)
            memory.grow(Math.ceil((next - memory.buffer.byteLength) / 65536));
        return ptr;
    }, _free(ptr) { released.push(ptr); }, stringToUTF8(text, ptr, capacity) {
        const view = new Uint8Array(memory.buffer);
        const bytes = new TextEncoder().encode(text);
        assert.equal(capacity, bytes.length + 1);
        view.set(bytes, ptr);
        view[ptr + bytes.length] = 0;
    }, ccall(name, type, types, args) {
        assert.equal(name, 'jsonui_preview_compile');
        assert.deepEqual(types, ['number', 'number', 'number', 'number']);
        const view = new Uint8Array(memory.buffer);
        const read = ptr => new TextDecoder().decode(view.subarray(ptr, view.indexOf(0, ptr)));
        assert.equal(read(args[0]), source);
        assert.equal(read(args[1]), '');
        assert.equal(read(args[2]), '{}');
        assert.equal(read(args[3]), 'hud');
        return 'ok';
    }};
    assert.equal(module.HEAPU8, undefined);
    assert.equal(createWasmBridge(module)('compile', 'string', ['string', 'string', 'string', 'string'], [source, '', '{}', 'hud']), 'ok');
    assert.equal(released.length, 4);
});
test('missing runtime exports fail with actionable deployment diagnostics', () => {
    assert.throws(() => createWasmBridge({ _malloc() {}, _free() {}, ccall() {} }), /missing stringToUTF8.*matching preview JS and WASM/);
});
test('temporary heap memory is freed if allocation or writing fails', () => {
    const released = [];
    let count = 0;
    const call = createWasmBridge({ _malloc() { return ++count === 1 ? 32 : 0; }, _free(ptr) { released.push(ptr); }, stringToUTF8() {}, ccall() { assert.fail('must not enter native function'); } });
    assert.throws(() => call('compile', 'string', ['string', 'string'], ['hello', 'world']), /Not enough WebAssembly memory/);
    assert.deepEqual(released, [32]);
});
test('a trapped WASM module cannot be accidentally re-entered', () => {
    let calls = 0, fatal = 0;
    const call = createWasmBridge({ _malloc() {}, _free() {}, stringToUTF8() {}, ccall() { calls++; throw new WebAssembly.RuntimeError('memory access out of bounds'); } }, () => fatal++);
    assert.throws(() => call('frame', 'string'), /WebAssembly stopped/);
    assert.throws(() => call('frame', 'string'), /WebAssembly stopped/);
    assert.equal(calls, 1); assert.equal(fatal, 1);
});
test('emergency glyphs have bounded ink and printable ASCII coverage', () => {
    const glyphs = emergencyGlyphs(); assert.equal(glyphs.length, 94);
    for (const g of glyphs) { assert.ok(g.width > 0 && g.width <= 5); assert.ok(g.rows.length <= 8); assert.ok(g.rows.every(r => r >= 0 && r <= 31)); }
});

// This is the ABI required by the new native CPU rasterizer. The previous
// string-transfer tests passed without a heap export, hiding the startup bug.
test('CPU framebuffer reader requires the heap export and validates its range', () => {
    assert.throws(() => createFrameReader({}), /requires the HEAPU8 runtime export/);
    assert.throws(() => createFrameReader({ HEAPU8: new Uint8Array(0) }), /requires the HEAPU8 runtime export/);
    const read = createFrameReader({ HEAPU8: new Uint8Array(16) });
    for (const [ptr, size] of [[0, 4], [-1, 4], [15, 4], [16, 4], [4, 0], [4, -1], [4.5, 4], [4, Infinity]])
        assert.throws(() => read(ptr, size), /framebuffer range is invalid/);
    assert.deepEqual([...read(12, 4)], [0, 0, 0, 0]);
});
test('CPU framebuffer snapshots survive memory growth and native writes', () => {
    const memory = new WebAssembly.Memory({ initial: 1 });
    const module = { HEAPU8: new Uint8Array(memory.buffer) };
    const read = createFrameReader(module);
    module.HEAPU8.set([1, 2, 3, 255], 16);
    const first = read(16, 4);
    assert.ok(first instanceof Uint8ClampedArray);
    const previousHeap = module.HEAPU8;
    memory.grow(1);
    assert.equal(previousHeap.byteLength, 0);
    module.HEAPU8 = new Uint8Array(memory.buffer);
    module.HEAPU8.set([4, 5, 6, 255], 65536);
    const second = read(65536, 4);
    module.HEAPU8.fill(0, 65536, 65540);
    assert.deepEqual([...first], [1, 2, 3, 255]);
    assert.deepEqual([...second], [4, 5, 6, 255]);
});
