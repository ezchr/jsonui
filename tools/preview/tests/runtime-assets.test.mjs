import test from 'node:test';
import assert from 'node:assert/strict';
import { fontResourcePath, runtimeFontPlan, needsMinecraftBitmap, bitmapProviders, isSaveShortcut } from '../web/runtime-assets.js';

test('Minecraft bitmap download decision ignores emergency fonts and device type', () => {
    assert.equal(needsMinecraftBitmap(false), true);
    assert.equal(needsMinecraftBitmap(true), false);
    assert.deepEqual(runtimeFontPlan(['ui/hud.json', 'fonts/default8.png', 'font/glyph_0a.png', 'texts/en_US.lang', 'textures/ui/a.png']), {
        primary: ['fonts/default8.png'], additional: ['font/glyph_0a.png'], language: ['texts/en_US.lang']
    });
    assert.equal(fontResourcePath('fonts/glyph_0a.png'), 'font/glyph_0A.png');
    assert.equal(fontResourcePath('texts/en_US/font/smooth/smooth_ef.fontdata'), 'texts/en_US/font/smooth/smooth_EF.fontdata');
    assert.equal(fontResourcePath('ui/foo.json'), null);
});

test('Minecraft provider graph resolves references, skips cycles, ignores non-bitmap providers', async () => {
    const a = {type:'bitmap',file:'minecraft:font/ascii.png',height:8,chars:['AB']};
    const b = {type:'bitmap',file:'minecraft:font/accented.png',height:8,chars:['CD']};
    const files = new Map([
        ['assets/minecraft/font/default.json', {providers:[{type:'reference',id:'minecraft:include/default'}, {type:'space',advances:{' ':4}}]}],
        ['assets/minecraft/font/include/default.json',{providers:[a,{type:'reference',id:'minecraft:default'}, {type:'reference',id:'minecraft:include/extra'}, {type:'reference',id:'minecraft:../bad'}]}],
        ['assets/minecraft/font/include/extra.json',{providers:[b,{type:'bitmap',file:'minecraft:font/other.png',height:12,chars:['Z']}]}]
    ]);
    const zip = {names:[...files.keys()],read:async name=>new TextEncoder().encode(JSON.stringify(files.get(name)))};
    assert.deepEqual(await bitmapProviders(zip),[a,b]);
});

test('Ctrl+S and Cmd+S save JSON without claiming unrelated shortcuts', () => {
    assert.equal(isSaveShortcut({key:'s',ctrlKey:true}),true);
    assert.equal(isSaveShortcut({key:'S',metaKey:true}),true);
    assert.equal(isSaveShortcut({key:'s'}),false);
    assert.equal(isSaveShortcut({key:'s',ctrlKey:true,shiftKey:true}),false);
    assert.equal(isSaveShortcut({key:'s',ctrlKey:true,altKey:true}),false);
    assert.equal(isSaveShortcut({key:'Enter',ctrlKey:true}),false);
});

test('Minecraft theme fonts load independently with a real runtime font fixture', async t => {
    const { validThemeFont, themeFonts, themeFontBase, fetchThemeFonts } = await import('../web/runtime-assets.js');
    const { readFile } = await import('node:fs/promises');
    const fixture = process.env.JSONUI_TEST_THEME_FONT || '/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf';
    let bytes;
    try { bytes = new Uint8Array(await readFile(fixture)); }
    catch (error) { if (process.env.JSONUI_TEST_THEME_FONT) throw error; t.skip('system TrueType fixture unavailable'); return; }
    assert.equal(validThemeFont(bytes), true);
    assert.equal(validThemeFont(bytes.slice(0, 32)), false);
    const damaged = bytes.slice(); damaged[0] = 0xff;
    assert.equal(validThemeFont(damaged), false);
    const badTable = bytes.slice(); new DataView(badTable.buffer).setUint32(20, 0xffffffff);
    assert.equal(validThemeFont(badTable), false);
    const fetched = [], written = [];
    const result = await fetchThemeFonts({
        hasFont: font => font.name === 'MinecraftFive-Regular.ttf',
        fetchAsset: async url => {
            fetched.push(url);
            if (url.endsWith('MinecraftSeven.ttf')) throw Error('offline');
            return {arrayBuffer: async () => bytes.buffer};
        },
        writeFont: async (font, data) => { assert.equal(validThemeFont(data), true); written.push(font.name); }
    });
    assert.deepEqual(themeFonts.map(font => font.name), ['MinecraftTen.ttf', 'MinecraftSeven.ttf', 'MinecraftFive-Regular.ttf']);
    assert.deepEqual(fetched, [themeFontBase + 'MinecraftTen.ttf', themeFontBase + 'MinecraftSeven.ttf']);
    assert.deepEqual(written, ['MinecraftTen.ttf']);
    assert.deepEqual(result.map(item => item.status), ['fulfilled', 'rejected', 'fulfilled']);
});
