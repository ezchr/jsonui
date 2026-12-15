import assert from 'node:assert/strict';
import { drawSpriteQuad } from '../tools/preview/web/sprite.mjs';

const image = { width: 24, height: 18 };
const calls = [];
const ctx = {
    save: () => calls.push(['save']),
    restore: () => calls.push(['restore']),
    translate: (x, y) => calls.push(['translate', x, y]),
    scale: (x, y) => calls.push(['scale', x, y]),
    drawImage: (source, ...args) => {
        assert.equal(source, image);
        calls.push(args);
    },
};

function draw(src) {
    calls.length = 0;
    drawSpriteQuad(ctx, image, { src, dst: [10, 20, 72, 36] });
    return calls;
}

assert.deepEqual(draw([4, 3, 10, 7]), [[4, 3, 10, 7, 10, 20, 72, 36]]);

// The engine clamps the original regions fixture's default UV endpoints.
assert.deepEqual(draw([6, 5, 18, 13]), [[6, 5, 18, 13, 10, 20, 72, 36]]);

// The Canvas helper also accepts a raw source rectangle that crosses the texture edge.
assert.deepEqual(draw([6, 5, 24, 18]), [
    ['save'], ['translate', 10, 20], ['scale', 1, 1],
    [6, 5, 18, 13, 0, 0, 54, 26],
    [6, 17, 18, 1, 0, 26, 54, 10],
    [23, 5, 1, 13, 54, 0, 18, 26],
    [23, 17, 1, 1, 54, 26, 18, 10],
    ['restore'],
]);

assert.deepEqual(draw([10, 7, -12, 9]), [
    ['save'], ['translate', 82, 20], ['scale', -1, 1],
    [0, 7, 1, 9, 0, 0, 12, 36],
    [0, 7, 10, 9, 12, 0, 60, 36],
    ['restore'],
]);

// The small nine-slice center reverses both axes after destination normalization.
assert.deepEqual(draw([21, 15, -17, -11]), [
    ['save'], ['translate', 82, 56], ['scale', -1, -1],
    [4, 4, 17, 11, 0, 0, 72, 36],
    ['restore'],
]);

assert.deepEqual(draw([-8, 24, 3, 2]), [
    ['save'], ['translate', 10, 20], ['scale', 1, 1],
    [0, 17, 1, 1, 0, 0, 72, 36],
    ['restore'],
]);

assert.deepEqual(draw([25, 3.75, 0, 0]), [
    ['save'], ['translate', 10, 20], ['scale', 1, 1],
    [23, 3, 1, 1, 0, 0, 72, 36],
    ['restore'],
]);

const bitmap = {
    width: 2, height: 2,
    data: new Uint8ClampedArray([
        0, 0, 16, 200, 80, 0, 32, 240,
        0, 120, 64, 160, 80, 120, 80, 200,
    ]),
};
const sampleCalls = [];
let read;
const sampleCtx = {
    drawImage: (source, x, y, w, h, dx, dy, dw, dh) => {
        assert.equal(source, bitmap);
        assert.deepEqual([dx, dy, dw, dh], [0, 0, w, h]);
        read = new Uint8ClampedArray(w * h * 4);
        for (let row = 0; row < h; ++row) {
            const first = ((y + row) * bitmap.width + x) * 4;
            read.set(bitmap.data.subarray(first, first + w * 4), row * w * 4);
        }
    },
    getImageData: () => ({ data: read }),
    createImageData: (width, height) => ({ width, height, data: new Uint8ClampedArray(width * height * 4) }),
    putImageData: (result, x, y) => {
        assert.deepEqual([x, y], [0, 0]);
        sampleCalls.push([result.width, result.height, [...result.data]]);
    },
};
const sampleSurface = { getContext: () => sampleCtx };
const bilinear = {
    ...ctx,
    imageSmoothingEnabled: true,
    drawImage: (source, ...args) => {
        assert.equal(source, sampleSurface);
        calls.push(args);
    },
};
function drawBilinear(src) {
    calls.length = 0;
    sampleCalls.length = 0;
    drawSpriteQuad(bilinear, bitmap, { src, dst: [10, 20, 72, 36] }, sampleSurface);
}

drawBilinear([.75, 0, 0, 2]);
assert.deepEqual(sampleCalls, [[1, 2, [20, 0, 20, 210, 20, 120, 68, 170]]]);
assert.deepEqual(calls[3], [0, 0, 1, 2, 0, 0, 72, 36]);

drawBilinear([2, 1.25, -2, 0]);
assert.deepEqual(sampleCalls, [[2, 1, [0, 90, 52, 170, 80, 90, 68, 210]]]);
assert.deepEqual(calls[2], ['scale', -1, 1]);

drawBilinear([.75, 1.25, 0, 0]);
assert.deepEqual(sampleCalls, [[1, 1, [20, 90, 56, 180]]]);

drawBilinear([80, 1.25, 0, 0]);
assert.deepEqual(sampleCalls, [[1, 1, [80, 90, 68, 210]]]);

console.log('Preview sprite edge sampling checks passed');
