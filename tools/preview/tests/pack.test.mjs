import test from 'node:test';
import assert from 'node:assert/strict';
import { readFile } from 'node:fs/promises';
import { packEntries, validRelative, previewRaster, caseIndex, casePath } from '../web/pack-import.js';
import { zipReader } from '../web/zip.js';
import { parseJsonc, hostPayload, documentDefinitions, platformForProfile } from '../web/preview-data.js';
const paths = (names, name) => packEntries(names.map(name => ({name})), name).map(e => e.path);
test('UI-only, nested UI-only and full pack roots resolve correctly', () => {
    assert.deepEqual(paths(['_ui_defs.json','common.json','sub/test.json'], 'ui.zip'), ['ui/_ui_defs.json','ui/common.json','ui/sub/test.json']);
    assert.deepEqual(paths(['pack/ui/_ui_defs.json','pack/ui/common.json','pack/font/default8.png']), ['ui/_ui_defs.json','ui/common.json','font/default8.png']);
    assert.deepEqual(paths(['pack/manifest.json','pack/ui/common.json','pack/textures/ui/a.png']), ['manifest.json','ui/common.json','textures/ui/a.png']);
    assert.deepEqual(paths(['ui/common.json','ui/another.json']), ['ui/common.json','ui/another.json']);
    assert.equal(validRelative('../unsafe.json'), false);
    assert.equal(validRelative('ui\\unsafe.json'), false);
});
test('case-only path resolution is unique and exact paths take priority', () => {
    const set = new Set(['ui/persona_SDL.json','a/B.png','a/b.png']);
    const index = caseIndex(set);
    assert.equal(casePath(set,index,'ui/persona_sdl.json'), 'ui/persona_SDL.json');
    assert.equal(casePath(set,index,'a/B.png'), 'a/B.png');
    assert.equal(casePath(set,index,'A/B.PNG'), null);
});
test('packed UI archive locates the resource root and retains native archive paths', () => {
    assert.deepEqual(paths([
        'outer/vanilla/__brarchive/ui.brarchive',
        'outer/vanilla/__brarchive/ui/section.brarchive',
        'outer/vanilla/__brarchive/textures/ui.brarchive',
        'outer/vanilla/__brarchive/texts.brarchive',
        'outer/vanilla/texture_backwards_compatibility_mapping.json',
        'outer/vanilla/__brarchive/other.brarchive',
        'outer/vanilla/__brarchive/textures/../unsafe.brarchive',
        'outer/other/ui/screen.json',
    ]), [
        '__brarchive/ui.brarchive',
        '__brarchive/ui/section.brarchive',
        '__brarchive/textures/ui.brarchive',
        '__brarchive/texts.brarchive',
        'texture_backwards_compatibility_mapping.json',
    ]);
});
test('physical preview resolution retains logical viewport and DPR', () => {
    assert.deepEqual(previewRaster(960,540,480,300,2), {width:960,height:540,cssWidth:480,cssHeight:270,scale:1});
    assert.deepEqual(previewRaster(960,540,960,540,1), {width:960,height:540,cssWidth:960,cssHeight:540,scale:1});
});
test('JSONC metadata preserves literal slashes and exposes inherited controls', () => {
    assert.deepEqual(parseJsonc('\uFEFF{/*a*/"url":"https://foo", //b\n "a":[1,],}'), {url:'https://foo', a:[1]});
    assert.deepEqual(documentDefinitions('"panel@common.panel": {"type":"panel"}', 'sample'), ['sample.panel']);
    const data = JSON.parse(hostPayload('{"$desktop_screen":false,"#title":"Example",}'));
    assert.equal(data.$desktop_screen,false);
    assert.equal(data.$pocket_screen,undefined);
    assert.equal(data['#title'],'Example');
});
test('external Bedrock archive imports and its registry resolves', { skip: !process.env.JSONUI_CORPUS_ZIP }, async () => {
    const zip = zipReader(new Uint8Array(await readFile(process.env.JSONUI_CORPUS_ZIP)));
    const files = packEntries(zip.names.filter(name => !name.endsWith('/')).map(name => ({name, size:zip.size(name)})), 'ui.zip');
    assert.ok(files.length > 190);
    const byPath = new Map(files.map(e => [e.path,e.name]));
    const decoder = new TextDecoder();
    const registry = parseJsonc(decoder.decode(await zip.read(byPath.get('ui/_ui_defs.json'))));
    const set = new Set(byPath.keys()), index = caseIndex(set);
    for (const name of registry.ui_defs) assert.ok(casePath(set,index,name), name);
    let parsed=0;
    for(const file of files.filter(e=>e.path.endsWith('.json'))) {
        parseJsonc(decoder.decode(await zip.read(file.name))); parsed++;
    }
    assert.ok(parsed > 190);
    console.log(`Imported ${files.length} files, parsed ${parsed} JSONC documents, resolved ${registry.ui_defs.length} registry entries`);
});

test('phone profile and DPR scaling', () => {
    assert.equal(platformForProfile('pocket'), 'pocket_phone');
    assert.equal(platformForProfile('desktop'), 'windows_desktop');
    assert.equal(platformForProfile('console'), 'xbox');
    assert.equal(JSON.parse(hostPayload('{"#title":"mobile"}'))['#title'], 'mobile');
    assert.deepEqual(previewRaster(720,1280,360,640,2,2,true), {width:720,height:1280,cssWidth:360,cssHeight:640,scale:2});
    const low = previewRaster(4096,4096,4000,4000,3,1,false,2048);
    assert.ok(low.width<=2048&&low.height<=2048);
});
