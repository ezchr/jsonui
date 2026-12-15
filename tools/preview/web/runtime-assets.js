// Runtime asset selection, independent of the renderer's emergency fonts.
export const javaFontVersion = '1.21.5';
export const javaFontCache = `jsonui-java-font-${javaFontVersion}-v2`;
export const themeFontBase = 'https://raw.githubusercontent.com/Mojang/web-theme-bootstrap/main/assets/fonts/';
export const themeFonts = Object.freeze([
    { name: 'MinecraftTen.ttf', paths: ['font/minecraft-ten.ttf', 'font/MinecraftTen.ttf'] },
    { name: 'MinecraftSeven.ttf', paths: ['font/minecraft-seven.ttf', 'font/MinecraftSeven.ttf'] },
    { name: 'MinecraftFive-Regular.ttf', paths: ['font/minecraft-five.ttf', 'font/MinecraftFive-Regular.ttf', 'font/MinecraftFive.ttf'] }
]);

// Reject HTML error pages, truncated files, unreasonable sizes and invalid table ranges
// before handing downloaded bytes to the native TrueType decoder.
export function validThemeFont(bytes) {
    if (!(bytes instanceof Uint8Array) || bytes.byteLength < 64 || bytes.byteLength > 4 * 1024 * 1024) return false;
    const v = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
    if (v.getUint32(0) !== 0x00010000) return false;
    const count = v.getUint16(4), end = 12 + count * 16;
    if (!count || end > bytes.byteLength) return false;
    const required = new Map([['cmap', 4], ['head', 54], ['hhea', 36], ['hmtx', 4], ['maxp', 6], ['loca', 2], ['glyf', 1]]);
    const tables = new Map();
    for (let i = 0; i < count; ++i) {
        const at = 12 + i * 16, tag = String.fromCharCode(...bytes.subarray(at, at + 4));
        const offset = v.getUint32(at + 8), length = v.getUint32(at + 12);
        if (offset < end || offset > bytes.byteLength || length > bytes.byteLength - offset) return false;
        if (required.has(tag)) {
            if (tables.has(tag) || length < required.get(tag)) return false;
            tables.set(tag, { offset, length });
        }
    }
    if (tables.size !== required.size) return false;
    const head = tables.get('head').offset, hhea = tables.get('hhea').offset;
    const glyphs = v.getUint16(tables.get('maxp').offset + 4), metrics = v.getUint16(hhea + 34), format = v.getInt16(head + 50);
    if (v.getUint32(head + 12) !== 0x5f0f3cf5 || !v.getUint16(head + 18) || !glyphs || !metrics || metrics > glyphs || (format !== 0 && format !== 1) ||
        tables.get('hmtx').length < metrics * 4 + (glyphs - metrics) * 2 || tables.get('loca').length < (glyphs + 1) * (format ? 4 : 2)) return false;
    let previous = 0;
    for (let i = 0; i <= glyphs; ++i) {
        const at = tables.get('loca').offset + i * (format ? 4 : 2);
        const offset = format ? v.getUint32(at) : v.getUint16(at) * 2;
        if (offset < previous || offset > tables.get('glyf').length) return false;
        previous = offset;
    }
    const cmap = tables.get('cmap'), mappings = v.getUint16(cmap.offset + 2);
    if (!mappings || 4 + 8 * mappings > cmap.length) return false;
    for (let i = 0; i < mappings; ++i) {
        const off = v.getUint32(cmap.offset + 8 + i * 8);
        if (off < 4 + mappings * 8 || off > cmap.length - 2) return false;
    }
    return true;
}

export async function fetchThemeFonts({ fetchAsset, hasFont, writeFont }) {
    // All families are independent. A missing optional font cannot block the others.
    return Promise.allSettled(themeFonts.map(async font => {
        if (hasFont(font)) return false;
        const response = await fetchAsset(themeFontBase + font.name);
        const bytes = new Uint8Array(await response.arrayBuffer());
        if (!validThemeFont(bytes)) throw Error(`Invalid ${font.name} font download`);
        await writeFont(font, bytes);
        return true;
    }));
}
export const notoFontUrl = 'https://raw.githubusercontent.com/google/fonts/99c71a05dd6b9e1224bd42d3ecef52ad91f72f65/ofl/notosans/NotoSans%5Bwdth%2Cwght%5D.ttf';

export function fontResourcePath(path) {
    // Native font_system uses font/ and upper-case hex page names.
    const match = /^(texts\/[^/]+\/)?fonts?\/(.+)$/i.exec(path);
    if (!match || !/\.(?:png|tga|ttf|otf|json|fontdata|dat)$/i.test(match[2])) return null;
    const relative = match[2].replace(/^(default8|ascii_sga|notfound|font_metadata|emoticons)(\.[^.]+)$/i, (_, name, ext) => name.toLowerCase() + ext.toLowerCase()).replace(/(^|\/)(glyph_|smooth_)([0-9a-f]{2})(\.[^.]+)$/i,
        (_, prefix, kind, page, ext) => `${prefix}${kind.toLowerCase()}${page.toUpperCase()}${ext.toLowerCase()}`);
    return `${match[1] || ''}font/${relative}`;
}

export function primaryBitmap(path) {
    return /^(?:texts\/en_US\/)?font\/default8\.(?:png|tga)$/i.test(fontResourcePath(path) || path);
}

export function runtimeFontPlan(paths) {
    const primary = [], additional = [], language = [];
    for (const path of paths) {
        if (primaryBitmap(path)) primary.push(path);
        else if (fontResourcePath(path) && (!path.startsWith('texts/') || /^texts\/(?:en_US|en_GB)\//i.test(path))) additional.push(path);
        else if (/^texts\/(?:en_US|en_GB)\.lang$/i.test(path)) language.push(path);
    }
    return { primary, additional, language };
}

// Do not decide from a human-readable font description (e.g. GNU Unifont).
// A real primary bitmap is needed, including on low-memory/touch devices.
export function needsMinecraftBitmap(hasPrimaryBitmap) {
    return !hasPrimaryBitmap;
}

function providerPath(id) {
    const match = /^(?:minecraft:)?([a-zA-Z0-9_./-]+)$/.exec(id || '');
    if (!match || match[1].split('/').some(part => !part || part === '..' || part === '.')) return null;
    return `assets/minecraft/font/${match[1]}.json`;
}

export async function bitmapProviders(zip) {
    const names = new Set(zip.names), visited = new Set(), result = [];
    async function visit(path) {
        if (!path || visited.has(path) || visited.size >= 64 || !names.has(path)) return;
        visited.add(path);
        const doc = JSON.parse(new TextDecoder().decode(await zip.read(path)));
        for (const provider of doc.providers || []) {
            if (provider.type === 'reference') await visit(providerPath(provider.id));
            else if (provider.type === 'bitmap' && Array.isArray(provider.chars) && (provider.height ?? 8) === 8 &&
                /^minecraft:font\/[a-zA-Z0-9_.-]+\.png$/.test(provider.file || '')) result.push(provider);
        }
    }
    await visit('assets/minecraft/font/default.json');
    await visit('assets/minecraft/font/include/default.json');
    return result;
}

export function isSaveShortcut(event) {
    return !!(event.ctrlKey || event.metaKey) && !event.altKey && !event.shiftKey &&
        String(event.key).toLowerCase() === 's';
}
