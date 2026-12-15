import assert from 'node:assert/strict';
import { readFile } from 'node:fs/promises';
import { drawSpriteQuad } from '../tools/preview/web/sprite.mjs';

const noop = () => {};
const drawn = [];
const drawnFonts = [];
const atlasPixels = [];
const drawAlpha = [];
const drawTransforms = [];
const savedTransforms = [];
let transform;
const g = {
    setTransform: () => { transform = undefined; }, fillRect: noop,
    save: () => savedTransforms.push(transform),
    restore: () => { transform = savedTransforms.pop(); },
    transform: (...values) => { transform = values; },
    beginPath: noop, rect: noop, clip: noop,
    drawImage: (...args) => {
        drawn.push(args);
        drawAlpha.push(g.globalAlpha);
        drawTransforms.push(transform);
    },
    createImageData: (width, height) => ({ data: new Uint8ClampedArray(width * height * 4) }),
    putImageData: pixels => atlasPixels.push(pixels.data.slice()),
    measureText: text => ({ width: text.length * 6 }),
    fillText: () => drawnFonts.push(g.font),
};
const element = () => ({
    value: '', dataset: {}, style: {}, getContext: () => g,
    append: noop, replaceChildren: noop, addEventListener: noop,
});
const elements = new Map();
const document = {
    getElementById(id) {
        if (!elements.has(id))
            elements.set(id, element());
        return elements.get(id);
    },
    fonts: new Set(),
    createElement: element, createDocumentFragment: element, querySelectorAll: () => [],
};
const resourcePath = 'textures/ui/corner.png';
const files = new Map();
const fontAssets = new Map();
const loads = [];
const reads = [];
const reports = [];
const bitmaps = [];
let currentBytes = Uint8Array.of(137, 80, 78, 71, 0, 4);
let delayBitmap;
const module = {
    HEAPU8: new Uint8Array(128),
    FS: {
        mkdirTree: noop,
        writeFile: (path, bytes) => files.set(path, bytes),
        analyzePath: path => ({ exists: files.has(path) }),
        readFile: path => files.get(path),
    },
    ccall(name, _type, _args, values) {
        switch (name) {
        case 'jsonui_preview_load':
            loads.push(JSON.parse(values[0]));
            return '{"definitions":["probe.page"],"diagnostics":[]}';
        case 'jsonui_preview_compile':
            return '{"selected":"probe.page","definitions":["probe.page"]}';
        case 'jsonui_preview_read_texture':
            if (values[0].startsWith('font/')) {
                const bytes = fontAssets.get(values[0]);
                if (!bytes)
                    return 0;
                this.HEAPU8.set(bytes, 8);
                return bytes.length;
            }
            reads.push(values);
            this.HEAPU8.set(currentBytes, 8);
            return currentBytes.length;
        case 'jsonui_preview_texture_data':
            return 8;
        case 'jsonui_preview_sprites_rendered':
            reports.push(values);
            return 0;
        default:
            return 0;
        }
    },
};

const source = await readFile(new URL('../tools/preview/web/preview.js', import.meta.url), 'utf8');
const AsyncFunction = Object.getPrototypeOf(async () => {}).constructor;
const previewMath = Object.create(Math);
const start = new AsyncFunction(
    'createModule', 'createEditor', 'drawSpriteQuad', 'document', 'fetch',
    'createImageBitmap', 'ResizeObserver', 'requestAnimationFrame', 'FontFace', 'Math',
    source.replace(/^import .*;\n/gm, '') + `
        conduitAvailable = false;
        return { addPack, paint, image, tick, simulatePlaying(scene, play) {
            frame = scene;
            playing = play;
            dirty = false;
        } };
    `,
);
const preview = await start(async () => module, () => ({ value: '' }), drawSpriteQuad, document,
    async () => ({ ok: true, json: async () => ({
        ref: 'a'.repeat(40), repository: 'Mojang/bedrock-samples', files: [resourcePath],
    }) }),
    async blob => {
        if (delayBitmap)
            await delayBitmap;
        const data = new Uint8Array(await blob.arrayBuffer());
        const bitmap = {
            width: data.length === 4 ? 128 : 4, height: data.length === 4 ? 128 : 4, data,
            close() { this.closed = true; },
        };
        bitmaps.push(bitmap);
        return bitmap;
    }, class { observe() {} }, noop, class {
        constructor(family, bytes) { this.family = family; this.bytes = bytes; }
        async load() {}
    }, previewMath);
const packEntry = name => ({ name, size: 2, read: async () => Uint8Array.of(1, 2) });
const entries = [
    packEntry('wrapped/__brarchive/ui.brarchive'),
    packEntry('wrapped/__brarchive/textures/ui.brarchive'),
    packEntry('wrapped/texture_backwards_compatibility_mapping.json'),
    packEntry('wrapped/font/minecraft-ten.ttf'),
    packEntry('wrapped/__brarchive/../ignored.brarchive'),
];
await preview.addPack(entries, 'Archived UI');
assert.deepEqual(loads.at(-1), {
    ui: ['/packs/1'], assets: ['/custom', '/packs/1', '/vanilla', '/demo'],
    texture_mounts: { InAppPackage: ['/demo'] },
});
assert.deepEqual([...files.keys()], [
    '/packs/1/__brarchive/ui.brarchive',
    '/packs/1/__brarchive/textures/ui.brarchive',
    '/packs/1/texture_backwards_compatibility_mapping.json',
    '/packs/1/font/minecraft-ten.ttf',
]);
assert.equal(module.isUiFontAvailable(1), true);
assert.equal(module.isUiFontAvailable(2), false);
assert.equal([...document.fonts][0].family, 'MinecraftTen');
const sprite = {
    kind: 'image', texture: 'textures/ui/corner', archive_texture: resourcePath, alpha: 1,
    clip: [0, 0, 16, 16], bounds: [0, 0, 16, 16], properties: {}, control_index: 1,
    quads: [{ src: [1, 1, 2, 2], dst: [0, 0, 16, 16] }],
};
const frame = { draws: [sprite, sprite], control_count: 2, waiting_for_sprite: true, revision: 6 };
preview.paint(frame, 16, 16, 1);
assert.deepEqual(reports, []);
module.HEAPU8.fill(255);
await preview.image(resourcePath, true);
assert.deepEqual(reads, [[resourcePath, 'InUserPackage']]);
assert.deepEqual(bitmaps[0].data, currentBytes);
preview.paint(frame, 16, 16, 1);
assert.deepEqual(drawn[0], [bitmaps[0], 1, 1, 2, 2, 0, 0, 16, 16]);
assert.deepEqual(reports, [[6, '[1,1]']]);

const tiledPixels = new Uint8ClampedArray(4 * 4 * 4);
const partialPixel = (4 + 1) * 4;
tiledPixels.set([200, 120, 40, 128], partialPixel);
tiledPixels.set([80, 60, 40, 255], partialPixel + 4);
g.getImageData = () => ({ data: tiledPixels.slice() });
const tintedSprite = {
    ...sprite,
    alpha: 0.8,
    properties: { color: [0.5, 0.25, 0, 0.5] },
};
preview.paint({ draws: [tintedSprite] }, 16, 16, 1);
const spriteSurface = drawn.at(-1)[0];
assert.notEqual(spriteSurface, bitmaps[0]);
assert.deepEqual([...atlasPixels.at(-1).slice(partialPixel, partialPixel + 8)],
    [100, 30, 0, 128, 40, 15, 0, 255]);
assert.deepEqual([...atlasPixels.at(-1).slice(0, 4)], [0, 0, 0, 0]);
assert.equal(drawAlpha.at(-1), 0.4);
preview.paint({ draws: [tintedSprite] }, 16, 16, 1);
assert.equal(drawn.at(-1)[0], spriteSurface);
assert.equal(atlasPixels.length, 1);
preview.paint({ draws: [{
    ...tintedSprite, properties: { ...tintedSprite.properties, grayscale: true, bilinear: true },
}] }, 16, 16, 1);
assert.deepEqual([...atlasPixels.at(-1).slice(partialPixel, partialPixel + 8)],
    [48, 48, 48, 128, 21, 21, 21, 255]);
assert.equal(drawAlpha.at(-1), 0.4);
preview.paint({ draws: [{ ...sprite, properties: { grayscale: true } }] }, 16, 16, 1);
assert.deepEqual([...atlasPixels.at(-1).slice(partialPixel, partialPixel + 4)], [135, 135, 135, 128]);

await preview.addPack(entries, 'Replacement archive');
assert.equal(bitmaps[0].closed, true);
currentBytes = Uint8Array.of(137, 80, 78, 71, 0, 7);
await preview.image(resourcePath, true);
assert.deepEqual(reads, [[resourcePath, 'InUserPackage'], [resourcePath, 'InUserPackage']]);
assert.deepEqual(bitmaps[1].data, currentBytes);
tiledPixels.set([160, 80, 40, 64], partialPixel);
preview.paint({ draws: [tintedSprite] }, 16, 16, 1);
assert.deepEqual([...atlasPixels.at(-1).slice(partialPixel, partialPixel + 4)], [80, 20, 0, 64]);
atlasPixels.length = 0;
currentBytes = Uint8Array.of(137, 80, 78, 71, 0, 8);
const packaged = await preview.image(resourcePath, true, 'InAppPackage');
assert.deepEqual(reads.at(-1), [resourcePath, 'InAppPackage']);
assert.deepEqual(packaged.data, currentBytes);
assert.equal(await preview.image(resourcePath, true), bitmaps[1]);

await preview.addPack(entries, 'Slow archive');
let finishBitmap;
delayBitmap = new Promise(resolve => { finishBitmap = resolve; });
const inFlight = preview.image(resourcePath, true);
await preview.addPack(entries, 'Archive selected during decode');
delayBitmap = undefined;
currentBytes = Uint8Array.of(137, 80, 78, 71, 0, 9);
const newest = await preview.image(resourcePath, true);
finishBitmap();
assert.equal(await inFlight, null);
assert.equal(bitmaps.at(-1).closed, true);
assert.equal(await preview.image(resourcePath, true), newest);
assert.deepEqual(newest.data, currentBytes);
assert.equal(document.fonts.size, 1);
preview.paint({ draws: [{
    kind: 'label', path: 'probe.caption', font: 0, text: 'Fallback', alpha: 1,
    clip: [0, 0, 64, 16], bounds: [0, 0, 64, 16], properties: { font_type: 'MinecraftSeven' },
}] }, 64, 16, 1);
assert.deepEqual(drawnFonts, ['8px monospace']);
const rgba = new Uint8ClampedArray(128 * 128 * 4);
const ink = (code, column, color, cellHeight = 12) => {
    const x = (code % 16) * 8 + column;
    const y = Math.floor(code / 16) * cellHeight + 3;
    const offset = (y * 128 + x) * 4;
    rgba.set(color, offset);
    return offset;
};
ink(105, 0, [255, 255, 255, 255]);
const coloredPixel = ink(87, 4, [200, 120, 40, 128]);
g.getImageData = () => ({ data: rgba });
fontAssets.set('font/default8.png', Uint8Array.of(137, 80, 78, 71));
fontAssets.set('font/default8.json', new TextEncoder().encode('{"ascii_extended":true}'));
await preview.addPack(entries, 'Bitmap font');
assert.equal(module.measureUiText('i W', 1, 0), 12);
assert.equal(module.measureUiText('ii', 2, 0), 8);
assert.equal(module.measureUiText('i W', 0.6, 0), 8);
drawn.length = 0;
preview.paint({ draws: [{
    kind: 'label', path: 'probe.bitmap', font: 0, text: 'i W', alpha: 1,
    clip: [0, 0, 64, 16], bounds: [0, 0, 64, 16], properties: { text_alignment: 'center' },
}] }, 64, 16, 1);
assert.deepEqual(drawn.map(draw => draw.slice(1)), [
    [72, 72, 8, 12, 26, -3, 8, 12],
    [56, 60, 8, 12, 32, -3, 8, 12],
]);

const tintedScene = { draws: [{
    kind: 'label', path: 'probe.tinted_bitmap', font: 0, text: 'W', alpha: 0.8,
    clip: [0, 0, 64, 16], bounds: [0, 0, 64, 16], properties: { color: [0.5, 0.25, 0, 0.5] },
}] };
preview.paint(tintedScene, 64, 16, 1);
const tintedAtlas = drawn.at(-1)[0];
assert.deepEqual([...atlasPixels.at(-1).slice(coloredPixel, coloredPixel + 4)], [100, 30, 0, 128]);
assert.deepEqual([...atlasPixels.at(-1).slice(0, 4)], [0, 0, 0, 0]);
assert.equal(drawAlpha.at(-1), 0.4);
preview.paint(tintedScene, 64, 16, 1);
assert.equal(atlasPixels.length, 1);
assert.equal(drawn.at(-1)[0], tintedAtlas);

const replacementPixel = ink(87, 4, [80, 200, 20, 192], 8);
fontAssets.set('font/default8.json', new TextEncoder().encode(
    '{"ascii_extended":true,"ascii_character_height":null,"ascii_character_y_offset":5}',
));
await preview.addPack(entries, 'Invalid bitmap font metadata');
drawn.length = 0;
preview.paint({ draws: [{
    kind: 'label', path: 'probe.invalid_metadata', font: 0, text: 'W', alpha: 1,
    clip: [0, 0, 64, 16], bounds: [0, 0, 64, 16], properties: {},
}] }, 64, 16, 1);
assert.deepEqual(drawn.map(draw => draw.slice(1)), [[56, 40, 8, 8, 0, 0, 8, 8]]);
preview.paint(tintedScene, 64, 16, 1);
assert.notEqual(drawn.at(-1)[0], tintedAtlas);
assert.deepEqual([...atlasPixels.at(-1).slice(replacementPixel, replacementPixel + 4)], [40, 50, 0, 192]);

const pagePixels = Array.from({ length: 3 }, () => new Uint8ClampedArray(rgba.length));
const addInk = (page, cell, inkWidth, height = 12) => {
    const x = (cell % 16) * 8 + inkWidth - 1;
    const y = Math.floor(cell / 16) * height;
    pagePixels[page][(y * 128 + x) * 4 + 3] = 255;
};
addInk(0, 130, 2); // é
addInk(1, 96, 4); // Ą
addInk(2, 128, 6); // „
g.getImageData = () => ({ data: pagePixels[drawn.at(-1)[0].data[3]] });
fontAssets.set('font/default8.png', Uint8Array.of(137, 80, 78, 0));
fontAssets.set('font/default8_1.png', Uint8Array.of(137, 80, 78, 1));
fontAssets.set('font/default8_2.png', Uint8Array.of(137, 80, 78, 2));
fontAssets.set('font/default8.json', new TextEncoder().encode('{"ascii_extended":true}'));
await preview.addPack(entries, 'Three bitmap pages');
const extendedPages = bitmaps.slice(-3);
const extendedScene = { draws: [{
    kind: 'label', path: 'probe.bitmap_pages', font: 0, text: 'éĄ„', alpha: 1,
    clip: [0, 0, 64, 16], bounds: [0, 0, 64, 16], properties: {},
}] };
assert.equal(module.measureUiText('éĄ„', 1, 0), 15);
assert.equal(module.measureUiText('éĄ„', 0.5, 0), 8);
drawn.length = 0;
preview.paint(extendedScene, 64, 16, 1);
assert.deepEqual(drawn, [
    [extendedPages[0], 16, 96, 8, 12, 0, -3, 8, 12],
    [extendedPages[1], 0, 72, 8, 12, 3, -3, 8, 12],
    [extendedPages[2], 0, 96, 8, 12, 8, -3, 8, 12],
]);
fontAssets.delete('font/default8_1.png');
await preview.addPack(entries, 'Missing middle bitmap page');
assert(extendedPages.every(page => page.closed));
assert.equal(module.measureUiText('éĄ„', 1, 0), 18);
assert.equal(module.measureUiText('é„', 1, 0), 10);
assert.equal(module.measureUiText('é漢', 1, 0), 12);

fontAssets.set('font/default8.json', new TextEncoder().encode('{"ascii_extended":false}'));
addInk(0, 224, 5, 8); // α in the legacy table
await preview.addPack(entries, 'Single bitmap page');
assert.equal(module.measureUiText('α', 1, 0), 6);

addInk(0, 105, 1, 8);
addInk(0, 87, 5, 8);
const bluePixel = (Math.floor(105 / 16) * 8 * 128 + (105 % 16) * 8) * 4;
pagePixels[0].set([255, 255, 255, 255], bluePixel);
await preview.addPack(entries, 'Formatted bitmap font');
const formatted = {
    kind: 'label', path: 'probe.bitmap_format', font: 0, text: '§9§li§mWi§rW', alpha: 0.8,
    clip: [0, 0, 64, 32], bounds: [0, 0, 64, 32], properties: { color: [1, 1, 1, 0.5] },
};
assert.equal(module.measureUiText(formatted.text, 1, 0), 19);
assert.equal(module.measureUiText(formatted.text, 0.5, 0), 10);
assert.equal(module.measureUiText('§9§l§r', 1, 0), 0);
drawn.length = 0;
const firstTint = atlasPixels.length;
preview.paint({ draws: [formatted] }, 64, 32, 1);
assert.deepEqual(drawn.map(draw => draw[5]), [0, 1, 3, 4, 10, 11, 13]);
assert.deepEqual([...atlasPixels[firstTint].slice(bluePixel, bluePixel + 4)], [68, 127, 255, 255]);
assert.deepEqual([...atlasPixels[firstTint + 1].slice(bluePixel, bluePixel + 4)], [238, 34, 44, 255]);
assert.equal(drawn.at(-1)[0], bitmaps.at(-1));
assert.equal(drawAlpha.at(-1), 0.4);
drawn.length = 0;
preview.paint({ draws: [{ ...formatted, lines: ['§9§li', 'i§rW'] }] }, 64, 32, 1);
assert.deepEqual(drawn.map(draw => draw.slice(5, 7)), [[0, 0], [1, 0], [0, 10], [1, 10], [3, 10]]);
drawn.length = 0;
preview.paint({ draws: [{
    ...formatted, lines: ['i', 'W'], properties: { font_size: 'small', line_padding: 2, text_vertical_alignment: 'bottom' },
}] }, 64, 32, 1);
assert.deepEqual(drawn.map(draw => draw[6]), [20, 27]);

const italic = { ...formatted, text: '§oi§lW§rW', bounds: [4, 4, 56, 20], properties: { font_size: 'small' } };
assert.equal(module.measureUiText('§oi', 0.5, 0), module.measureUiText('i', 0.5, 0));
assert.equal(module.measureUiText(italic.text, 0.5, 0), 8);
drawn.length = 0;
preview.paint({ draws: [italic] }, 64, 32, 1);
assert.deepEqual(drawn.map(draw => draw[5]), [4, 5, 5.5, 8.5]);
const slant = [1, 0, -0.25, 1, 1.5, 0];
assert.deepEqual(drawTransforms.slice(-4), [slant, slant, slant, undefined]);
assert.equal(slant[2] * drawn[0][6] + slant[4], 0.5);
assert.equal(slant[2] * (drawn[0][6] + drawn[0][8]) + slant[4], -0.5);

const scrambled = { ...formatted, text: '§k§lW§rWi', properties: {} };
const scrambledScene = { draws: [scrambled] };
assert.equal(module.measureUiText(scrambled.text, 1, 0), 15);
assert.equal(module.measureUiText('§kW', 1, 0), 6);
let randomCalls = 0;
previewMath.random = () => randomCalls++ === 0 ? 0 : 0.99;
drawn.length = 0;
preview.paint(scrambledScene, 64, 32, 1);
assert.deepEqual(drawn.map(draw => [draw[1], draw[2], draw[5]]), [
    [56, 40, 0], [56, 40, 1], [56, 40, 7], [72, 48, 13],
]);
assert.equal(randomCalls, 10);
previewMath.random = () => assert.fail('cached glyph variants must not resample');
drawn.length = 0;
preview.simulatePlaying(scrambledScene, true);
preview.tick(16);
assert.deepEqual(drawn.map(draw => [draw[1], draw[2], draw[5]]), [
    [0, 112, 0], [0, 112, 1], [56, 40, 7], [72, 48, 13],
]);
for (let frameNumber = 2; frameNumber <= 10; ++frameNumber) {
    drawn.length = 0;
    preview.tick(frameNumber * 16);
}
assert.deepEqual(drawn[0].slice(1, 3), [56, 40]);
drawn.length = 0;
preview.simulatePlaying(scrambledScene, false);
preview.tick(176);
assert.equal(drawn.length, 0);
preview.paint(scrambledScene, 64, 32, 1);
assert.deepEqual(drawn[0].slice(1, 3), [56, 40]);

randomCalls = 0;
previewMath.random = () => { ++randomCalls; return 0.99; };
await preview.addPack(entries, 'Replacement obfuscated atlas');
drawn.length = 0;
preview.paint(scrambledScene, 64, 32, 1);
assert.equal(randomCalls, 10);
assert.deepEqual(drawn[0].slice(1, 3), [0, 112]);
console.log('Preview archive import and rendering checks passed');
