import { zipReader } from './zip.js';
import { createEditor } from './editor.js';
import { bedrockSheetIndex } from './fonts.js';
import { createMonacoEditor } from './monaco-editor.js';
import { packEntries, validRelative, previewRaster, caseIndex, casePath } from './pack-import.js';
import { hostPayload, platformForProfile } from './preview-data.js';
import { createWasmBridge, createFrameReader } from './wasm-bridge.js';
import { runtimeFontPlan, fontResourcePath, needsMinecraftBitmap, bitmapProviders, javaFontVersion, javaFontCache, notoFontUrl, fetchThemeFonts, isSaveShortcut } from './runtime-assets.js';
const $ = id => document.getElementById(id);
const surface = $('surface');
const stage = $('stage');
const touchDevice = matchMedia('(pointer: coarse)').matches;
const nativeEditor = touchDevice;
const lowMemoryDevice = touchDevice || (navigator.deviceMemory && navigator.deviceMemory <= 4);
const ctx = surface.getContext('2d', { willReadFrequently: true });
const status = message => $('status').textContent = message;
const setText = (id, value) => { const el = $(id); if (el.textContent !== value) el.textContent = value; };
const diag = message => setText('diagnostics', String(message));
let module, fs, bridge, readFrame;
let engineStopped = true, engineStarting = true;
let engineError = 'WebAssembly is starting';
const call = (...args) => {
    if (engineStopped || !bridge) throw Error(engineError);
    return bridge(...args);
};
function setAssetControls(enabled) {
    for (const id of ['asset-retry', 'font-files', 'texture-files', 'folder', 'archive', 'vanilla', 'fonts', 'demo'])
        $(id).disabled = !enabled;
}
function stopEngine(error) {
    engineStopped = true;
    engineStarting = false;
    engineError = error?.message || String(error);
    runtimeError = engineError;
    playing = false;
    dirty = false;
    setAssetControls(false);
    setCompileState(engineError, 'error');
    status('Engine unavailable · source is still editable');
    assetStatus('Engine unavailable · download edits before reloading');
    $('empty').textContent = `${engineError} Download your source before reloading the page.`;
    $('empty').hidden = false;
    stage.dataset.renderState = 'error';
    setRenderer('software', 'Engine unavailable');
    updateDiagnostics();
    console.error('JSON UI engine:', error);
}
const fail = () => {
    throw Error(call('error', 'string') || 'jsonui operation failed');
};
const bitmapCache = new Map();
const pending = new Map();
const downloads = new Map();
let fontFallbackTask, assetPreparationTask, themeFontTask;
let fontFaces = [];
let fontDescription = 'Built-in fallback bitmap font';
let currentPlatform = '';
let manifest, assetPaths = new Set(), assetCase = new Map(), roots = [], definitionRoots = [], definitions = [];
let playing = true, dirty = true, selected = '', busy = false;
let indexTask, vanillaTask;
const uiFiles = new Map();
let virtualWidth = 960, virtualHeight = 540;
const localTextures = new Set();
let lastDpr = window.devicePixelRatio || 1;
let lastTime = 0, frame = null, serial = 0;
let documentName = 'New document', sourceDirty = false, compileTimer = 0, compileError = '', runtimeError = '';
let packDiagnostics = [], assetDiagnostics = [];
let manuallySelected = '';
let currentNamespace = '';
let editingNow = false, lastBlink = 0;
const remoteFailures = new Set();
const packNames = new Map([['/demo', 'Example'], ['/vanilla', 'Vanilla'], ['/custom', 'Custom textures']]);
const assetStatus = message => $('asset-state').textContent = message;
let sourceEditor = createEditor({
    textarea: $('source'),
    highlight: $('highlight'),
    lines: $('line-numbers'),
    cursor: $('cursor-position'),
    native: nativeEditor,
    onChange: () => {
        sourceDirty = true;
        scheduleCompile();
    }
});
const events = [];
const phaseNames = ['press', 'release', 'activate', 'cancel', 'focus', 'blur', 'text', 'scroll', 'change', 'hover enter', 'hover leave', 'select', 'deselect'];
function write(path, bytes) {
    if (!path.startsWith('/') || path.split('/').some(p => p === '..') || /[\\\0]/.test(path))
        throw Error('Unsafe pack path');
    fs.mkdirTree(path.slice(0, path.lastIndexOf('/')) || '/');
    fs.writeFile(path, bytes);
}
async function cachedFetch(url) {
    const cache = globalThis.caches ? await caches.open('jsonui-assets-v1').catch(() => null) : null;
    const cached = cache && await cache.match(url).catch(() => null);
    if (cached)
        return cached;
    const response = await fetch(url, { credentials: 'omit', signal: AbortSignal.timeout?.(30000) });
    if (!response.ok)
        throw Error(`${response.status}: ${url}`);
    if (cache)
        await cache.put(url, response.clone()).catch(() => { });
    return response;
}
function invalidate() {
    if (engineStopped) return;
    call('invalidate', null);
    dirty = true;
}
async function vanillaFile(path) {
    path = casePath(assetPaths, assetCase, path);
    if (!path)
        return false;
    if (downloads.has(path))
        return downloads.get(path);
    const task = (async () => {
        const url = `https://raw.githubusercontent.com/${manifest.repository}/${manifest.ref}/resource_pack/${path.split('/').map(encodeURIComponent).join('/')}`;
        const response = await cachedFetch(url);
        const bytes = new Uint8Array(await response.arrayBuffer());
        write(`/vanilla/${path}`, bytes);
        const canonical = fontResourcePath(path);
        if (canonical && canonical !== path) write(`/vanilla/${canonical}`, bytes);
        return true;
    })();
    downloads.set(path, task);
    try {
        return await task;
    }
    catch (e) {
        downloads.delete(path);
        throw e;
    }
}
async function ensureAssetIndex() {
    if (manifest)
        return manifest;
    if (!indexTask) {
        indexTask = (async () => {
            const response = await fetch('assets-manifest.json', { signal: AbortSignal.timeout?.(30000) });
            if (!response.ok)
                throw Error('Minecraft asset index is unavailable');
            const index = await response.json();
            if (!/^[a-f0-9]{40}$/.test(index.ref) || index.repository !== 'Mojang/bedrock-samples' || !Array.isArray(index.files))
                throw Error('Invalid asset manifest');
            assetPaths = new Set(index.files.filter(path => typeof path === 'string' && validRelative(path)));
            assetCase = caseIndex(assetPaths);
            manifest = index;
            remoteFailures.clear();
            filterTextures();
            invalidate();
            return manifest;
        })().catch(error => {
            indexTask = undefined;
            throw error;
        });
    }
    return indexTask;
}

async function fetchVanillaFiles(wanted, progress) {
    let next = 0, done = 0, failed = 0;
    await Promise.all(Array.from({ length: Math.min(8, wanted.length) }, async () => {
        while (next < wanted.length) {
            const path = wanted[next++];
            try {
                await vanillaFile(path);
            } catch (error) {
                console.warn(error);
                ++failed;
            }
            progress(++done, wanted.length);
        }
    }));
    return failed;
}

function hasPrimaryBitmap() {
    return !!fontAsset(['font/default8.png', 'font/default8.tga', 'texts/en_US/font/default8.png', 'texts/en_US/font/default8.tga']);
}

async function downloadThemeFonts() {
    if (themeFontTask) return themeFontTask;
    themeFontTask = (async () => {
        const results = await fetchThemeFonts({
            fetchAsset: cachedFetch,
            hasFont: font => fs.analyzePath(`/fonts/${font.name}`).exists,
            writeFont: (font, bytes) => {
                if (!engineStopped) write(`/fonts/${font.name}`, bytes);
            }
        });
        if (engineStopped) return;
        if (results.some(result => result.status === 'fulfilled' && result.value)) loadFonts();
        for (const result of results) if (result.status === 'rejected')
            assetDiagnostics.push(`Minecraft theme font: ${result.reason?.message || result.reason}`);
        updateDiagnostics();
    })().finally(() => { themeFontTask = undefined; });
    return themeFontTask;
}

// Optional font resources must never hold startup or template loading hostage.
// Fetch the primary bitmap first, then other pages/languages in the background.
async function prepareAssets() {
    if (assetPreparationTask) return assetPreparationTask;
    assetPreparationTask = (async () => {
        // Independent from the Bedrock index and Java client download, including on mobile.
        const theme = downloadThemeFonts();
        let plan = { primary: [], additional: [], language: [] }, failed = 0;
        try {
            await ensureAssetIndex();
            plan = runtimeFontPlan(assetPaths);
            failed += await fetchVanillaFiles(plan.primary, () => {});
            loadFonts();
        } catch (error) {
            assetDiagnostics.push(`Bedrock font index: ${error.message}`);
        }
        if (engineStopped) return;
        const fallback = needsMinecraftBitmap(hasPrimaryBitmap()) ? (async () => {
            assetStatus('Fetching Minecraft bitmap fonts...');
            try { await downloadFonts(); }
            catch (error) { assetDiagnostics.push(`Minecraft font download failed: ${error.message}`); }
        })() : Promise.resolve();
        const extra = (async () => {
            failed += await fetchVanillaFiles([...plan.additional, ...plan.language], (done, total) => {
                if (hasPrimaryBitmap()) assetStatus(`Loading additional fonts and text: ${done}/${total}`);
            });
            if (engineStopped) return;
            call('refresh_language', null);
            loadFonts();
            // Smooth faces are optional and downloaded, not embedded in WASM.
            if (!fontAsset(['font/smooth/smooth_00.png', 'font/smooth/smooth_00.tga'])) {
                try {
                    if (!fs.analyzePath('/fonts/NotoSans.ttf').exists)
                        write('/fonts/NotoSans.ttf', new Uint8Array(await (await cachedFetch(notoFontUrl)).arrayBuffer()));
                    loadFonts();
                } catch (error) { console.warn('Optional smooth font:', error); }
            }
        })();
        const results = await Promise.allSettled([fallback, extra, theme]);
        for (const result of results) if (result.status === 'rejected') assetDiagnostics.push(`Runtime font assets: ${result.reason?.message || result.reason}`);
        if (engineStopped) return;
        loadFonts();
        assetStatus(`${fontDescription} · textures loaded as needed${failed ? ` · ${failed} assets unavailable` : ''}`);
        updateDiagnostics();
    })().catch(error => {
        if (!engineStopped) {
            assetDiagnostics.push(`Runtime font assets: ${error.message}`);
            assetStatus(`${fontDescription} · optional assets unavailable`);
            updateDiagnostics();
        }
    }).finally(() => { assetPreparationTask = undefined; });
    return assetPreparationTask;
}

async function downloadVanilla() {
    if (!vanillaTask) {
        vanillaTask = (async () => {
            await ensureAssetIndex();
            const wanted = [...assetPaths].filter(path => path.startsWith('ui/') && path.endsWith('.json'));
            if (!wanted.length)
                throw Error('No vanilla UI definitions in the asset index');
            const failed = await fetchVanillaFiles(wanted, (done, total) =>
                status(`Loading vanilla UI templates: ${done}/${total}`));
            const available = wanted.filter(path => fs.analyzePath(`/vanilla/${path}`).exists);
            if (!available.length)
                throw Error('Vanilla UI templates could not be downloaded');
            uiFiles.set('/vanilla', available);
            if (!definitionRoots.includes('/vanilla'))
                definitionRoots.push('/vanilla');
            load();
            if (failed) {
                packDiagnostics.push(`${failed} vanilla UI downloads failed. Use Reload or import your UI ZIP.`);
                updateDiagnostics();
            }
        })().finally(() => { vanillaTask = undefined; });
    }
    return vanillaTask;
}

let textureNames = [];
function textureReferences() {
    const references = new Set(localTextures);
    for (const path of assetPaths) {
        if (/^textures\/.*\.(png|tga)$/i.test(path))
            references.add(path.replace(/\.(png|tga)$/i, ''));
    }
    textureNames = [...references].sort();
    return textureNames;
}

function filterTextures() {
    const query = $('texture-search').value.trim().toLowerCase();
    const list = $('textures');
    const previous = list.value;
    const matches = textureReferences().filter(path => path.toLowerCase().includes(query)).sort();
    const shown = matches.slice(0, 2000);
    const fragment = document.createDocumentFragment();
    for (const path of shown) {
        const option = document.createElement('option');
        option.value = path;
        option.textContent = path;
        fragment.append(option);
    }
    list.replaceChildren(fragment);
    if (shown.includes(previous))
        list.value = previous;
    else if (shown.length)
        list.selectedIndex = 0;
    $('insert-texture').disabled = !list.value;
    $('texture-count').textContent = matches.length > shown.length ?
        `${shown.length} of ${matches.length} matches · refine search` : `${matches.length} textures`;
}

async function addTextures(files) {
    for (const file of files) {
        if (!validRelative(file.name) || file.name.includes('/') || !/\.(png|tga|json)$/i.test(file.name))
            continue;
        if (file.size > 32 * 1024 * 1024)
            throw Error(`Texture ${file.name} exceeds 32 MiB`);
        const path = `textures/custom/${file.name}`;
        const destination = `/custom/${path}`;
        write(destination, new Uint8Array(await file.arrayBuffer()));
        const cached = bitmapCache.get(destination);
        if (cached?.close)
            cached.close();
        bitmapCache.delete(destination);
        if (/\.(png|tga)$/i.test(path))
            localTextures.add(path.replace(/\.(png|tga)$/i, ''));
    }
    remoteFailures.clear();
    filterTextures();
    invalidate();
}

async function addPack(entries, name) {
    const pack = `/packs/${++serial}`;
    const files = packEntries(entries, name);
    if (!files.length)
        throw Error('No supported UI or resource-pack files found');
    let total = 0;
    let count = 0;
    let hasUiArchive = false;
    const textures = [], documents = [];
    for (const entry of files) {
        const relative = entry.path;
        if (entry.size > 32 * 1024 * 1024)
            throw Error(`Pack file ${relative} exceeds 32 MiB`);
        if (Number.isFinite(entry.size) && total + entry.size > 256 * 1024 * 1024)
            throw Error('Pack exceeds the 256 MiB preview limit');
        const data = await entry.read();
        total += data.length;
        if (total > 256 * 1024 * 1024)
            throw Error('Pack exceeds the 256 MiB preview limit');
        write(`${pack}/${relative}`, data);
        const canonical = fontResourcePath(relative);
        if (canonical && canonical !== relative) write(`${pack}/${canonical}`, data);
        if (/^ui\/.*\.json$/i.test(relative))
            documents.push(relative);
        hasUiArchive ||= relative === '__brarchive/ui.brarchive' || relative.startsWith('__brarchive/ui/');
        if (/^textures\/.*\.(png|tga)$/i.test(relative))
            textures.push(relative.replace(/\.(png|tga)$/i, ''));
        if (++count % 50 === 0)
            status(`Importing ${name}: ${count}/${files.length} files`);
    }
    roots.splice(1, 0, pack);
    if (documents.length || hasUiArchive) {
        definitionRoots.unshift(pack);
        uiFiles.set(pack, documents.sort());
    }
    packNames.set(pack, name);
    try {
        load();
        for (const texture of textures)
            localTextures.add(texture);
        remoteFailures.clear();
        filterTextures();
    } catch (error) {
        roots = roots.filter(root => root !== pack);
        definitionRoots = definitionRoots.filter(root => root !== pack);
        packNames.delete(pack);
        uiFiles.delete(pack);
        load();
        throw error;
    }
}

async function openFolder(files) {
    if (!files.length)
        return;
    const name = files[0].webkitRelativePath.split('/')[0] || 'Folder';
    const entries = Array.from(files, file => ({
        name: file.webkitRelativePath.split('/').slice(1).join('/'),
        size: file.size,
        read: async () => new Uint8Array(await file.arrayBuffer())
    }));
    await addPack(entries, name);
}

async function openArchive(file) {
    if (!file)
        return;
    if (file.size > 256 * 1024 * 1024)
        throw Error('Archive exceeds the 256 MiB preview limit');
    const zip = zipReader(new Uint8Array(await file.arrayBuffer()));
    await addPack(zip.names.filter(name => !name.endsWith('/')).map(name => ({
        name,
        size: zip.size(name),
        read: () => zip.read(name)
    })), file.name);
}

function setCompileState(message, state) {
    const el = $('compile-state');
    el.textContent = message;
    el.title = message;
    el.dataset.state = state;
}

function updateDiagnostics() {
    const messages = [];
    if (compileError)
        messages.push(`Editor: ${compileError}`);
    if (runtimeError)
        messages.push(`Renderer: ${runtimeError}`);
    if (frame?.missing?.length)
        messages.push('Missing definitions:\n' + frame.missing.slice(0, 60).join('\n'));
    if (frame?.unresolved?.length)
        messages.push('Unresolved variables:\n' + frame.unresolved.slice(0, 60).join('\n'));
    if (packDiagnostics.length)
        messages.push('Resource packs:\n' + packDiagnostics.slice(0, 40).join('\n'));
    if (assetDiagnostics.length)
        messages.push('Runtime assets:\n' + assetDiagnostics.slice(-20).join('\n'));
    if (remoteFailures.size)
        messages.push('Unavailable textures:\n' + [...remoteFailures].slice(0, 40).join('\n'));
    diag(messages.join('\n\n') || 'No errors.');
}

function setEntries(choices, name) {
    $('entry').replaceChildren(...choices.map(choice => {
        const option = document.createElement('option');
        option.value = choice;
        option.textContent = choice;
        return option;
    }));
    $('entry').value = name;
}

function compileDocument(preferred = '') {
    clearTimeout(compileTimer);
    if (engineStopped) {
        setCompileState(engineStarting ? 'Waiting for WebAssembly...' : engineError, engineStarting ? 'pending' : 'error');
        return false;
    }
    let raw;
    try {
        syncPlatform();
        raw = call('compile', 'string', ['string', 'string', 'string', 'string'],
            [sourceEditor.value, preferred || manuallySelected, hostPayload($('bindings').value), $('fragment-scope').value.trim()]);
    } catch (error) {
        compileError = error.message;
        setCompileState(compileError, 'error');
        updateDiagnostics();
        return false;
    }
    if (!raw) {
        compileError = call('error', 'string') || 'JSON UI compilation failed';
        setCompileState(compileError, 'error');
        updateDiagnostics();
        return false;
    }
    const result = JSON.parse(raw);
    if (currentNamespace !== result.namespace) manuallySelected = '';
    currentNamespace = result.namespace;
    selected = result.selected;
    if (manuallySelected && !result.definitions.includes(manuallySelected)) manuallySelected = '';
    $('fragment-scope').value = result.namespace;
    setEntries(result.definitions, selected);
    compileError = '';
    runtimeError = '';
    setCompileState(`Compiled ${selected}`, 'ok');
    stage.dataset.renderState = 'pending';
    $('empty').hidden = true;
    events.length = 0;
    $('events').textContent = '';
    dirty = true;
    updateDiagnostics();
    return true;
}

function scheduleCompile() {
    clearTimeout(compileTimer);
    if (engineStopped) {
        setCompileState(engineStarting ? 'Waiting for WebAssembly...' : engineError, engineStarting ? 'pending' : 'error');
        return;
    }
    setCompileState($('live').checked ? 'Waiting for edits...' : 'Unsaved changes · Run to preview', 'pending');
    if ($('live').checked && !busy)
        compileTimer = setTimeout(() => compileDocument(), 320);
}

function setDocument(text, name, preferred = '') {
    clearTimeout(compileTimer);
    manuallySelected = '';
    currentNamespace = '';
    documentName = name;
    $('document-name').textContent = name;
    $('document-name').title = name;
    sourceEditor.value = text;
    sourceDirty = false;
    $('fragment-scope').value = preferred.includes('.') ? preferred.split('.')[0] : 'preview';
    compileDocument(preferred);
}

// The native $variable profile ($desktop_screen, $touch, safe zones...) belongs to the engine.
function syncPlatform() {
    const next = platformForProfile($('host-profile').value);
    if (next === currentPlatform)
        return false;
    if (!call('platform', 'number', ['string'], [next]))
        throw Error(`Unknown platform ${next}`);
    currentPlatform = next;
    return true;
}

function load() {
    syncPlatform();
    const result = call('load', 'string', ['string'], [JSON.stringify({ ui: definitionRoots, assets: roots })]);
    if (!result)
        fail();
    const parsed = JSON.parse(result);
    definitions = parsed.definitions;
    packDiagnostics = parsed.diagnostics;
    $('packs').textContent = definitionRoots.length ? definitionRoots.map(root => packNames.get(root) || root).join(' · ') : 'No UI templates imported';
    $('control-count').textContent = definitions.length ? `${definitions.length} templates` : 'No templates imported';
    filter();
    filterUiFiles();
    $('namespaces').replaceChildren(...[...new Set(definitions.map(name => name.split('.')[0]))].map(name => {
        const option = document.createElement('option');
        option.value = name;
        return option;
    }));
    status(definitions.length ? `${definitions.length} templates loaded` : 'Standalone editor');
    loadFonts(false);
    if (sourceEditor.value.trim())
        compileDocument();
    updateDiagnostics();
}

function filter() {
    const query = $('search').value.trim().toLowerCase();
    const list = $('controls');
    const previous = list.value;
    const fragment = document.createDocumentFragment();
    for (const name of definitions) {
        if (!name.toLowerCase().includes(query))
            continue;
        const option = document.createElement('option');
        option.value = name;
        option.textContent = name;
        fragment.append(option);
    }
    list.replaceChildren(fragment);
    list.value = previous || selected;
    if (!list.value && list.options.length) list.selectedIndex = 0;
    $('open-template').disabled = $('insert-template').disabled = !list.value;
}

function filterUiFiles() {
    const query = $('file-search').value.trim().toLowerCase();
    const list = $('ui-files');
    const previous = list.value;
    const fragment = document.createDocumentFragment();
    let count = 0;
    for (const root of definitionRoots) {
        for (const path of uiFiles.get(root) || []) {
            if (path.endsWith('/_ui_defs.json') || path.endsWith('/_global_variables.json')) continue;
            const label = `${path} · ${packNames.get(root) || root}`;
            if (!label.toLowerCase().includes(query)) continue;
            const option = document.createElement('option');
            option.value = `${root}/${path}`;
            option.textContent = label;
            fragment.append(option);
            ++count;
        }
    }
    list.replaceChildren(fragment);
    list.value = previous;
    if (!list.value && list.options.length) list.selectedIndex = 0;
    $('open-ui-file').disabled = !list.value;
    $('file-count').textContent = `${count} UI files`;
}

function openUiFile() {
    const path = $('ui-files').value;
    if (path && confirmReplace()) setDocument(readText(path), path.split('/').pop());
}

function openDefinition(name) {
    if (!name)
        return;
    const source = call('definition', 'string', ['string'], [name]);
    if (!source)
        fail();
    setDocument(source, `${name} · effective definition`, name);
    $('controls').value = name;
}

function apply() {
    if (engineStopped) return compileDocument();
    if (!selected || $('compile-state').dataset.state === 'error' || $('compile-state').dataset.state === 'pending')
        return compileDocument();
    let payload;
    if (syncPlatform())
        return compileDocument();
    try { payload = hostPayload($('bindings').value); }
    catch (error) {
        compileError = error.message;
        setCompileState(compileError, 'error');
        updateDiagnostics();
        return false;
    }
    if (!call('bindings', 'number', ['string'], [payload])) {
        compileError = call('error', 'string') || 'Invalid host data';
        setCompileState(compileError, 'error');
        updateDiagnostics();
        return false;
    }
    compileError = '';
    setCompileState('Host data applied', 'ok');
    dirty = true;
    updateDiagnostics();
    return true;
}

async function image(path) {
    if (bitmapCache.has(path))
        return bitmapCache.get(path);
    if (pending.has(path))
        return pending.get(path);
    const promise = (async () => {
        const bytes = fs.readFile(path);
        if (/\.tga$/i.test(path))
            return decodeTga(bytes);
        return createImageBitmap(new Blob([bytes], { type: 'image/png' }));
    })();
    pending.set(path, promise);
    try {
        const img = await promise;
        bitmapCache.set(path, img);
        dirty = true;
        return img;
    }
    catch (e) {
        console.warn(path, e);
        bitmapCache.set(path, null);
        dirty = true;
        return null;
    }
    finally {
        pending.delete(path);
    }
}
function decodeTga(bytes) {
    const v = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength), w = v.getUint16(12, true), h = v.getUint16(14, true), bpp = bytes[16] / 8;
    if (!w || !h || w * h > 16777216 || ![3, 4].includes(bpp) || bytes[1] || bytes[2] !== 2)
        throw Error('Unsupported TGA encoding');
    const pixels = new Uint8ClampedArray(w * h * 4);
    let at = 18 + bytes[0];
    for (let y = 0; y < h; ++y)
        for (let x = 0; x < w; ++x) {
            const o = ((bytes[17] & 32 ? y : h - 1 - y) * w + (bytes[17] & 16 ? w - 1 - x : x)) * 4;
            if (at + bpp > bytes.length)
                throw Error('Truncated TGA');
            pixels[o] = bytes[at + 2];
            pixels[o + 1] = bytes[at + 1];
            pixels[o + 2] = bytes[at];
            pixels[o + 3] = bpp === 4 ? bytes[at + 3] : 255;
            at += bpp;
        }
    return createImageBitmap(new ImageData(pixels, w, h));
}
async function missingTexture(ref) {
    if (!manifest || !ref || !validRelative(ref) || ref.startsWith('#') || ref.startsWith('$') || remoteFailures.has(ref) || pending.has(`remote:${ref}`))
        return;
    const key = `remote:${ref}`;
    const candidates = /\.(png|tga)$/i.test(ref) ? [ref] : [`${ref}.png`, `${ref}.tga`];
    const path = candidates.map(p => casePath(assetPaths, assetCase, p)).find(Boolean);
    if (!path) {
        remoteFailures.add(ref);
        return;
    }
    if (downloads.has(path))
        return;
    const task = (async () => {
        await vanillaFile(path);
        await vanillaFile(path.replace(/\.[^.]+$/, '.json')).catch(() => {});
        invalidate();
    })();
    pending.set(key, task);
    try {
        await task;
    }
    catch (e) {
        remoteFailures.add(ref);
        console.warn(e);
        dirty = true;
    }
    finally {
        pending.delete(key);
    }
}
function findAsset(name) {
    for (const root of roots) {
        const path = `${root}/${name}`;
        if (fs.analyzePath(path).exists)
            return path;
    }
    return null;
}

function fontAsset(names) {
    for (const root of roots) {
        for (const name of names) {
            const path = `${root}/${name}`;
            if (fs.analyzePath(path).exists)
                return path;
        }
    }
    return null;
}

// Fonts are rendered by the engine from the asset roots (font/default8.png, glyph_XX.png,
// ascii_sga.png, font_metadata.json, emoticons.json, smooth/*, TrueType files).
function loadFonts(reload = true) {
    if (engineStopped) return fontDescription;
    const description = call(reload ? 'reload_fonts' : 'font_description', 'string') || fontDescription;
    // Fetch the actual registered faces and aliases only when the font repository changes.
    fontFaces = JSON.parse(call('font_faces', 'string'));

    const primary = fontAsset(['font/default8.png', 'font/default8.tga', 'texts/en_US/font/default8.png', 'texts/en_US/font/default8.tga']);
    fontDescription = primary?.startsWith('/vanilla/') ? `Minecraft Bedrock bitmap · ${description}` :
        primary?.startsWith('/javafont/') ? `Minecraft Java bitmap (Bedrock layout) · ${description}` :
        primary ? `Resource pack bitmap · ${description}` : description;
    $('font-state').textContent = fontDescription;
    $('font-state').title = fontDescription;
    dirty = true;
    return fontDescription;
}

async function pngBytes(canvasElement) {
    const blob = await new Promise(resolve => canvasElement.toBlob(resolve, 'image/png'));
    if (!blob) throw Error('PNG encoding failed');
    return new Uint8Array(await blob.arrayBuffer());
}

// Java Edition bitmap glyphs re-packed into Bedrock's default8 and glyph_00 sheets for the
// engine when no Bedrock font pages are available (only 8-texel cells are used).
async function downloadFonts() {
    if (fontFallbackTask)
        return fontFallbackTask;
    fontFallbackTask = (async () => {
        const cache = globalThis.caches ? await caches.open(javaFontCache).catch(() => null) : null;
        const key = name => new URL(`./runtime-font-cache/${name}`, location.href).href;
        const install = async (sheet, page0, unicode) => {
            if (engineStopped) return;
            write('/javafont/font/default8.png', sheet);
            write('/javafont/font/glyph_00.png', page0);
            if (unicode) write('/fonts/unifont.hex', unicode);
            loadFonts();
            invalidate();
        };
        if (cache) {
            const [sheet, page, unicode] = await Promise.all(['default8.png', 'glyph_00.png', 'unifont.hex'].map(name => cache.match(key(name)).catch(() => null)));
            if (sheet && page) {
                await install(new Uint8Array(await sheet.arrayBuffer()), new Uint8Array(await page.arrayBuffer()), unicode ? new Uint8Array(await unicode.arrayBuffer()) : null);
                return;
            }
        }
        const manifestResponse = await fetch('https://piston-meta.mojang.com/mc/game/version_manifest_v2.json', { credentials: 'omit', signal: AbortSignal.timeout?.(30000) });
        if (!manifestResponse.ok) throw Error(`Minecraft version manifest: ${manifestResponse.status}`);
        const manifest = await manifestResponse.json();
        // A known release keeps mobile downloads bounded and its bitmap layout stable.
        const entry = manifest.versions.find(version => version.id === javaFontVersion);
        if (!entry) throw Error(`Minecraft ${javaFontVersion} metadata unavailable`);
        const version = await (await cachedFetch(entry.url)).json();
        const client = version.downloads?.client;
        if (!client || !Number.isSafeInteger(client.size) || client.size < 1 || !/^[a-f0-9]{40}$/.test(client.sha1) || !/^https:\/\//.test(client.url))
            throw Error('Invalid Minecraft client metadata');
        if (client.size > 150 * 1024 * 1024)
            throw Error('Client download exceeds limit');
        const response = await fetch(client.url, { credentials: 'omit', signal: AbortSignal.timeout?.(120000) });
        if (!response.ok) throw Error(`Minecraft client download: ${response.status}`);
        const data = new Uint8Array(await response.arrayBuffer());
        if (data.length !== client.size) throw Error('Minecraft client download size mismatch');
        const digest = Array.from(new Uint8Array(await crypto.subtle.digest('SHA-1', data)), byte =>
            byte.toString(16).padStart(2, '0')).join('');
        if (digest !== client.sha1)
            throw Error('Client download checksum mismatch');
        const zip = zipReader(data);
        const providers = await bitmapProviders(zip);
        if (!providers.length) throw Error('Minecraft bitmap font definitions unavailable');
        const sheet = Object.assign(document.createElement('canvas'), { width: 128, height: 128 });
        const page0 = Object.assign(document.createElement('canvas'), { width: 128, height: 128 });
        const sheetContext = sheet.getContext('2d'), pageContext = page0.getContext('2d');
        const cells = bedrockSheetIndex();
        const placed = new Set(), placedPage = new Set();
        let glyphs = 0;
        for (const provider of providers) {
            if (provider.type !== 'bitmap' || !Array.isArray(provider.chars) || (provider.height || 8) !== 8 ||
                !/^minecraft:font\/[^/]+\.png$/.test(provider.file))
                continue;
            const name = `assets/minecraft/textures/${provider.file.slice('minecraft:'.length)}`;
            if (!zip.names.includes(name))
                continue;
            const bitmap = await createImageBitmap(new Blob([await zip.read(name)], { type: 'image/png' }));
            const rows = provider.chars.map(row => Array.from(row));
            const columns = rows[0]?.length || 0;
            if (!columns || rows.some(row => row.length !== columns) || bitmap.width / columns !== 8 || bitmap.height / rows.length !== 8) {
                bitmap.close();
                continue;
            }
            for (let r = 0; r < rows.length; ++r)
                for (let c = 0; c < columns; ++c) {
                    const char = rows[r][c];
                    if (char === '\0' || char === ' ') continue;
                    const cell = cells.get(char);
                    if (cell !== undefined && !placed.has(cell)) {
                        sheetContext.drawImage(bitmap, c * 8, r * 8, 8, 8, (cell % 16) * 8, Math.floor(cell / 16) * 8, 8, 8);
                        placed.add(cell);
                        ++glyphs;
                    }
                    const code = char.codePointAt(0);
                    if (code < 256 && !placedPage.has(code)) {
                        pageContext.drawImage(bitmap, c * 8, r * 8, 8, 8, (code % 16) * 8, Math.floor(code / 16) * 8, 8, 8);
                        placedPage.add(code);
                    }
                }
            bitmap.close();
        }
        if (glyphs < 94 || Array.from({ length: 94 }, (_, i) => cells.get(String.fromCharCode(i + 33))).some(cell => !placed.has(cell)))
            throw Error('Incomplete Minecraft ASCII glyph sheet');
        const sheetBytes = await pngBytes(sheet), pageBytes = await pngBytes(page0);
        let unicode = null;
        // Newer Java releases provide the original Unicode glyph data as a nested ZIP.
        const unicodeName = zip.names.find(name => /(?:^|\/)unifont_all_no_pua[^/]*\.zip$/i.test(name));
        if (unicodeName) {
            try {
                const unicodeZip = zipReader(await zip.read(unicodeName));
                const hex = unicodeZip.names.find(name => /\.hex$/i.test(name));
                if (hex) unicode = await unicodeZip.read(hex);
            } catch (error) { console.warn('Optional Minecraft Unicode font:', error); }
        }
        await install(sheetBytes, pageBytes, unicode);
        if (cache) {
            await Promise.all([['default8.png', sheetBytes], ['glyph_00.png', pageBytes], ['unifont.hex', unicode]].filter(([, bytes]) => bytes)
                .map(([name, bytes]) => cache.put(key(name), new Response(bytes)).catch(() => {})));
        }
    })().catch(error => {
        fontFallbackTask = undefined;
        throw error;
    });
    return fontFallbackTask;
}

function fitCanvas() {
    // A resize triggers a new raster pass at the physical display size, never a second resample.
    dirty = true;
}

function sizeCanvas(raster) {
    for (const target of [surface]) {
        target.style.width = `${raster.cssWidth}px`;
        target.style.height = `${raster.cssHeight}px`;
    }
}

function setRenderer(name, detail) {
    stage.dataset.renderer = name;
    setText('renderer', detail);
    if ($('renderer').title !== detail) $('renderer').title = detail;
}

function placeholder(node, label) {
    if (!$('guides').checked)
        return false;
    const [x, y, w, h] = node.bounds;
    if (w <= 0 || h <= 0)
        return false;
    ctx.save();
    ctx.fillStyle = '#53627c44';
    ctx.fillRect(x, y, w, h);
    ctx.strokeStyle = '#9ab9f5';
    ctx.lineWidth = .5;
    ctx.setLineDash([2, 2]);
    ctx.strokeRect(x + .25, y + .25, Math.max(0, w - .5), Math.max(0, h - .5));
    if (w >= 22 && h >= 9) {
        ctx.beginPath();
        ctx.rect(x, y, w, h);
        ctx.clip();
        ctx.fillStyle = '#b9c9e4';
        ctx.font = '6px monospace';
        ctx.textBaseline = 'top';
        ctx.fillText(label, x + 2, y + 2, Math.max(1, w - 4));
    }
    ctx.restore();
    return true;
}

function paint(scene, width, height, raster) {
    if (stage.clientWidth < 2 || stage.clientHeight < 2) return;
    virtualWidth = width;
    virtualHeight = height;
    if (surface.width !== raster.width || surface.height !== raster.height) {
        surface.width = raster.width;
        surface.height = raster.height;
    }
    sizeCanvas(raster);
    stage.dataset.pixelPerfect = $('pixel-perfect').checked ? 'true' : 'false';
    let loading = 0;
    for (const node of scene.draws) {
        if (node.kind === 'image' && node.texture && !node.file) {
            void missingTexture(node.texture);
            if (pending.has(`remote:${node.texture}`)) ++loading;
        }
    }
    // The engine rasterizes the frame (sprites, nine-slices, Bedrock text, carets) into WASM memory.
    const ptr = call('render', 'number', ['number', 'number', 'number', 'number', 'number'],
        [raster.width, raster.height, raster.scale, performance.now() / 1000, $('guides').checked ? 1 : 0]);
    if (!ptr)
        fail();
    const size = raster.width * raster.height * 4;
    const pixels = readFrame(ptr, size, false); // consumed synchronously before another WASM call
    ctx.setTransform(1, 0, 0, 1, 0, 0);
    ctx.globalAlpha = 1;
    ctx.putImageData(new ImageData(pixels, raster.width, raster.height), 0, 0);
    let placeholders = 0;
    if ($('guides').checked) {
        ctx.setTransform(raster.scale, 0, 0, raster.scale, 0, 0);
        for (const node of scene.draws)
            if ((node.kind === 'image' && !node.file) || node.kind === 'custom')
                if (placeholder(node, node.kind === 'custom' ? (node.properties.renderer || 'custom') : (node.texture || 'Unbound texture')))
                    ++placeholders;
    }
    const stats = JSON.parse(call('render_stats', 'string') || '{}');
    const drawn = (stats.images || 0) + (stats.labels || 0);
    setRenderer('software', 'jsonui CPU rasterizer · WebAssembly');
    const count = `${scene.control_count ?? 0} controls · ${drawn} draws · ${stats.glyphs || 0} glyphs`;
    setText('draw-count', placeholders ? `${count} · ${placeholders} guides` : count);
    setText('font-state', fontDescription);
    if ($('font-state').title !== fontDescription) $('font-state').title = fontDescription;
    const empty = $('empty');
    empty.hidden = drawn > 0 || placeholders > 0;
    if (!empty.hidden) {
        empty.textContent = loading ? 'Loading textures...' : scene.control_count ?
            'This control has no visible drawing commands. Try a screen, enable guides, or supply its host bindings.' :
            'No visible controls. Check the selected entry, inherited definitions and host data.';
    }
}

function tick(now) {
    requestAnimationFrame(tick);
    const dt = lastTime ? Math.min(.25, (now - lastTime) / 1000) : 0;
    lastTime = now;
    if (engineStopped || !selected || busy || stage.clientWidth < 2 || stage.clientHeight < 2 || document.hidden)
        return;
    const dpr = window.devicePixelRatio || 1;
    if (dpr !== lastDpr) { lastDpr = dpr; dirty = true; }
    if (editingNow && now - lastBlink > 250) {
        lastBlink = now;
        dirty = true;
    }
    if (!dirty && (!playing || !frame?.animating))
        return;
    dirty = false;
    try {
        const width = Math.floor(Math.max(64, Math.min(4096, Number($('width').value) || 960)));
        const height = Math.floor(Math.max(64, Math.min(4096, Number($('height').value) || 540)));
        const scale = Number($('scale').value) || 1;
        const raster = previewRaster(width, height, stage.clientWidth, stage.clientHeight, dpr, scale, $('pixel-perfect').checked, lowMemoryDevice ? 2048 : 4096);
        call('set_scale', null, ['number'], [raster.scale]);
        const raw = call('frame_compact', 'string', ['number', 'number', 'number'], [width / scale, height / scale, playing ? dt : 0]);
        if (!raw)
            fail();
        frame = JSON.parse(raw);
        paint(frame, width, height, raster);
        runtimeError = '';
        stage.dataset.renderState = 'ok';
        updateDiagnostics();
    } catch (error) {
        runtimeError = error.message;
        stage.dataset.renderState = 'error';
        updateDiagnostics();
        console.error(error);
    }
}

function inputResult(raw) {
    if (!raw)
        return;
    const batch = JSON.parse(raw);
    if (!batch.length)
        return;
    for (const event of batch) {
        const change = event.property ? ` ${event.property} = ${JSON.stringify(event.value)}` : '';
        events.push(`${phaseNames[event.phase]} ${event.path} ${event.action || ''}${change}`);
    }
    if (events.length > 60)
        events.splice(0, events.length - 60);
    $('events').textContent = events.join('\n');
    dirty = true;
}
function point(event) {
    const rect = surface.getBoundingClientRect();
    const scale = Number($('scale').value) || 1;
    return [(event.clientX - rect.left) * virtualWidth / Math.max(1, rect.width) / scale,
        (event.clientY - rect.top) * virtualHeight / Math.max(1, rect.height) / scale];
}
const editor = $('text-input');
const touchPointers = new Map();
let composing = false;
function syncTextFocus() {
    editingNow = !!call('text_focus', 'number');
    if (editingNow) {
        if (document.activeElement !== editor)
            editor.focus({ preventScroll: true });
    }
    else if (document.activeElement === editor) {
        stage.focus({ preventScroll: true });
    }
}
for (const [name, phase] of [['pointerdown', 0], ['pointerup', 1], ['pointercancel', 2],
    ['pointermove', 3], ['pointerleave', 4]]) {
    stage.addEventListener(name, event => {
        if (engineStopped || busy || !selected)
            return;
        if (phase === 0) {
            if (event.pointerType === 'touch') {
                const [x, y] = point(event);
                touchPointers.set(event.pointerId, { x, y, start: y, scrolling: false });
            }
            stage.focus({ preventScroll: true });
            try { stage.setPointerCapture(event.pointerId); } catch { /* capture may be unavailable */ }
        }
        const touch = touchPointers.get(event.pointerId);
        if (touch && phase === 3) {
            const [, y] = point(event);
            if (touch.scrolling || Math.abs(y - touch.start) > 5) {
                const raw = call('pan', 'string', ['number', 'number', 'number'], [touch.x, touch.start, touch.y - y]);
                if (raw && JSON.parse(raw).length) {
                    if (!touch.scrolling) inputResult(call('pointer', 'string', ['number', 'number', 'number', 'number'], [2, event.pointerId, ...point(event)]));
                    touch.scrolling = true;
                    inputResult(raw);
                }
                touch.y = y;
                if (touch.scrolling) return;
            }
        }
        if (touch && (phase === 1 || phase === 2)) {
            touchPointers.delete(event.pointerId);
            if (touch.scrolling) return;
        }
        inputResult(call('pointer', 'string', ['number', 'number', 'number', 'number'], [phase, event.pointerId, ...point(event)]));
        if (phase === 0 || phase === 1)
            syncTextFocus();
    });
}
stage.addEventListener('lostpointercapture', event => {
    touchPointers.delete(event.pointerId);
    if (engineStopped || !selected || busy) return;
    inputResult(call('pointer', 'string', ['number', 'number', 'number', 'number'], [2, event.pointerId, ...point(event)]));
});
// Edit-box commands (engine edit_key order): left, right, up, down, home, end, backspace,
// delete, enter, select all, escape, submit.
const editKeys = { ArrowLeft: 0, ArrowRight: 1, ArrowUp: 2, ArrowDown: 3, Home: 4, End: 5,
    Backspace: 6, Delete: 7, Enter: 8, Escape: 10 };
function key(event) {
    if (engineStopped || busy || !selected || event.isComposing || composing)
        return;
    const editing = !!call('text_focus', 'number');
    const modifier = event.ctrlKey || event.metaKey;
    if (editing) {
        if (modifier && event.key.toLowerCase() === 'a') {
            event.preventDefault();
            inputResult(call('edit_key', 'string', ['number', 'number'], [9, 0]));
            return;
        }
        if (modifier)
            return; // copy, cut and paste arrive as clipboard events on the text proxy
        if (event.key === 'Tab') {
            event.preventDefault();
            inputResult(call('key', 'string', ['number'], [event.shiftKey ? 5 : 4]));
            syncTextFocus();
            return;
        }
        const command = editKeys[event.key];
        if (command !== undefined) {
            event.preventDefault();
            inputResult(call('edit_key', 'string', ['number', 'number'], [command, event.shiftKey ? 1 : 0]));
            syncTextFocus();
        }
        return;
    }
    // Keyboard buttons that screens bind through global/focused button_mappings.
    const button = { Escape: 'button.menu_exit', Backspace: 'button.menu_cancel' }[event.key];
    if (button) {
        event.preventDefault();
        inputResult(call('button', 'string', ['string', 'number'], [button, 1]));
        return;
    }
    const action = { ArrowLeft: 0, ArrowRight: 1, ArrowUp: 2, ArrowDown: 3,
        Tab: event.shiftKey ? 5 : 4, Enter: 6, ' ': 6 }[event.key];
    if (action !== undefined) {
        event.preventDefault();
        inputResult(call('key', 'string', ['number'], [action]));
        syncTextFocus();
    }
}
stage.addEventListener('keydown', event => {
    if (event.target !== editor)
        key(event);
});
editor.addEventListener('keydown', key);
function commitText() {
    if (engineStopped || !editor.value || !selected || busy)
        return;
    inputResult(call('text', 'string', ['string'], [editor.value]));
    editor.value = '';
}
editor.addEventListener('copy', event => {
    if (engineStopped || !selected || busy) return;
    event.preventDefault();
    event.clipboardData.setData('text/plain', call('selection', 'string') || '');
});
editor.addEventListener('cut', event => {
    if (engineStopped || !selected || busy) return;
    event.preventDefault();
    const text = call('selection', 'string') || '';
    event.clipboardData.setData('text/plain', text);
    if (text) inputResult(call('edit_key', 'string', ['number', 'number'], [6, 0]));
});
editor.addEventListener('paste', event => {
    if (engineStopped || !selected || busy) return;
    event.preventDefault();
    const text = event.clipboardData.getData('text/plain');
    if (text) inputResult(call('text', 'string', ['string'], [text]));
});
editor.addEventListener('blur', event => {
    // Clicking outside the preview ends text entry, as clicking elsewhere does in the game.
    if (engineStopped || !selected || busy || !editingNow) return;
    if (event.relatedTarget && stage.contains(event.relatedTarget)) return;
    inputResult(call('edit_deselect', 'string'));
    editingNow = false;
});
editor.addEventListener('compositionstart', () => {
    composing = true;
});
editor.addEventListener('compositionend', () => {
    composing = false;
    commitText();
});
editor.addEventListener('input', event => {
    if (!event.isComposing && !composing) commitText();
});
// Mobile keyboards often emit beforeinput rather than physical keydown.
editor.addEventListener('beforeinput', event => {
    if (event.inputType === 'deleteContentBackward' && !editor.value && !engineStopped && selected && !busy) {
        event.preventDefault();
        inputResult(call('edit_key', 'string', ['number', 'number'], [6, 0]));
    }
});
stage.addEventListener('wheel', event => {
    if (engineStopped || busy || !selected)
        return;
    event.preventDefault();
    // One wheel notch scrolls the view by its scroll_speed (GUI units).
    const scale = event.deltaMode === 1 ? 1 / 3 : event.deltaMode === 2 ? 3 : 1 / 100;
    inputResult(call('scroll_axes', 'string', ['number', 'number', 'number', 'number'],
        [...point(event), event.deltaX * scale, event.deltaY * scale]));
}, { passive: false });
async function run(task) {
    if (busy)
        return;
    busy = true;
    clearTimeout(compileTimer);
    try {
        await task();
    } catch (error) {
        status('Operation failed');
        packDiagnostics.push(error.message);
        updateDiagnostics();
        console.error(error);
    } finally {
        busy = false;
        dirty = true;
        if ($('live').checked && $('compile-state').dataset.state === 'pending')
            scheduleCompile();
    }
}

function readText(path) {
    return new TextDecoder().decode(fs.readFile(path));
}

function openExample() {
    setDocument(readText('/demo/ui/demo.json'), 'demo.json', 'demo.widgets');
}

function confirmReplace() {
    return !sourceDirty || confirm('Replace the edited document? Download it first to keep your changes.');
}

const starter = {
    namespace: 'preview',
    main: {
        type: 'screen',
        controls: [{
            title: {
                type: 'label',
                text: 'Hello, JSON UI!',
                size: [200, 20],
                anchor_from: 'center',
                anchor_to: 'center',
                text_alignment: 'center',
                shadow: true
            }
        }]
    }
};

$('asset-retry').onclick = () => {
    assetDiagnostics = [];
    remoteFailures.clear();
    invalidate();
    void prepareAssets();
    void downloadVanilla().catch(error => { packDiagnostics.push(error.message); updateDiagnostics(); });
};
$('font-files').onchange = event => run(async () => {
    for (const file of event.target.files) {
        if (!validRelative(file.name) || file.name.includes('/') || !/\.(ttf|otf|png|json|fontdata|dat)$/i.test(file.name))
            continue;
        if (file.size > 32 * 1024 * 1024)
            throw Error(`Font ${file.name} exceeds 32 MiB`);
        // Smooth MSDF pages live under font/smooth/ in the vanilla pack.
        const folder = /^smooth_[0-9a-f]{2}\.|^remapping\.dat$/i.test(file.name) ? 'font/smooth' : 'font';
        const relative = `${folder}/${file.name}`;
        write(`/custom/${fontResourcePath(relative) || relative}`, new Uint8Array(await file.arrayBuffer()));
    }
    loadFonts();
    assetStatus(fontDescription);
    event.target.value = '';
});
$('texture-files').onchange = event => run(async () => {
    await addTextures(event.target.files);
    event.target.value = '';
});
$('texture-search').oninput = filterTextures;
$('textures').onchange = () => $('insert-texture').disabled = !$('textures').value;
$('insert-texture').onclick = () => {
    if ($('textures').value)
        sourceEditor.insert(JSON.stringify($('textures').value));
};
for (const button of document.querySelectorAll('[data-explorer]')) {
    button.onclick = () => {
        for (const tab of document.querySelectorAll('[data-explorer]')) {
            const active = button === tab;
            tab.setAttribute('aria-selected', String(active));
            $(`${tab.dataset.explorer}-panel`).hidden = !active;
        }
    };
}

$('vanilla').onclick = () => run(downloadVanilla);
$('fonts').onclick = () => run(async () => { await prepareAssets(); });
$('folder').onchange = event => run(async () => {
    await openFolder(event.target.files);
    event.target.value = '';
});
$('archive').onchange = event => run(async () => {
    await openArchive(event.target.files[0]);
    event.target.value = '';
});
$('demo').onclick = () => {
    if (!busy && confirmReplace())
        openExample();
};
$('new').onclick = () => {
    if (!busy && confirmReplace()) {
        setDocument(JSON.stringify(starter, null, 4), 'untitled.json', 'preview.main');
        sourceEditor.focus();
    }
};
$('open-json').onchange = event => run(async () => {
    const file = event.target.files[0];
    if (file && confirmReplace()) {
        if (file.size > 2 * 1024 * 1024)
            throw Error('Document exceeds 2 MiB');
        setDocument(await file.text(), file.name);
    }
    event.target.value = '';
});
function saveDocument() {
    const url = URL.createObjectURL(new Blob([sourceEditor.value], { type: 'application/json' }));
    const link = document.createElement('a');
    link.href = url;
    link.download = documentName.endsWith('.json') || documentName.endsWith('.jsonc') ? documentName : `${selected || 'ui'}.json`;
    link.click();
    setTimeout(() => URL.revokeObjectURL(url), 1000);
    sourceDirty = false;
}
$('save').onclick = saveDocument;
// Capture before Monaco, the textarea, or the browser's native Save Page action.
window.addEventListener('keydown', event => {
    if (!isSaveShortcut(event) || !$('source-editor').contains(event.target)) return;
    event.preventDefault();
    event.stopPropagation();
    if (!event.repeat) saveDocument();
}, true);
$('search').oninput = filter;
$('controls').onchange = () => {
    $('open-template').disabled = $('insert-template').disabled = !$('controls').value;
};
$('open-template').onclick = () => {
    if (!busy && confirmReplace()) {
        try { openDefinition($('controls').value); }
        catch (error) {
            compileError = error.message;
            setCompileState(error.message, 'error');
            updateDiagnostics();
        }
    }
};
$('controls').ondblclick = () => $('open-template').click();
$('insert-template').onclick = () => {
    const name = $('controls').value;
    if (name) sourceEditor.insert(JSON.stringify(`control@${name}`) + ': {}');
};
$('file-search').oninput = filterUiFiles;
$('ui-files').onchange = () => $('open-ui-file').disabled = !$('ui-files').value;
$('open-ui-file').onclick = openUiFile;
$('ui-files').ondblclick = openUiFile;
$('pixel-perfect').onchange = () => { dirty = true; };
$('fragment-scope').onchange = () => { if (!busy) compileDocument(''); };
$('host-profile').onchange = () => { if (!busy) apply(); };
$('entry').onchange = event => { manuallySelected = event.target.value; compileDocument(manuallySelected); };
$('compile').onclick = () => { if (!busy && compileDocument() && matchMedia('(max-width: 790px)').matches) showPanel('preview'); };
$('live').onchange = scheduleCompile;
$('source').addEventListener('keydown', event => {
    if ((event.ctrlKey || event.metaKey) && event.key === 'Enter') {
        event.preventDefault();
        if (!busy)
            compileDocument();
    }
});
$('apply').onclick = () => { if (!busy) apply(); };
$('bindings').oninput = () => {
    if ($('live').checked && !busy) {
        clearTimeout(compileTimer);
        compileTimer = setTimeout(() => {
            if ($('compile-state').dataset.state === 'pending' || !selected)
                compileDocument();
            else
                apply();
        }, 320);
    }
};
$('play').onclick = () => {
    playing = !playing;
    $('play').textContent = playing ? 'Pause' : 'Play';
    dirty = true;
};
for (const id of ['width', 'height', 'scale', 'guides'])
    $(id).onchange = () => dirty = true;
for (const button of document.querySelectorAll('[data-tab]')) {
    button.onclick = () => {
        for (const tab of document.querySelectorAll('[data-tab]')) {
            const active = button === tab;
            tab.setAttribute('aria-selected', String(active));
            $(`${tab.dataset.tab}-panel`).hidden = !active;
        }
    };
}
function showPanel(panel) {
    $('workspace').dataset.panel = panel;
    for (const button of document.querySelectorAll('button[data-panel]'))
        button.setAttribute('aria-pressed', String(button.dataset.panel === panel));
    fitCanvas();
}
for (const button of document.querySelectorAll('button[data-panel]'))
    button.onclick = () => showPanel(button.dataset.panel);
const presets = { desktop: [960, 540, 2, 'desktop'], phone: [1280, 720, 3, 'pocket'], portrait: [720, 1280, 2, 'pocket'], tablet: [1024, 768, 2, 'pocket'] };
function setDevice(name, refresh = true) {
    if (!presets[name]) return;
    const [w, h, scale, profile] = presets[name];
    $('width').value = w; $('height').value = h; $('scale').value = scale;
    $('host-profile').value = profile;
    if (refresh && !busy && selected) apply();
    dirty = true;
}
$('device').onchange = () => setDevice($('device').value);
if (touchDevice) { const preset = innerHeight > innerWidth ? 'portrait' : 'phone'; $('device').value = preset; setDevice(preset, false); }
for (const id of ['width', 'height', 'scale']) $(id).addEventListener('input', () => { $('device').value = 'custom'; });
// The visual viewport shrinks around mobile keyboards; keep the editor and footer in view.
function resizeViewport() {
    if (window.visualViewport && touchDevice) document.documentElement.style.setProperty('--visual-height', `${Math.round(window.visualViewport.height)}px`);
    fitCanvas();
}
window.visualViewport?.addEventListener('resize', resizeViewport);
resizeViewport();
document.addEventListener('visibilitychange', fitCanvas);
new ResizeObserver(fitCanvas).observe(stage);
window.addEventListener('resize', fitCanvas);
roots = ['/custom', '/vanilla', '/javafont', '/demo'];
// Source editing is independent of the WASM module and optional assets. Seed the
// document before awaiting anything that might fail (including the module import).
setAssetControls(false);
setDocument(JSON.stringify(starter, null, 4), 'untitled.json', 'preview.main');
async function startEngine() {
    try {
        const { default: createModule } = await import('./jsonui-preview.js');
        module = await createModule({ printErr: console.warn });
        bridge = createWasmBridge(module, stopEngine);
        readFrame = createFrameReader(module);
        fs = module.FS;
        if (!fs || typeof fs.mkdirTree !== 'function' || typeof fs.writeFile !== 'function')
            throw Error('WebAssembly filesystem export missing; rebuild the preview.');
        fs.mkdirTree('/custom');
        fs.mkdirTree('/vanilla');
        fs.mkdirTree('/javafont');
        engineStopped = false;
        engineStarting = false;
        load();
        if (engineStopped) return;
        setAssetControls(true);
    } catch (error) {
        if (engineStarting || !engineStopped) stopEngine(error);
        return;
    }
    // Optional packs/fonts must not stop an otherwise working editor.
    void prepareAssets();
    void downloadVanilla().catch(error => {
        if (engineStopped) return;
        packDiagnostics.push(`Vanilla UI unavailable: ${error.message}. Import a UI ZIP to work offline.`);
        updateDiagnostics();
        status('Standalone editor · import UI ZIP or retry vanilla');
    });
}
// Read-only hook for automated tests and debugging: the latest laid-out frame.
globalThis.jsonuiPreviewFrame = () => {
    if (!frame || engineStopped || busy) return frame;
    const scale = Number($('scale').value) || 1;
    const raw = call('frame', 'string', ['number', 'number', 'number'], [virtualWidth / scale, virtualHeight / scale, 0]);
    return raw ? JSON.parse(raw) : frame;
};
void startEngine();
requestAnimationFrame(tick);

if (nativeEditor) {
    $('editor-engine').textContent = 'Touch editor';
} else void createMonacoEditor({
    element: $('source-editor'),
    value: () => sourceEditor.value,
    cursor: $('cursor-position'),
    onChange: () => {
        sourceDirty = true;
        scheduleCompile();
    },
    onRun: () => {
        if (!busy)
            compileDocument();
    },
    textures: () => textureNames,
    definitions: () => definitions,
    fonts: () => fontFaces,
    scope: () => $('fragment-scope').value,
    bindings: () => $('bindings').value
}).then(next => {
    sourceEditor = next;
    $('editor-engine').textContent = 'Monaco';
}).catch(error => {
    $('editor-engine').textContent = 'Basic editor';
    console.warn('Monaco unavailable; using the built-in editor', error);
});
