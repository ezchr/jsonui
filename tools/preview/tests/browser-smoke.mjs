// Run against the actual assembled site before GitHub Pages deployment.
import { chromium } from 'playwright';
import assert from 'node:assert/strict';
import { createServer } from 'node:http';
import { readFile } from 'node:fs/promises';
import { extname, resolve, sep } from 'node:path';
import { runtimeAssetFixtures } from './browser-assets.mjs';
import { observeBrowser, waitPreview, previewDiagnostics } from './browser-checks.mjs';

const root = resolve(process.argv[2] || 'build-web/site');
const fixtures = await runtimeAssetFixtures();
const mime = { '.html': 'text/html', '.js': 'text/javascript', '.css': 'text/css', '.wasm': 'application/wasm', '.json': 'application/json', '.zip': 'application/zip', '.ttf': 'font/ttf' };
const server = createServer(async (request, response) => {
    try {
        const pathname = decodeURIComponent(new URL(request.url, 'http://localhost').pathname);
        const file = resolve(root, '.' + (pathname === '/' ? '/index.html' : pathname));
        if (!file.startsWith(root + sep)) throw Error('invalid path');
        const data = await readFile(file);
        response.writeHead(200, { 'Content-Type': mime[extname(file)] || 'application/octet-stream', 'Cache-Control': 'no-store' });
        response.end(data);
    } catch {
        response.writeHead(404); response.end();
    }
});
await new Promise(resolve => server.listen(0, '127.0.0.1', resolve));
const origin = `http://127.0.0.1:${server.address().port}`;
let browser;
try {
    browser = await chromium.launch({ args: ['--no-sandbox'], ...(process.env.CHROME_PATH ? { executablePath: process.env.CHROME_PATH } : {}) });
    const errors = [];
    async function open(options = {}, assets = {}) {
        const context = await browser.newContext(options);
        const requested = await fixtures.route(context, origin, assets);
        const page = await context.newPage();
        const messages = observeBrowser(page, origin, errors);
        page.setDefaultTimeout(90000);
        return { context, page, messages, requested };
    }
    const desktop = await open({ viewport: { width: 1440, height: 900 } });
    await desktop.page.goto(origin);
    await waitPreview(desktop.page, desktop.messages, 'Desktop startup', { entry: 'preview.main', draws: 1, glyphs: 1 });
    await waitPreview(desktop.page, desktop.messages, 'Vanilla and Monaco startup', { entry: 'preview.main', templates: 1001, editor: 'Monaco', draws: 1, glyphs: 1 });
    assert.ok(await desktop.page.locator('.monaco-editor').count());
    // Exercise the large real document rather than a small synthetic JSON string.
    await desktop.page.waitForFunction(() => document.getElementById('font-state').textContent.includes('Minecraft Bedrock bitmap'));
    assert.ok(desktop.requested.has('font/default8.png'));
    assert.ok(desktop.requested.has('ui/_ui_defs.json'));
    // Ctrl+S in Monaco must download JSON, not the page.
    await desktop.page.locator('.monaco-editor textarea.inputarea').focus();
    const saved = desktop.page.waitForEvent('download');
    await desktop.page.keyboard.press('Control+s');
    const json = await saved;
    assert.match(json.suggestedFilename(), /\.json$/);
    assert.match(await readFile(await json.path(), 'utf8'), /Hello, JSON UI!/);
    const hud = await fixtures.hud();
    assert.ok(hud.length > 65536);
    await desktop.page.locator('#open-json').setInputFiles({ name: 'hud_screen.json', mimeType: 'application/json', buffer: Buffer.from(hud) });
    // The remote fixture is UI-only and this test deliberately blocks the texture
    // CDN. Validate native layout commands and a completed raster pass rather
    // than requiring three textures to be present in the offline framebuffer.
    await waitPreview(desktop.page, desktop.messages, 'Large HUD document', { entry: 'hud.hud_screen', commands: 1, rendered: true });
    await desktop.context.close();
    console.log('Desktop: real WASM boot, Monaco, runtime templates, runtime font, Ctrl+S, and large HUD compilation passed');

    const mobile = await open({ viewport: { width: 390, height: 844 }, deviceScaleFactor: 3, isMobile: true, hasTouch: true }, { java: true });
    await mobile.page.goto(origin);
    await waitPreview(mobile.page, mobile.messages, 'Mobile startup', { entry: 'preview.main' });
    await mobile.page.locator('button[data-panel="preview"]').click();
    await waitPreview(mobile.page, mobile.messages, 'Mobile rasterizer', { entry: 'preview.main', draws: 1, glyphs: 1 });
    await mobile.page.waitForFunction(() => document.getElementById('font-state').textContent.includes('Minecraft Java bitmap'));
    assert.ok(mobile.requested.has('java-client.jar'));
    assert.equal(await mobile.page.locator('#editor-engine').textContent(), 'Touch editor');
    assert.equal(await mobile.page.locator('#stage').getAttribute('data-renderer'), 'software');
    await mobile.context.close();
    console.log('Mobile: starter document and touch canvas rendering passed');

    const broken = await open({ viewport: { width: 390, height: 844 }, isMobile: true, hasTouch: true });
    // Recreate the previous ABI mismatch; source editing must survive it.
    await broken.page.route('**/jsonui-preview.js', route => route.fulfill({ contentType: 'text/javascript', body: 'export default async () => ({ _malloc() {}, _free() {}, ccall() {} });' }));
    await broken.page.goto(origin);
    await broken.page.waitForFunction(() => document.getElementById('compile-state').textContent.includes('missing stringToUTF8'));
    assert.match(await broken.page.locator('#source').inputValue(), /Hello, JSON UI!/);
    const source = '{"namespace":"recovery","main":{"type":"screen"}}';
    await broken.page.locator('#source').fill(source);
    assert.equal(await broken.page.locator('#source').inputValue(), source);
    const downloadPromise = broken.page.waitForEvent('download');
    await broken.page.locator('#source').focus();
    await broken.page.keyboard.press('Control+s');
    const download = await downloadPromise;
    assert.equal(await readFile(await download.path(), 'utf8'), source);
    await broken.context.close();
    // Exercise the exact missing-heap regression separately from the UTF-8 ABI.
    const missingHeap = await open({ viewport: { width: 390, height: 844 }, isMobile: true, hasTouch: true });
    await missingHeap.page.route('**/jsonui-preview.js', route => route.fulfill({ contentType: 'text/javascript', body: 'export default async () => ({ _malloc() {}, _free() {}, ccall() {}, stringToUTF8() {} });' }));
    await missingHeap.page.goto(origin);
    try {
        await missingHeap.page.waitForFunction(() => document.getElementById('compile-state').textContent.includes('requires the HEAPU8 runtime export'));
        assert.match(await missingHeap.page.locator('#source').inputValue(), /Hello, JSON UI!/);
    } catch (error) {
        throw Error(`Missing heap ABI recovery: ${error.message}\n${await previewDiagnostics(missingHeap.page, missingHeap.messages)}`, { cause: error });
    }
    await missingHeap.context.close();
    console.log('Recovery: incompatible WASM reports actionable error; source editing and download still work');
    assert.deepEqual(errors, [], `Uncaught browser errors: ${errors.join('; ')}`);
} finally {
    await browser?.close();
    await new Promise(resolve => server.close(resolve));
}
