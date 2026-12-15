import createModule from './jsonui-preview.js';
import { zipReader } from './zip.js';
import { createEditor } from './editor.js';
import { drawSpriteQuad } from './sprite.mjs';
const $ = id => document.getElementById(id);
const canvas = $('canvas');
const surface = $('surface');
const stage = $('stage');
const ctx = surface.getContext('2d', { willReadFrequently: true });
const status = message => $('status').textContent = message;
const diag = message => $('diagnostics').textContent = String(message);
let module;
try {
    module = await createModule({ canvas, printErr: console.warn });
} catch (error) {
    status('WebAssembly failed to start');
    diag(error.message);
    $('empty').textContent = 'The JSON UI engine could not start. Check the deployment and browser console.';
    $('empty').hidden = false;
    throw error;
}
const fs = module.FS;
const call = (name, returnType, args = [], values = []) => module.ccall(`jsonui_preview_${name}`, returnType, args, values);
const fail = () => {
    throw Error(call('error', 'string') || 'jsonui operation failed');
};
const bitmapCache = new Map();
const pending = new Map();
let archiveRevision = 0;
const downloads = new Map();
const fontFaces = new Map();
let manifest, assetPaths = new Set(), roots = [], definitionRoots = [], definitions = [];
let playing = true, dirty = true, selected = '', busy = false;
let indexTask, fontTask;
const localTextures = new Set();
let lastTime = 0, frame = null, serial = 0, bitmapFont = null;
let bitmapAnimating = false, bitmapFrame = 0;
const bitmapVariantCount = 10;
let documentName = 'New document', sourceDirty = false, compileTimer = 0, compileError = '', runtimeError = '';
let packDiagnostics = [], rendererFailures = 0, conduitAvailable = true;
let pendingPixels = null;
const remoteFailures = new Set();
const packNames = new Map([['/demo', 'Example'], ['/vanilla', 'Vanilla'], ['/custom', 'Custom textures']]);
const assetStatus = message => $('asset-state').textContent = message;
const sourceEditor = createEditor({
    textarea: $('source'),
    highlight: $('highlight'),
    lines: $('line-numbers'),
    cursor: $('cursor-position'),
    onChange: () => {
        sourceDirty = true;
        scheduleCompile();
    }
});
module.copyUiPixels = destination => {
    if (!pendingPixels || destination.byteLength !== pendingPixels.byteLength)
        return false;
    destination.set(pendingPixels);
    return true;
};
const events = [];
const phaseNames = [
    'press', 'release', 'activate', 'cancel', 'focus', 'blur', 'text', 'scroll', 'change', 'hover enter',
    'hover leave', 'text submit', 'text selection'
];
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
    const response = await fetch(url, { credentials: 'omit' });
    if (!response.ok)
        throw Error(`${response.status}: ${url}`);
    if (cache)
        await cache.put(url, response.clone()).catch(() => { });
    return response;
}
function invalidate() {
    call('invalidate', null);
    dirty = true;
}
async function vanillaFile(path) {
    if (!assetPaths.has(path))
        return false;
    if (downloads.has(path))
        return downloads.get(path);
    const task = (async () => {
        const url = `https://raw.githubusercontent.com/${manifest.repository}/${manifest.ref}/resource_pack/${path.split('/').map(encodeURIComponent).join('/')}`;
        const response = await cachedFetch(url);
        write(`/vanilla/${path}`, new Uint8Array(await response.arrayBuffer()));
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
            const response = await fetch('assets-manifest.json');
            if (!response.ok)
                throw Error('Minecraft asset index is unavailable');
            const index = await response.json();
            if (!/^[a-f0-9]{40}$/.test(index.ref) || index.repository !== 'Mojang/bedrock-samples' || !Array.isArray(index.files))
                throw Error('Invalid asset manifest');
            assetPaths = new Set(index.files.filter(path => typeof path === 'string' && validRelative(path)));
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

async function prepareAssets() {
    if (!fontTask) {
        fontTask = (async () => {
            await ensureAssetIndex();
            const wanted = [...assetPaths].filter(path =>
                /^font\/[^/]+\.(?:ttf|otf)$/i.test(path) ||
                /^font\/(?:default8|ascii)\.(?:png|json)$/i.test(path) ||
                /^font\/default8_[12]\.png$/i.test(path) ||
                path === 'texts/en_US.lang' || path === 'texts/en_GB.lang');
            const failed = await fetchVanillaFiles(wanted, (done, total) =>
                assetStatus(`Loading fonts and text: ${done}/${total}`));
            call('refresh_language', null);
            await loadFonts();
            assetStatus(failed ? 'Textures indexed; some fonts unavailable' : 'Minecraft textures ready · loaded as needed');
            if (failed)
                fontTask = undefined;
        })().catch(error => {
            assetStatus('Offline · local textures and editor still work');
            console.warn(error);
            fontTask = undefined;
        });
    }
    return fontTask;
}

async function downloadVanilla() {
    await ensureAssetIndex();
    const wanted = [...assetPaths].filter(path => path.startsWith('ui/'));
    const failed = await fetchVanillaFiles(wanted, (done, total) =>
        status(`Importing vanilla UI templates: ${done}/${total}`));
    if (!definitionRoots.includes('/vanilla'))
        definitionRoots.push('/vanilla');
    await prepareAssets();
    load();
    if (failed) {
        packDiagnostics.push(`${failed} vanilla UI downloads failed.`);
        updateDiagnostics();
    }
}

function filterTextures() {
    const query = $('texture-search').value.trim().toLowerCase();
    const list = $('textures');
    const previous = list.value;
    const references = new Set(localTextures);
    for (const path of assetPaths) {
        if (/^textures\/.*\.(png|tga)$/i.test(path))
            references.add(path.replace(/\.(png|tga)$/i, ''));
    }
    const matches = [...references].filter(path => path.toLowerCase().includes(query)).sort();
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

function validRelative(path) {
    return path && !path.startsWith('/') && !/[\\:\0]/.test(path) &&
        path.split('/').every(part => part && part !== '..' && part !== '.');
}

async function addPack(entries, name) {
    const pack = `/packs/${++serial}`;
    const files = entries.filter(entry => validRelative(entry.name));
    const manifest = files.find(entry => entry.name.endsWith('/manifest.json') || entry.name === 'manifest.json');
    const uiFile = files.find(entry => /(^|\/)(ui\/[^/]+\.json|__brarchive\/ui\.brarchive)$/i.test(entry.name));
    const prefix = manifest ? manifest.name.slice(0, -'manifest.json'.length)
        : uiFile ? uiFile.name.replace(/(ui\/[^/]+\.json|__brarchive\/ui\.brarchive)$/i, '') : '';
    let total = 0;
    let count = 0;
    let hasUi = false;
    const textures = [];
    for (const entry of files) {
        if (!entry.name.startsWith(prefix))
            continue;
        const relative = entry.name.slice(prefix.length);
        const resourceArchive = /^__brarchive\/(ui|textures|font|texts)(\/.*)?\.brarchive$/.test(relative);
        const metadata = relative === 'manifest.json' || relative === 'texture_backwards_compatibility_mapping.json';
        if (!validRelative(relative) || !(resourceArchive || metadata || /^(ui|textures|font|texts)\//.test(relative)))
            continue;
        if (entry.size > 32 * 1024 * 1024)
            continue;
        const data = await entry.read();
        total += data.length;
        if (total > 256 * 1024 * 1024)
            throw Error('Pack exceeds the 256 MiB preview limit');
        write(`${pack}/${relative}`, data);
        hasUi ||= relative.startsWith('ui/') || relative === '__brarchive/ui.brarchive' ||
            relative.startsWith('__brarchive/ui/');
        if (/^textures\/.*\.(png|tga)$/i.test(relative))
            textures.push(relative.replace(/\.(png|tga)$/i, ''));
        if (++count % 50 === 0)
            status(`Importing ${name}: ${count} files`);
    }
    if (!count)
        throw Error('No supported resource-pack files found');
    roots.splice(1, 0, pack);
    if (hasUi)
        definitionRoots.unshift(pack);
    packNames.set(pack, name);
    try {
        load();
        await loadFonts();
        for (const texture of textures)
            localTextures.add(texture);
        remoteFailures.clear();
        filterTextures();
    } catch (error) {
        roots = roots.filter(root => root !== pack);
        definitionRoots = definitionRoots.filter(root => root !== pack);
        packNames.delete(pack);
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
    if (frame?.invalid?.length)
        messages.push('Invalid controls:\n' + frame.invalid.slice(0, 60).join('\n'));
    if (frame?.unresolved?.length)
        messages.push('Unresolved variables:\n' + frame.unresolved.slice(0, 60).join('\n'));
    if (packDiagnostics.length)
        messages.push('Resource packs:\n' + packDiagnostics.slice(0, 40).join('\n'));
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

function compileDocument(preferred = selected) {
    clearTimeout(compileTimer);
    const raw = call('compile', 'string', ['string', 'string', 'string'], [sourceEditor.value, preferred || '', $('bindings').value]);
    if (!raw) {
        compileError = call('error', 'string') || 'JSON UI compilation failed';
        setCompileState(compileError, 'error');
        updateDiagnostics();
        return false;
    }
    const result = JSON.parse(raw);
    selected = result.selected;
    setEntries(result.definitions, selected);
    compileError = '';
    runtimeError = '';
    setCompileState(`Compiled ${selected}`, 'ok');
    $('empty').hidden = true;
    events.length = 0;
    $('events').textContent = '';
    dirty = true;
    updateDiagnostics();
    return true;
}

function scheduleCompile() {
    clearTimeout(compileTimer);
    setCompileState($('live').checked ? 'Waiting for edits...' : 'Unsaved changes · Run to preview', 'pending');
    if ($('live').checked && !busy)
        compileTimer = setTimeout(() => compileDocument(), 320);
}

function setDocument(text, name, preferred = '') {
    clearTimeout(compileTimer);
    documentName = name;
    $('document-name').textContent = name;
    $('document-name').title = name;
    sourceEditor.value = text;
    sourceDirty = false;
    compileDocument(preferred);
}

function load() {
    const result = call('load', 'string', ['string'], [JSON.stringify({
        ui: definitionRoots, assets: roots, texture_mounts: { InAppPackage: ['/demo'] },
    })]);
    if (!result)
        fail();
    ++archiveRevision;
    for (const [key, bitmap] of bitmapCache)
        if (key.startsWith('archive:')) {
            bitmap?.close?.();
            bitmapCache.delete(key);
        }
    const parsed = JSON.parse(result);
    definitions = parsed.definitions;
    packDiagnostics = parsed.diagnostics;
    $('packs').textContent = definitionRoots.length ? definitionRoots.map(root => packNames.get(root) || root).join(' · ') : 'No UI templates imported';
    $('control-count').textContent = definitions.length ? `${definitions.length} templates` : 'No templates imported';
    filter();
    status(definitions.length ? `${definitions.length} templates loaded` : 'Standalone editor');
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
    if (!selected || $('compile-state').dataset.state === 'error' || $('compile-state').dataset.state === 'pending')
        return compileDocument();
    if (!call('bindings', 'number', ['string'], [$('bindings').value])) {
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

function imageKey(path, archived, provider) {
    return archived ? `archive:${archiveRevision}:${provider}:${path}` : path;
}

function archivedBytes(path, provider = 'InUserPackage') {
    const size = call('read_texture', 'number', ['string', 'string'], [path, provider]);
    const start = call('texture_data', 'number');
    return size && start ? module.HEAPU8.slice(start, start + size) : null;
}

async function image(path, archived = false, provider = 'InUserPackage') {
    const key = imageKey(path, archived, provider);
    if (bitmapCache.has(key))
        return bitmapCache.get(key);
    if (pending.has(key))
        return pending.get(key);
    const promise = (async () => {
        let bytes;
        if (archived) {
            bytes = archivedBytes(path, provider);
            if (!bytes)
                throw Error(`Could not read archived texture ${path}`);
        } else {
            bytes = fs.readFile(path);
        }
        if (path.endsWith('.tga'))
            return decodeTga(bytes);
        return createImageBitmap(new Blob([bytes], { type: 'image/png' }));
    })();
    pending.set(key, promise);
    try {
        const img = await promise;
        if (key !== imageKey(path, archived, provider)) {
            img.close();
            return null;
        }
        bitmapCache.set(key, img);
        dirty = true;
        return img;
    }
    catch (e) {
        console.warn(path, e);
        if (key === imageKey(path, archived, provider))
            bitmapCache.set(key, null);
        dirty = true;
        return null;
    }
    finally {
        pending.delete(key);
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
    const path = candidates.find(p => assetPaths.has(p));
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
    const names = Array.isArray(name) ? name : [name];
    for (const root of roots) {
        for (const candidate of names) {
            const path = `${root}/${candidate}`;
            if (fs.analyzePath(path).exists)
                return path;
        }
    }
    return null;
}

const themeFonts = [
    { family: 'MinecraftTen', paths: ['font/minecraft-ten.ttf', 'font/MinecraftTen.ttf'] },
    { family: 'MinecraftSeven', paths: ['font/MinecraftSeven.ttf'] },
    { family: 'MinecraftFive', paths: ['font/MinecraftFive-Regular.ttf'] }
];
module.isUiFontAvailable = font => font === 0 || fontFaces.has(themeFonts[font - 1]?.family);

function bitmapGeometry(metadata) {
    const {
        ascii_extended: extended = false,
        ascii_character_height: height = extended === true ? 12 : 8,
        ascii_character_y_offset: offset = extended === true ? -3 : 0,
    } = metadata ?? {};
    const valid = Number.isInteger(height) && height >= 8 && height <= 16 &&
        Number.isInteger(offset) && offset >= -128 && offset <= 128 &&
        typeof extended === 'boolean';
    return { glyphHeight: valid ? height : 8, yOffset: valid ? offset : 0, extended: valid && extended };
}

// The Bedrock bitmap slots outside printable ASCII. Extended mode moves the
// legacy Greek slots to the additional pages and leaves their old cells empty.
const bitmapSharedSlots = [
    [0, 'ÀÁÂÈÊËÍÓÔÕÚßãõğİıŒœŞşŴŵžȇ§©™®–‘’'],
    [127, '“ÇüéâäàåçêëèïîìÄÅÉæÆôöòûùÿÖÜø£Ø×ƒáíóúñÑªº¿”¬½¼¡«»░▒▓│┤╡╢╖╕╣║╗╝╜╛┐'],
    [192, '└┴┬├─┼╞╟╚╔╩╦╠═╬╧╨╤╥╙╘╒╓╫╪┘┌█▄▌▐▀'],
    [236, '∞∅∈∩≡±≥≤⌠⌡÷≈°∙·√ⁿ²■—'],
];
const bitmapExtendedSlots = [
    [256, 'ĄąĆćĘęŁłŃńŚśŹźŻżÃÏÝýČčĎďĚěĞĹĺĽľŇ'],
    [288, 'ňŐőŔŕŘřŠšŤťŮůŰűŽАБВГҐДЕЄЁЖЗИІЙЇК'],
    [320, 'ЛМНОПРСТУФХЦЧШЩЪЫЬЭЮЯабвгґдеєёжз'],
    [352, 'иійїклмнопрстуфхцчшщъыьэюя…ΆΈΉΊΌ'],
    [384, 'ΎΏΑΒΓΔΕΖΗΘΙΚΛΜΝΞΟΠΡΣΤΥΦΧΨΩΪΫάέήί'],
    [416, 'όύώαβγδεζηθικλμνξοπρςστυφχψωϊϋΐΰ'],
    [448, '„'],
];
function bitmapSlotMap(extended) {
    const groups = extended ? bitmapExtendedSlots : [[224, 'αβΓπΣσμτΦΘΩδ']];
    const slots = new Map();
    for (const [first, chars] of [...bitmapSharedSlots, ...groups]) {
        let index = first;
        for (const char of chars)
            slots.set(char, index++);
    }
    return slots;
}

function bitmapCandidates({ pages, cellsPerPage, slots, extended }) {
    const mapped = new Set(slots.values());
    const candidates = new Map();
    const limit = extended ? 449 : 256;
    for (const [index, page] of pages.entries()) {
        if (!page)
            continue;
        const start = index * cellsPerPage;
        for (let cell = 0; cell < cellsPerPage && start + cell < limit; ++cell) {
            const slot = start + cell;
            // The reverse table's empty entries use the NUL character's space advance.
            const width = (slot >= 32 && slot <= 126) || mapped.has(slot) ? page.advances[cell] : 4;
            if (!candidates.has(width))
                candidates.set(width, []);
            candidates.get(width).push({ page, cell });
        }
    }
    return candidates;
}

function bitmapMetrics(atlas, { glyphHeight, yOffset }, cellsPerPage, firstPage) {
    const cellWidth = Math.floor(atlas.width / 16);
    const cellHeight = Math.floor(atlas.height * glyphHeight / 128);
    if (!cellWidth || !cellHeight || cellHeight * (cellsPerPage / 16) > atlas.height ||
        atlas.width > 2048 || atlas.height > 2048)
        return null;

    const surface = document.createElement('canvas');
    surface.width = atlas.width;
    surface.height = atlas.height;
    const pixels = surface.getContext('2d', { willReadFrequently: true });
    pixels.drawImage(atlas, 0, 0);
    const rgba = pixels.getImageData(0, 0, atlas.width, atlas.height).data;
    const advances = new Float32Array(cellsPerPage);
    for (let code = 0; code < advances.length; ++code) {
        const x = (code % 16) * cellWidth, y = Math.floor(code / 16) * cellHeight;
        let ink = cellWidth;
        for (; ink > 0; --ink) {
            let row = 0;
            while (row < cellHeight && rgba[4 * ((y + row) * atlas.width + x + ink - 1) + 3] === 0)
                ++row;
            if (row < cellHeight)
                break;
        }
        advances[code] = ink * 8 / cellWidth + 1;
    }
    if (firstPage)
        advances[32] = 4;
    return { atlas, rgba, advances, cellWidth, cellHeight, glyphHeight, yOffset };
}

async function loadBitmapPage(name, bytes, geometry, cellsPerPage, firstPage) {
    if (!bytes)
        return null;
    let atlas;
    try {
        atlas = await createImageBitmap(new Blob([bytes], { type: 'image/png' }));
        const metrics = bitmapMetrics(atlas, geometry, cellsPerPage, firstPage);
        if (metrics)
            return metrics;
    }
    catch (error) {
        console.warn(name, error);
    }
    atlas?.close();
    return null;
}

async function loadBitmapFont() {
    for (const name of ['font/default8.png', 'font/ascii.png', '/font-cache/ascii.png']) {
        const legacy = name.startsWith('/');
        const bytes = legacy ? (fs.analyzePath(name).exists ? fs.readFile(name) : null) : archivedBytes(name);
        if (!bytes)
            continue;
        const sidecar = legacy ? null : archivedBytes(name.replace(/\.png$/, '.json'));
        let metadata;
        if (sidecar) {
            try { metadata = JSON.parse(new TextDecoder().decode(sidecar)); }
            catch { metadata = null; }
        }
        const geometry = bitmapGeometry(metadata);
        const bedrock = name === 'font/default8.png';
        const cellsPerPage = 16 * Math.floor(128 / geometry.glyphHeight);
        const page = await loadBitmapPage(name, bytes, geometry, cellsPerPage, true);
        if (!page)
            continue;
        const pages = [page];
        if (bedrock && geometry.extended) {
            for (let index = 1; index < 3; ++index) {
                const path = `font/default8_${index}.png`;
                pages.push(await loadBitmapPage(path, archivedBytes(path), geometry, cellsPerPage, false));
            }
        }
        return {
            pages, cellsPerPage, extended: geometry.extended,
            slots: bedrock ? bitmapSlotMap(geometry.extended) : null,
        };
    }
    return null;
}

function closeBitmapFont(font) {
    for (const page of font?.pages ?? [])
        page?.atlas.close();
}

async function loadFonts() {
    for (const { family, paths } of themeFonts) {
        const path = findAsset(paths);
        const previous = fontFaces.get(family);
        if (path && previous?.path === path && previous.revision === archiveRevision)
            continue;
        if (previous) {
            document.fonts.delete(previous.font);
            fontFaces.delete(family);
        }
        if (path) {
            try {
                const font = new FontFace(family, fs.readFile(path));
                await font.load();
                document.fonts.add(font);
                fontFaces.set(family, { font, path, revision: archiveRevision });
            }
            catch (e) {
                console.warn(e);
            }
        }
    }
    const revision = archiveRevision;
    const bitmap = await loadBitmapFont();
    if (revision !== archiveRevision) {
        closeBitmapFont(bitmap);
        return;
    }
    closeBitmapFont(bitmapFont);
    bitmapFont = bitmap;
    invalidate();
}
async function downloadFonts() {
    status('Looking up official Minecraft client assets...');
    const m = await (await cachedFetch('https://piston-meta.mojang.com/mc/game/version_manifest_v2.json')).json();
    const latest = m.versions.find(v => v.id === m.latest.release);
    const version = await (await cachedFetch(latest.url)).json();
    const client = version.downloads.client;
    if (client.size > 150 * 1024 * 1024)
        throw Error('Client download exceeds limit');
    status('Downloading client assets for fonts...');
    const data = new Uint8Array(await (await cachedFetch(client.url)).arrayBuffer());
    const digest = Array.from(new Uint8Array(await crypto.subtle.digest('SHA-1', data)), x => x.toString(16).padStart(2, '0')).join('');
    if (digest !== client.sha1)
        throw Error('Client download checksum mismatch');
    const zip = zipReader(data);
    for (const file of ['ascii.png', 'accented.png', 'nonlatin_european.png']) {
        const name = `assets/minecraft/textures/font/${file}`;
        if (zip.names.includes(name))
            write(`/font-cache/${file}`, await zip.read(name));
    }
    const unicode = zip.names.find(n => n.includes('font/unifont_all_no_pua') && n.endsWith('.zip'));
    if (unicode) {
        const inner = zipReader(await zip.read(unicode));
        const hex = inner.names.find(n => n.endsWith('.hex'));
        if (hex)
            write('/font-cache/unifont.hex', await inner.read(hex));
    }
    await loadFonts();
    status('Minecraft font assets downloaded; using browser fallback for unsupported glyphs');
}
function fontFamily(font) {
    const families = [
        'monospace',
        'MinecraftTen, monospace',
        'MinecraftSeven, monospace',
        'MinecraftFive, monospace'
    ];
    return families[font] || 'monospace';
}
const bitmapFormatColors = new Map([
    ['0', 0x000000], ['1', 0x0000aa], ['2', 0x00aa00], ['3', 0x00aaaa],
    ['4', 0xaa0000], ['5', 0xaa00aa], ['6', 0xffaa00], ['7', 0xaaaaaa],
    ['8', 0x555555], ['9', 0x447fff], ['a', 0x55ff55], ['b', 0x55ffff],
    ['c', 0xff5555], ['d', 0xff55ff], ['e', 0xffff55], ['f', 0xffffff],
    ['g', 0xded605], ['h', 0xe3d4d1], ['i', 0xcecaca], ['j', 0x443a3b],
    ['m', 0xee222c], ['n', 0xb4684d], ['p', 0xdeb12d], ['q', 0x11a036],
    ['s', 0x2cbaa8], ['t', 0x21497b], ['u', 0x9a5cc6], ['v', 0xec7214],
    ['w', 0x8cb3ff],
].map(([code, value]) => [code, [(value >> 16) / 255, ((value >> 8) & 255) / 255, (value & 255) / 255]]));

function bitmapRun(text, font, initialStyle = {}) {
    if (font !== 0 || !bitmapFont)
        return null;
    const { slots, pages, cellsPerPage } = bitmapFont;
    const entries = [];
    let { color, bold = false, italic = false, obfuscated = false } = initialStyle;
    for (let offset = 0; offset < text.length;) {
        const code = text.codePointAt(offset);
        offset += code > 0xffff ? 2 : 1;
        if (slots && code === 0xa7) {
            const format = text[offset];
            const tint = bitmapFormatColors.get(format);
            if (tint || format === 'k' || format === 'l' || format === 'o' || format === 'r') {
                if (format === 'r') {
                    color = undefined;
                    bold = false;
                    italic = false;
                    obfuscated = false;
                } else if (format === 'k') {
                    obfuscated = true;
                } else if (format === 'l') {
                    bold = true;
                } else if (format === 'o') {
                    italic = true;
                } else {
                    color = tint;
                }
                ++offset;
                continue;
            }
        }
        const slot = code >= 32 && code <= 126 ? code : slots?.get(String.fromCodePoint(code));
        if (slot === undefined)
            return null;
        const page = pages[Math.floor(slot / cellsPerPage)];
        if (!page)
            return null;
        const cell = slot % cellsPerPage;
        entries.push({ page, cell, color, bold, italic, obfuscated, advance: page.advances[cell] + Number(bold) });
    }
    return { entries, style: { color, bold, italic, obfuscated } };
}
function bitmapRunWidth(run, scale) {
    let width = 0;
    for (const { advance } of run.entries)
        width = Math.fround(width + advance);
    return Math.fround(width * Math.fround(scale));
}
module.measureUiText = (text, scale, font) => {
    const bitmap = bitmapRun(text, font);
    if (bitmap)
        return Math.ceil(bitmapRunWidth(bitmap, scale));
    ctx.font = `${(font === 1 ? 10 : 8) * scale}px ${fontFamily(font)}`;
    return ctx.measureText(text).width;
};

function rgbComponents(color) {
    const [red = 1, green = 1, blue = 1] = Array.isArray(color) ? color : [];
    return [red, green, blue];
}

function rgb(color) {
    return rgbComponents(color).map(x => Math.round(Math.max(0, Math.min(1, x)) * 255));
}

function modulateRgb(source, output, [red, green, blue], grayscale = false) {
    for (let i = 0; i < source.length; i += 4) {
        const r = source[i] * red;
        const g = source[i + 1] * green;
        const b = source[i + 2] * blue;
        if (grayscale) {
            const luminance = 0.30 * r + 0.59 * g + 0.11 * b;
            output[i] = output[i + 1] = output[i + 2] = luminance;
        } else {
            output[i] = r;
            output[i + 1] = g;
            output[i + 2] = b;
        }
        output[i + 3] = source[i + 3];
    }
}

function bitmapAtlas(font, color) {
    const components = rgbComponents(color);
    if (components.every(channel => channel === 1))
        return font.atlas;

    if (!font.tint) {
        const surface = document.createElement('canvas');
        surface.width = font.atlas.width;
        surface.height = font.atlas.height;
        const context = surface.getContext('2d');
        font.tint = { surface, context, pixels: context.createImageData(surface.width, surface.height) };
    }
    const tint = font.tint;
    const key = components.join(',');
    if (tint.key !== key) {
        modulateRgb(font.rgba, tint.pixels.data, components);
        tint.context.putImageData(tint.pixels, 0, 0);
        tint.key = key;
    }
    return tint.surface;
}

function bitmapVariant(line, run, inheritedObfuscation) {
    if (!run.entries.some(glyph => glyph.obfuscated))
        return null;
    bitmapFont.variants ??= new Map();
    const cache = bitmapFont.variants;
    const key = (inheritedObfuscation ? '1' : '0') + line;
    let variants = cache.get(key);
    if (!variants) {
        bitmapFont.candidates ??= bitmapCandidates(bitmapFont);
        const choices = run.entries.map(({ page, cell, obfuscated }) =>
            obfuscated ? bitmapFont.candidates.get(page.advances[cell]) : undefined);
        const count = choices.some(cells => cells?.length > 1) ? bitmapVariantCount : 1;
        variants = Array.from({ length: count }, () =>
            choices.map(cells => cells?.[Math.floor(Math.random() * cells.length)]));
        if (cache.size >= 64)
            cache.delete(cache.keys().next().value);
        cache.set(key, variants);
    }
    bitmapAnimating ||= variants.length > 1;
    return variants[bitmapFrame % variants.length];
}

function drawBitmapGlyph(glyph, replacement, baseColor, x, y, scale) {
    const { page, cell } = replacement ?? glyph;
    const { color, italic, bold } = glyph;
    if (cell === 32 && page === bitmapFont.pages[0])
        return;
    const { cellWidth, cellHeight, glyphHeight, yOffset } = page;
    const atlas = bitmapAtlas(page, color ?? baseColor);
    const sx = (cell % 16) * cellWidth, sy = Math.floor(cell / 16) * cellHeight;
    const dy = y + yOffset * scale;
    if (italic) {
        ctx.save();
        const shear = -2 / glyphHeight;
        // The native quad shifts its top one unit right and its bottom one unit left.
        ctx.transform(1, 0, shear, 1, scale - shear * dy, 0);
    }
    try {
        ctx.drawImage(atlas, sx, sy, cellWidth, cellHeight, x, dy, 8 * scale, glyphHeight * scale);
        if (bold)
            ctx.drawImage(atlas, sx, sy, cellWidth, cellHeight, x + scale, dy, 8 * scale, glyphHeight * scale);
    } finally {
        if (italic)
            ctx.restore();
    }
}

function text(node) {
    const p = node.properties, [x, y, w, h] = node.bounds;
    const font = node.font ??
        (/ten/i.test(p.font_type) ? 1 : /seven/i.test(p.font_type) ? 2 : /five/i.test(p.font_type) ? 3 : 0);
    const scale = (p.font_scale_factor ?? 1) * ({ small: .5, large: 2, extra_large: 4 }[p.font_size] || 1);
    if (!(scale > 0))
        return;
    const lh = (font === 0 ? 10 : font === 1 ? 11 : 9) * scale;
    const lines = node.lines?.length ? node.lines : String(node.text || '').split('\n');
    const padding = p.line_padding ?? 0;
    const textHeight = lh * lines.length + padding * (lines.length - 1);
    let top = y;
    if (p.text_vertical_alignment === 'center')
        top += (h - textHeight) / 2;
    else if (p.text_vertical_alignment === 'bottom')
        top += h - textHeight;
    ctx.font = `${(font === 1 ? 10 : 8) * scale}px ${fontFamily(font)}`;
    ctx.textBaseline = 'top';
    ctx.fillStyle = `rgb(${rgb(p.color).join(',')})`;
    let bitmapStyle;
    for (let i = 0; i < lines.length; ++i) {
        const line = lines[i];
        const lineTop = top + i * (lh + padding);
        const bitmap = bitmapRun(line, font, bitmapStyle);
        const width = bitmap ? bitmapRunWidth(bitmap, scale) : ctx.measureText(line).width;
        let left = x;
        if (p.text_alignment === 'center')
            left += (w - width) / 2;
        else if (p.text_alignment === 'right')
            left += w - width;
        if (bitmap) {
            const variant = bitmapVariant(line, bitmap, bitmapStyle?.obfuscated);
            bitmapStyle = bitmap.style;
            for (const [index, glyph] of bitmap.entries.entries()) {
                drawBitmapGlyph(glyph, variant?.[index], p.color, left, lineTop, scale);
                left += glyph.advance * scale;
            }
        }
        else {
            if (p.shadow) {
                ctx.fillStyle = '#222';
                ctx.fillText(line, left + scale, lineTop + scale);
                ctx.fillStyle = `rgb(${rgb(p.color).join(',')})`;
            }
            ctx.fillText(line, left, lineTop);
        }
    }
}
const tintSurface = document.createElement('canvas');
const tintCtx = tintSurface.getContext('2d', { willReadFrequently: true });
let tintedSprite, spriteTintKey;
const sampleSurface = document.createElement('canvas');

function spriteAtlas(image, properties) {
    const color = rgbComponents(properties.color);
    const grayscale = !!properties.grayscale;
    if (color.every(channel => channel === 1) && !grayscale)
        return image;

    const key = `${color.join(',')},${grayscale}`;
    if (tintedSprite !== image || spriteTintKey !== key) {
        tintSurface.width = image.width;
        tintSurface.height = image.height;
        tintCtx.drawImage(image, 0, 0);
        const pixels = tintCtx.getImageData(0, 0, image.width, image.height);
        modulateRgb(pixels.data, pixels.data, color, grayscale);
        tintCtx.putImageData(pixels, 0, 0);
        tintedSprite = image;
        spriteTintKey = key;
    }
    return tintSurface;
}

function fitCanvas() {
    const scale = Math.min(stage.clientWidth / surface.width, stage.clientHeight / surface.height);
    if (!(scale > 0))
        return;
    for (const target of [surface, canvas]) {
        target.style.width = `${Math.floor(surface.width * scale)}px`;
        target.style.height = `${Math.floor(surface.height * scale)}px`;
    }
}

function setRenderer(name, detail) {
    stage.dataset.renderer = name;
    $('renderer').textContent = detail;
    $('renderer').title = detail;
}

function present(width, height) {
    if (!conduitAvailable) {
        setRenderer('software', 'Canvas fallback · jsonui layout');
        return;
    }
    try {
        pendingPixels = ctx.getImageData(0, 0, width, height).data;
        if (canvas.width !== width || canvas.height !== height) {
            canvas.width = width;
            canvas.height = height;
        }
        if (!call('present', 'number', ['number', 'number'], [width, height])) {
            if (++rendererFailures >= 3)
                conduitAvailable = false;
            else
                dirty = true;
            setRenderer('software', 'Canvas fallback · Conduit unavailable');
            return;
        }
        rendererFailures = 0;
        setRenderer('conduit', 'Conduit / WebGL 2 · browser rasterization');
    } catch (error) {
        conduitAvailable = false;
        setRenderer('software', 'Canvas fallback · Conduit unavailable');
        runtimeError = error.message;
        console.warn('Conduit presentation failed:', error);
    } finally {
        pendingPixels = null;
    }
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

function paint(scene, width, height, guiScale) {
    bitmapAnimating = false;
    if (surface.width !== width || surface.height !== height) {
        surface.width = width;
        surface.height = height;
    }
    fitCanvas();
    ctx.setTransform(guiScale, 0, 0, guiScale, 0, 0);
    ctx.globalAlpha = 1;
    ctx.fillStyle = '#23262d';
    ctx.fillRect(0, 0, width / guiScale, height / guiScale);
    ctx.imageSmoothingEnabled = false;
    let drawn = 0;
    let placeholders = 0;
    let loading = 0;
    const presentedSprites = [];
    for (const node of scene.draws) {
        if (node.kind === 'image' && !node.file && !node.archive_texture && node.texture_provider === undefined)
            void missingTexture(node.texture);
        const [cx, cy, cw, ch] = node.clip;
        const [, , w, h] = node.bounds;
        if (cw <= 0 || ch <= 0 || w <= 0 || h <= 0 || node.alpha <= 0)
            continue;
        const p = node.properties;
        ctx.save();
        try {
            ctx.beginPath();
            ctx.rect(cx, cy, cw, ch);
            ctx.clip();
            ctx.globalAlpha = Math.max(0, Math.min(1, node.alpha * (Array.isArray(p.color) ? p.color[3] ?? 1 : 1)));
            if (node.kind === 'label') {
                text(node);
                if (node.text || node.lines?.some(Boolean))
                    ++drawn;
                else if (placeholder(node, 'Empty text'))
                    ++placeholders;
            } else if (node.kind === 'image') {
                const path = node.file || node.archive_texture;
                const archived = !node.file && !!node.archive_texture;
                const provider = node.texture_provider ?? 'InUserPackage';
                if (!path) {
                    if (placeholder(node, node.texture || 'Unbound texture'))
                        ++placeholders;
                    continue;
                }
                const key = imageKey(path, archived, provider);
                if (!bitmapCache.has(key)) {
                    void image(path, archived, provider);
                    ++loading;
                    continue;
                }
                const img = bitmapCache.get(key);
                if (!img) {
                    if (placeholder(node, 'Image unavailable'))
                        ++placeholders;
                    continue;
                }
                ctx.imageSmoothingEnabled = !!p.bilinear;
                const source = spriteAtlas(img, p);
                const quads = node.quads || [];
                for (const q of quads) {
                    drawSpriteQuad(ctx, source, q, sampleSurface);
                    ++drawn;
                }
                if (scene.waiting_for_sprite && quads.length)
                    presentedSprites.push(node.control_index);
            } else if (placeholder(node, p.renderer || p.renderer_name || node.kind)) {
                ++placeholders;
            }
        } finally {
            ctx.restore();
        }
    }
    present(width, height);
    if (presentedSprites.length && call('sprites_rendered', 'number', [ 'number', 'string' ],
                                        [ scene.revision, JSON.stringify(presentedSprites) ]))
        dirty = true;
    const count = `${scene.control_count ?? 0} controls · ${drawn} draws`;
    $('draw-count').textContent = placeholders ? `${count} · ${placeholders} guides` : count;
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
    if (playing)
        bitmapFrame = (bitmapFrame + 1) % bitmapVariantCount;
    if (!selected || busy)
        return;
    if (!dirty && (!playing || (!frame?.animating && !bitmapAnimating)))
        return;
    const repaint = !dirty && !frame?.animating;
    dirty = false;
    try {
        const width = Math.floor(Math.max(64, Math.min(4096, Number($('width').value) || 960)));
        const height = Math.floor(Math.max(64, Math.min(4096, Number($('height').value) || 540)));
        const scale = Number($('scale').value) || 1;
        if (repaint) {
            paint(frame, width, height, scale);
            return;
        }
        const raw = call('frame', 'string', ['number', 'number', 'number', 'number'],
                         [width / scale, height / scale, playing ? dt : 0, scale]);
        if (!raw)
            fail();
        frame = JSON.parse(raw);
        const clipLines = frame.clip_events.map(event =>
            `${event.name} ${event.path} clipped = ${event.clipped}`);
        if (frame.clip_events_dropped)
            clipLines.push(`${frame.clip_events_dropped} clip events dropped`);
        recordEvents(clipLines);
        paint(frame, width, height, scale);
        updateDiagnostics();
    } catch (error) {
        runtimeError = error.message;
        updateDiagnostics();
        console.error(error);
    }
}

function recordEvents(lines) {
    if (!lines.length)
        return;
    events.push(...lines);
    if (events.length > 60)
        events.splice(0, events.length - 60);
    $('events').textContent = events.join('\n');
}

function inputResult(raw) {
    if (!raw)
        return;
    const batch = JSON.parse(raw);
    if (!batch.length)
        return;
    recordEvents(batch.map(event => {
        const change = event.property ? ` ${event.property} = ${JSON.stringify(event.value)}` : '';
        return `${phaseNames[event.phase]} ${event.path} ${event.action || ''}${change}`;
    }));
    dirty = true;
}
function point(event) {
    const rect = surface.getBoundingClientRect();
    const scale = Number($('scale').value) || 1;
    return [(event.clientX - rect.left) * surface.width / Math.max(1, rect.width) / scale,
        (event.clientY - rect.top) * surface.height / Math.max(1, rect.height) / scale];
}
const editor = $('text-input');
let composing = false;

function setTouchInput(touch) {
    if (call('input_mode', 'number', [ 'number' ], [ Number(touch) ]))
        dirty = true;
}
function syncTextFocus() {
    if (call('text_focus', 'number')) {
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
        if (busy || !selected)
            return;
        if (phase === 0 || phase === 3)
            setTouchInput(event.pointerType === 'touch');
        if (phase === 0) {
            stage.focus({ preventScroll: true });
            stage.setPointerCapture(event.pointerId);
        }
        inputResult(call('pointer', 'string', ['number', 'number', 'number', 'number'], [phase, event.pointerId, ...point(event)]));
        if (phase === 0 || phase === 1)
            syncTextFocus();
    });
}
stage.addEventListener('lostpointercapture', event => {
    inputResult(call('pointer', 'string', ['number', 'number', 'number', 'number'], [2, event.pointerId, ...point(event)]));
});
function key(event) {
    if (busy || !selected || event.isComposing || composing)
        return;
    const editing = document.activeElement === editor;
    if (editing && event.key === 'Backspace') {
        event.preventDefault();
        inputResult(call('key', 'string', ['number'], [7]));
        return;
    }
    if (editing && event.key !== 'Tab' && event.key !== 'Enter')
        return;
    const action = {
        ArrowLeft : 0,
        ArrowRight : 1,
        ArrowUp : 2,
        ArrowDown : 3,
        Tab : event.shiftKey ? 5 : 4,
        Enter : 8,
        ' ' : 6
    }[event.key];
    if (action !== undefined) {
        event.preventDefault();
        if (!editing)
            setTouchInput(false);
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
    if (!editor.value || !selected || busy)
        return;
    inputResult(call('text', 'string', ['string'], [editor.value]));
    editor.value = '';
}
editor.addEventListener('compositionstart', () => {
    composing = true;
});
editor.addEventListener('compositionend', () => {
    composing = false;
    commitText();
});
editor.addEventListener('input', event => {
    if (!event.isComposing && !composing)
        commitText();
});
stage.addEventListener('wheel', event => {
    if (busy || !selected)
        return;
    event.preventDefault();
    setTouchInput(false);
    inputResult(call('scroll', 'string', ['number', 'number', 'number', 'number'],
        [...point(event), event.deltaX / 10, event.deltaY / 10]));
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
    fontTask = undefined;
    remoteFailures.clear();
    invalidate();
    void prepareAssets();
};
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
$('fonts').onclick = () => run(downloadFonts);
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
$('save').onclick = () => {
    const url = URL.createObjectURL(new Blob([sourceEditor.value], { type: 'application/json' }));
    const link = document.createElement('a');
    link.href = url;
    link.download = documentName.endsWith('.json') || documentName.endsWith('.jsonc') ? documentName : `${selected || 'ui'}.json`;
    link.click();
    setTimeout(() => URL.revokeObjectURL(url), 1000);
    sourceDirty = false;
};
$('search').oninput = filter;
$('controls').onchange = event => {
    if (!busy && confirmReplace()) {
        try {
            openDefinition(event.target.value);
        } catch (error) {
            compileError = error.message;
            setCompileState(error.message, 'error');
            updateDiagnostics();
        }
    } else {
        event.target.value = selected;
    }
};
$('entry').onchange = event => compileDocument(event.target.value);
$('compile').onclick = () => { if (!busy) compileDocument(); };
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
for (const button of document.querySelectorAll('[data-panel]')) {
    if (button.tagName === 'BUTTON')
        button.onclick = () => $('workspace').dataset.panel = button.dataset.panel;
}
new ResizeObserver(fitCanvas).observe(stage);
canvas.addEventListener('webglcontextlost', event => {
    event.preventDefault();
    conduitAvailable = false;
    setRenderer('software', 'Canvas fallback · WebGL context lost');
    dirty = true;
});
roots = ['/custom', '/vanilla', '/demo'];
try {
    fs.mkdirTree('/custom');
    fs.mkdirTree('/vanilla');
    load();
    setDocument(JSON.stringify(starter, null, 4), 'untitled.json', 'preview.main');
    void prepareAssets();
} catch (error) {
    status('Could not initialize the editor');
    compileError = error.message;
    setCompileState(error.message, 'error');
    updateDiagnostics();
}
requestAnimationFrame(tick);
