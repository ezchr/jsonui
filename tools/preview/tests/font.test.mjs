import test from 'node:test';
import assert from 'node:assert/strict';
import { atlasGlyphs, bedrockRows, fontKind, inkBounds, styledCharacters, darken } from '../web/fonts.js';

test('bitmap advances reflect actual glyph ink, not a constant width', () => {
    const image = { width: 16, height: 8 };
    const data = new Uint8ClampedArray(image.width * image.height * 4);
    data[(2 * 16 + 1) * 4 + 3] = 255;
    data[(3 * 16 + 14) * 4 + 3] = 255;
    const glyphs = atlasGlyphs(image, data, ['iW']);
    assert.deepEqual(inkBounds(data, 16, 0, 0, 8, 8), { first: 1, last: 1 });
    assert.equal(glyphs.get('i').advance, 3);
    assert.equal(glyphs.get('W').advance, 8);
    assert.equal(glyphs.get('W').height, 8);
});

test('unicode provider grid and high-DPI glyph scaling', () => {
    const image = { width: 32, height: 24 };
    const pixels = new Uint8ClampedArray(32 * 24 * 4);
    pixels[(5 * 32 + 19) * 4 + 3] = 255;
    const glyphs = atlasGlyphs(image, pixels, ['Aé'], 12, 10);
    assert.equal(glyphs.get('é').width, 2);
    assert.equal(glyphs.get('é').advance, 3);
    assert.equal(glyphs.get('é').top, -3);
    assert.equal(glyphs.get('é').height, 12);
    assert.equal(bedrockRows().flatMap(row => Array.from(row)).length, 256);
    assert.equal(bedrockRows()[8][0], 'Ç');
});

test('formatting codes are not measured or drawn as glyphs', () => {
    const state = { color: '#ffffff', bold: false, italic: false, obfuscated: false };
    const first = styledCharacters('§aHi§l!', '#ffffff', state);
    assert.equal(first.map(value => value.char).join(''), 'Hi!');
    assert.equal(first[0].color, '#55ff55');
    assert.equal(first[2].bold, true);
    const second = styledCharacters('x§rY', '#ffffff', state);
    assert.equal(second[0].bold, true);
    assert.equal(second[1].bold, false);
    assert.equal(second[1].color, '#ffffff');
    assert.equal(darken('#ffffff'), '#3f3f3f');
    assert.equal(fontKind('minecraft-ten'), 1);
    assert.equal(fontKind('default'), 0);
});
