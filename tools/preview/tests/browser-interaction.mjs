// Drives the assembled editor like a user: typing and caret keys in an edit box, wheel and
// thumb-drag scrolling, and slider dragging, all through the WASM engine and CPU rasterizer.
import { chromium } from 'playwright';
import assert from 'node:assert/strict';
import { createServer } from 'node:http';
import { readFile } from 'node:fs/promises';
import { extname, resolve, sep } from 'node:path';
import { observeBrowser, waitPreview, previewDiagnostics } from './browser-checks.mjs';
import { runtimeAssetFixtures } from './browser-assets.mjs';

const root = resolve(process.argv[2] || 'build-web/site');
const shot = process.argv[3];
const mime = { '.html': 'text/html', '.js': 'text/javascript', '.css': 'text/css', '.wasm': 'application/wasm', '.json': 'application/json', '.zip': 'application/zip' };
const server = createServer(async (request, response) => {
    try {
        const pathname = decodeURIComponent(new URL(request.url, 'http://localhost').pathname);
        const file = resolve(root, '.' + (pathname === '/' ? '/index.html' : pathname));
        if (!file.startsWith(root + sep)) throw Error('invalid path');
        const data = await readFile(file);
        response.writeHead(200, { 'Content-Type': mime[extname(file)] || 'application/octet-stream' });
        response.end(data);
    } catch { response.writeHead(404); response.end(); }
});
await new Promise(r => server.listen(0, '127.0.0.1', r));
const origin = `http://127.0.0.1:${server.address().port}`;
const doc = {
    namespace: 'interact',
    main: {
        type: 'screen', controls: [
            { box: { type: 'edit_box', size: [120, 14], offset: [10, 10], anchor_from: 'top_left', anchor_to: 'top_left',
                text_control: 'label', place_holder_control: 'hint', max_length: 20, controls: [
                    { label: { type: 'label', size: ['100%', '100%'], color: [1, 1, 1] } },
                    { hint: { type: 'label', text: 'Type here', size: ['100%', '100%'], color: [0.6, 0.6, 0.6] } }] } },
            { scroller: { type: 'scroll_view', size: [100, 60], offset: [10, 40], anchor_from: 'top_left', anchor_to: 'top_left',
                scroll_speed: 10, scroll_view_port: 'vp', scroll_content: 'rows', scrollbar_track: 'rail', scrollbar_box: 'thumb', controls: [
                    { vp: { type: 'panel', size: [90, 60], anchor_from: 'top_left', anchor_to: 'top_left', controls: [
                        { rows: { type: 'stack_panel', size: [90, '100%c'], anchor_from: 'top_left', anchor_to: 'top_left',
                            controls: Array.from({ length: 12 }, (_, i) => ({ [`row${i}`]: { type: 'label', text: `Row ${i}`, size: [90, 12] } })) } }] } },
                    { rail: { type: 'scroll_track', size: [8, 60], offset: [92, 0], anchor_from: 'top_left', anchor_to: 'top_left' } },
                    { thumb: { type: 'scrollbar_box', size: [8, 10], offset: [92, 0], anchor_from: 'top_left', anchor_to: 'top_left' } }] } },
            { volume: { type: 'slider', size: [100, 10], offset: [10, 110], anchor_from: 'top_left', anchor_to: 'top_left',
                slider_steps: 11, slider_box_control: 'knob', property_bag: { '#slider_value': 0 },
                controls: [{ knob: { type: 'slider_box', size: [6, 10] } }] } }
        ]
    }
};
let browser, page, messages = [];
try {
    browser = await chromium.launch({ args: ['--no-sandbox'], ...(process.env.CHROME_PATH ? { executablePath: process.env.CHROME_PATH } : {}) });
    const context = await browser.newContext({ viewport: { width: 1440, height: 900 } });
    await (await runtimeAssetFixtures()).route(context, origin);
    page = await context.newPage();
    const errors = [];
    messages = observeBrowser(page, origin, errors);
    page.setDefaultTimeout(90000);
    await page.goto(origin);
    // Wait for runtime vanilla templates; importing them recompiles the document.
    await waitPreview(page, messages, 'Interaction test startup', { entry: 'preview.main', templates: 1001, glyphs: 1 });
    await page.locator('#open-json').setInputFiles({ name: 'interact.json', mimeType: 'application/json', buffer: Buffer.from(JSON.stringify(doc)) });
    await waitPreview(page, messages, 'Interaction test document', { entry: 'interact.main', glyphs: 1 });
    const surface = page.locator('#surface');
    const at = async (gx, gy) => {
        const box = await surface.boundingBox();
        const guiWidth = 960 / 2, guiHeight = 540 / 2;
        return [box.x + gx * box.width / guiWidth, box.y + gy * box.height / guiHeight];
    };
    const events = () => page.locator('#events').textContent();
    // Typing.
    await page.mouse.click(...await at(30, 17));
    await page.waitForFunction(() => document.getElementById('events').textContent.includes('select interact/main/box') ||
        document.getElementById('events').textContent.includes('select main/box'));
    await page.keyboard.type('Hello');
    await page.keyboard.press('ArrowLeft');
    await page.keyboard.press('Backspace');
    await page.keyboard.press('Shift+ArrowLeft');
    await page.keyboard.type('X');
    const labelText = () => page.evaluate(() => {
        const f = globalThis.jsonuiPreviewFrame();
        return f.draws.find(d => d.path.endsWith('/label'))?.text;
    });
    await page.waitForFunction(() => globalThis.jsonuiPreviewFrame()?.draws.find(d => d.path.endsWith('/label'))?.text === 'HeXo');
    assert.equal(await labelText(), 'HeXo');
    let log = await events();
    await page.keyboard.press('Escape');
    assert.match(await events(), /deselect/);
    // Wheel scrolling: 2 notches × scroll_speed 10.
    await page.mouse.move(...await at(40, 60));
    await page.mouse.wheel(0, 200);
    await page.waitForFunction(() => document.getElementById('events').textContent.includes('scroll'));
    // Thumb drag scrolling.
    await page.mouse.move(...await at(106, 46));
    await page.mouse.down();
    await page.mouse.move(...await at(106, 95), { steps: 5 });
    await page.mouse.up();
    assert.match(await events(), /#scroll_offset/);
    // Slider drag.
    await page.mouse.move(...await at(12, 115));
    await page.mouse.down();
    await page.mouse.move(...await at(108, 115), { steps: 5 });
    await page.mouse.up();
    log = await events();
    assert.match(log, /#slider_value = 10/, log);
    if (shot) await page.locator('#stage').screenshot({ path: shot });
    assert.deepEqual(errors, [], errors.join('; '));
    console.log('Interaction: typing, caret editing, selection, wheel and thumb scrolling, slider drag passed');
} catch (error) {
    if (page) console.error(await previewDiagnostics(page, messages));
    throw error;
} finally {
    await browser?.close();
    await new Promise(r => server.close(r));
}
