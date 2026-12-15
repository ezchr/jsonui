import { emergencyGlyphs } from './fallback-glyphs.js';
// Bedrock default8 sheet order (not a CP437 or Unicode-linear atlas).
const default8Rows = [
    "\u00c0\u00c1\u00c2\u00c8\u00ca\u00cb\u00cd\u00d3\u00d4\u00d5\u00da\u00df\u00e3\u00f5\u011f\u0130",
    "\u0131\u0152\u0153\u015e\u015f\u0174\u0175\u017e\u0207\u00a7\u00a9\u2122\u00ae\u2013\u2018\u2019",
    " !\"#$%&'()*+,-./",
    "0123456789:;<=>?",
    "@ABCDEFGHIJKLMNO",
    "PQRSTUVWXYZ[\\]^_",
    "`abcdefghijklmno",
    "pqrstuvwxyz{|}~\u201c",
    "\u00c7\u00fc\u00e9\u00e2\u00e4\u00e0\u00e5\u00e7\u00ea\u00eb\u00e8\u00ef\u00ee\u00ec\u00c4\u00c5",
    "\u00c9\u00e6\u00c6\u00f4\u00f6\u00f2\u00fb\u00f9\u00ff\u00d6\u00dc\u00a2\u00a3\u00a5\u20a7\u0192",
    "\u00e1\u00ed\u00f3\u00fa\u00f1\u00d1\u00aa\u00ba\u00bf\u201d\u00ac\u00bd\u00bc\u00a1\u00ab\u00bb",
    "\u2591\u2592\u2593\u2502\u2524\u2561\u2562\u2556\u2555\u2563\u2551\u2557\u255d\u255c\u255b\u2510",
    "\u2514\u2534\u252c\u251c\u2500\u253c\u255e\u255f\u255a\u2554\u2569\u2566\u2560\u2550\u256c\u2567",
    "\u2568\u2564\u2565\u2559\u2558\u2552\u2553\u256b\u256a\u2518\u250c\u2588\u2584\u258c\u2590\u2580",
    "\u03b1\u03b2\u0393\u03c0\u03a3\u03c3\u03bc\u03c4\u03a6\u0398\u03a9\u03b4\u221e\u2205\u2208\u2229",
    "\u2261\u00b1\u2265\u2264\u2320\u2321\u00f7\u2248\u00b0\u2219\u00b7\u221a\u207f\u00b2\u25a0\u2014",
];

const colors = {
    0: '#000000', 1: '#0000aa', 2: '#00aa00', 3: '#00aaaa',
    4: '#aa0000', 5: '#aa00aa', 6: '#ffaa00', 7: '#aaaaaa',
    8: '#555555', 9: '#5555ff', a: '#55ff55', b: '#55ffff',
    c: '#ff5555', d: '#ff55ff', e: '#ffff55', f: '#ffffff',
    g: '#ddd605', h: '#e3d4d1', i: '#cecaca', j: '#443a3b',
    m: '#971607', n: '#b4684d', p: '#deb12d', q: '#47a036',
    s: '#2cbaa8', t: '#21497b', u: '#9a5cc6', v: '#eb7114'
};

export function fontKind(value) {
    const key = String(value || '').toLowerCase().replace(/[_ -]/g, '');
    return ({ minecraftten: 1, minecraftseven: 2, minecraftfive: 3, minecraftfiveregular: 3 })[key] || 0;
}

// Cell index of each character in Bedrock's default8 sheet.
export function bedrockSheetIndex() {
    const index = new Map();
    default8Rows.forEach((row, r) => Array.from(row).forEach((char, c) => {
        if (!index.has(char)) index.set(char, r * 16 + c);
    }));
    return index;
}

export function bedrockRows() {
    return default8Rows.slice();
}

export function inkBounds(data, width, x, y, w, h) {
    let first = w;
    let last = -1;
    for (let row = 0; row < h; ++row) {
        for (let col = 0; col < w; ++col) {
            if (data[((y + row) * width + x + col) * 4 + 3]) {
                first = Math.min(first, col);
                last = Math.max(last, col);
            }
        }
    }
    return last < first ? null : { first, last };
}

export function atlasGlyphs(image, data, rows, height = 8, ascent = 7, mode = 'bitmap') {
    const cells = rows.map(row => Array.from(row));
    const columns = cells[0]?.length || 0;
    if (!columns || cells.some(row => row.length !== columns) ||
        image.width % columns || image.height % cells.length)
        return new Map();
    const w = image.width / columns;
    const h = image.height / cells.length;
    const unit = height / h;
    const result = new Map();
    for (let row = 0; row < cells.length; ++row) {
        for (let col = 0; col < columns; ++col) {
            const char = cells[row][col];
            if (char === '\0' || char === ' ' || char === '\t')
                continue;
            const x = col * w;
            const y = row * h;
            const bounds = inkBounds(data, image.width, x, y, w, h);
            if (!bounds)
                continue;
            const trim = mode === 'page' ? bounds.first : 0;
            const width = bounds.last - trim + 1;
            const colored = mode === 'page' && char.codePointAt(0) >= 0xe000 && char.codePointAt(0) <= 0xf8ff;
            const factor = colored ? 1 : mode === 'bedrock' || mode === 'page' ? 8 / w : unit;
            const glyph = {
                image, x: x + trim, y, w: width, h,
                width: width * factor, height: h * factor,
                advance: (mode === 'bitmap' ? Math.round(width * factor) : width * factor) + 1,
                left: mode === 'page' ? factor : 0,
                top: colored ? (8 - h) / 2 : 7 - ascent,
                colored
            };
            result.set(char, glyph);
        }
    }
    return result;
}

export function styledCharacters(text, color, state = { color, bold: false, italic: false, obfuscated: false }, options = {}) {
    const characters = Array.from(text);
    const result = [];
    for (let i = 0; i < characters.length; ++i) {
        const char = characters[i];
        if (char === '\u00a7' && i + 1 < characters.length) {
            const code = characters[i + 1].toLowerCase();
            if (Object.hasOwn(colors, code)) {
                if (!options.ignoreColors) state.color = colors[code];
            } else if (code === 'r') {
                Object.assign(state, { color, bold: false, italic: false, obfuscated: false });
            } else if (code === 'l') {
                state.bold = true;
            } else if (code === 'o') {
                state.italic = true;
            } else if (code === 'k') {
                state.obfuscated = true;
            } else {
                result.push({ char, ...state });
                continue;
            }
            if (options.showSymbol) { result.push({ char, ...state }, { char: characters[i + 1], ...state }); }
            ++i;
            continue;
        }
        result.push({ char, ...state });
    }
    return result;
}

export function darken(color) {
    return /^#[0-9a-f]{6}$/i.test(color) ? '#' + [1, 3, 5].map(i =>
        Math.floor(parseInt(color.slice(i, i + 2), 16) / 4).toString(16).padStart(2, '0')).join('') : '#222222';
}

export class MinecraftFonts {
    constructor(requestPage) {
        this.requestPage = requestPage;
        this.base = new Map();
        this.fallback = new Map();
        this.emergency = new Map();
        const bitmap = document.createElement('canvas');
        bitmap.width = 16 * 8; bitmap.height = 6 * 8;
        const context = bitmap.getContext('2d');
        context.fillStyle = '#fff';
        for (const [index, g] of emergencyGlyphs().entries()) {
            const x = index % 16 * 8, y = Math.floor(index / 16) * 8;
            for (const [row, bits] of g.rows.entries())
                for (let col = 0; col < g.width; ++col)
                    if (bits & (1 << (4 - g.first - col))) context.fillRect(x + col, y + row, 1, 1);
            this.emergency.set(g.char, { image: bitmap, x, y, w: g.width, h: 8, width: g.width, height: 8, advance: g.width + 1, top: 0 });
        }
        this.pages = new Map();
        this.faces = new Map();
        this.tintCache = new WeakMap();
        this.scratch = document.createElement('canvas');
        this.scratchContext = this.scratch.getContext('2d', { willReadFrequently: true });
    }

    pixels(image) {
        this.scratch.width = image.width;
        this.scratch.height = image.height;
        this.scratchContext.drawImage(image, 0, 0);
        return this.scratchContext.getImageData(0, 0, image.width, image.height).data;
    }

    bedrock(image) {
        this.base = image ? atlasGlyphs(image, this.pixels(image), bedrockRows(),
            image.height / image.width * 8, 7, 'bedrock') : new Map();
    }

    provider(image, provider) {
        const glyphs = atlasGlyphs(image, this.pixels(image), provider.chars,
            provider.height || 8, provider.ascent || 7);
        for (const [char, glyph] of glyphs) {
            if (!this.fallback.has(char))
                this.fallback.set(char, glyph);
        }
    }

    page(number, image) {
        if (!image) {
            this.pages.set(number, new Map());
            return;
        }
        const rows = Array.from({ length: 16 }, (_, row) => Array.from({ length: 16 }, (_, col) =>
            String.fromCodePoint(number * 256 + row * 16 + col)).join(''));
        this.pages.set(number, atlasGlyphs(image, this.pixels(image), rows, 8, 7, 'page'));
    }

    glyph(char) {
        if (char === ' ' || char === '\t' || char === '\u00a0')
            return { advance: 4 };
        if (char === '\u200c' || char === '\u200d')
            return { advance: 0 };
        // Use default8 for its actual characters before requesting Unicode pages.
        const base = this.base.get(char);
        if (base)
            return base;
        const code = char.codePointAt(0);
        const page = code >> 8;
        if (page <= 255 && !this.pages.has(page))
            this.requestPage(page);
        return this.pages.get(page)?.get(char) || this.fallback.get(char) || this.emergency.get(char);
    }

    get bedrockReady() {
        return this.base.size > 0 || (this.pages.get(0)?.size || 0) > 0 || this.faces.has(0);
    }

    get ready() {
        return this.bedrockReady || this.fallback.size > 0;
    }

    get description() {
        if (this.base.size) return 'Bedrock default8 bitmap';
        if (this.pages.get(0)?.size) return 'Bedrock Unicode bitmap';
        if (this.faces.has(0)) return 'Bedrock Mojangles font';
        if (this.fallback.size) return 'Java Edition bitmap fallback';
        return 'Emergency bitmap · Minecraft font not loaded';
    }

    family(kind) {
        return this.faces.get(kind) || this.faces.get(0) || this.faces.get(2) || '';
    }

    fontString(kind, scale, style) {
        const family = this.family(kind);
        const decorations = `${style.italic ? 'italic ' : ''}${style.bold ? 'bold ' : ''}`;
        return `${decorations}${(kind === 1 ? 10 : 8) * scale}px ${family ? `"${family}", ` : ''}monospace`;
    }

    layout(context, text, scale, kind, color, state, options) {
        const characters = styledCharacters(text, color, state, options);
        const items = [];
        for (const item of characters) {
            const useVector = this.faces.has(kind) && (kind !== 0 || !this.base.size && !this.pages.get(0)?.size);
            item.glyph = useVector ? null : this.glyph(item.char);
            if (item.glyph) {
                item.advance = (item.glyph.advance + (item.bold && item.glyph.image ? 1 : 0)) * scale;
            } else if (!useVector && this.ready && !this.family(kind)) {
                item.glyph = this.glyph('?');
                item.advance = ((item.glyph?.advance || 6) + (item.bold && item.glyph?.image ? 1 : 0)) * scale;
            }
            // Vector fonts and emergency fallback use complete style runs for kerning and shaping.
            const previous = items.at(-1);
            if (!item.glyph && previous && !previous.glyph && item.color === previous.color &&
                item.bold === previous.bold && item.italic === previous.italic && !item.obfuscated && !previous.obfuscated) {
                previous.char += item.char;
            } else {
                items.push(item);
            }
        }
        let width = 0;
        for (const item of items) {
            if (!item.glyph) {
                context.font = this.fontString(kind, scale, item);
                item.advance = context.measureText(item.char).width;
            }
            width += item.advance;
        }
        return { items, width };
    }

    tinted(glyph, color) {
        if (glyph.colored || color === '#ffffff')
            return { image: glyph.image, x: glyph.x, y: glyph.y };
        let cache = this.tintCache.get(glyph.image);
        if (!cache) {
            cache = new Map();
            this.tintCache.set(glyph.image, cache);
        }
        const key = `${glyph.x}:${glyph.y}:${glyph.w}:${glyph.h}:${color}`;
        if (!cache.has(key)) {
            if (cache.size >= 2048)
                cache.delete(cache.keys().next().value);
            const canvas = document.createElement('canvas');
            canvas.width = glyph.w;
            canvas.height = glyph.h;
            const context = canvas.getContext('2d');
            context.drawImage(glyph.image, glyph.x, glyph.y, glyph.w, glyph.h, 0, 0, glyph.w, glyph.h);
            context.globalCompositeOperation = 'source-in';
            context.fillStyle = color;
            context.fillRect(0, 0, glyph.w, glyph.h);
            cache.set(key, canvas);
        }
        return { image: cache.get(key), x: 0, y: 0 };
    }

    draw(context, layout, x, y, scale, kind, shadow) {
        const transform = context.getTransform();
        const rasterX = Math.abs(transform.a) || 1, rasterY = Math.abs(transform.d) || 1;
        const snapX = n => Math.round(n * rasterX + transform.e) / rasterX - transform.e / rasterX;
        const snapY = n => Math.round(n * rasterY + transform.f) / rasterY - transform.f / rasterY;
        context.imageSmoothingEnabled = false;
        context.textBaseline = 'top';
        for (const item of layout.items) {
            let glyph = item.glyph;
            if (item.obfuscated && glyph?.image) {
                const substitute = this.glyph(String.fromCharCode(33 + Math.floor(Math.random() * 94)));
                if (substitute?.advance === glyph.advance)
                    glyph = substitute;
            }
            const paint = (color, dx, dy) => {
                if (glyph?.image) {
                    const source = this.tinted(glyph, color);
                    context.save();
                    const left = x + dx + (glyph.left || 0) * scale;
                    const top = y + dy + glyph.top * scale;
                    const snappedLeft = snapX(left), snappedTop = snapY(top);
                    context.translate(snappedLeft, snappedTop);
                    if (item.italic)
                        context.transform(1, 0, -.25, 1, glyph.height * scale * .25, 0);
                    const width = Math.max(1 / rasterX, snapX(left + glyph.width * scale) - snappedLeft);
                    const height = Math.max(1 / rasterY, snapY(top + glyph.height * scale) - snappedTop);
                    context.drawImage(source.image, source.x, source.y, glyph.w, glyph.h, 0, 0, width, height);
                    if (item.bold)
                        context.drawImage(source.image, source.x, source.y, glyph.w, glyph.h, Math.max(1 / rasterX, snapX(left + scale) - snappedLeft), 0, width, height);
                    context.restore();
                } else if (!glyph) {
                    context.font = this.fontString(kind, scale, item);
                    context.fillStyle = color;
                    context.fillText(item.char, x + dx, y + dy);
                }
            };
            if (shadow)
                paint(darken(item.color), scale, scale);
            paint(item.color, 0, 0);
            x += item.advance;
        }
    }
}
