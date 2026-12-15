// Test-only remote asset server: never copy the corpus or font files into the published site.
import { readFile } from 'node:fs/promises';
import { deflateSync } from 'node:zlib';
import { createHash } from 'node:crypto';
import { zipReader } from '../web/zip.js';
import { packEntries } from '../web/pack-import.js';
import { javaFontVersion } from '../web/runtime-assets.js';

const ref = '0'.repeat(40);
const remote = `https://raw.githubusercontent.com/Mojang/bedrock-samples/${ref}/resource_pack/`;
const meta = 'https://piston-meta.mojang.com/mc/game/version_manifest_v2.json';
const versionUrl = 'https://piston-meta.mojang.com/test/version.json';
const jarUrl = 'https://piston-data.mojang.com/test/client.jar';
const crc32 = bytes => {
    let crc = 0xffffffff;
    for (const byte of bytes) {
        crc ^= byte;
        for (let i = 0; i < 8; ++i) crc = (crc >>> 1) ^ (crc & 1 ? 0xedb88320 : 0);
    }
    return (crc ^ 0xffffffff) >>> 0;
};
const pngChunk = (name, data) => {
    const chunk = Buffer.alloc(12 + data.length);
    chunk.writeUInt32BE(data.length);
    chunk.write(name, 4, 'ascii');
    Buffer.from(data).copy(chunk, 8);
    chunk.writeUInt32BE(crc32(chunk.subarray(4, 8 + data.length)), 8 + data.length);
    return chunk;
};
// Artificial test-only glyphs, not Minecraft's artwork.
function syntheticSheet() {
    const size = 128, header = Buffer.alloc(13), pixels = Buffer.alloc(size * (1 + size * 4));
    header.writeUInt32BE(size, 0); header.writeUInt32BE(size, 4); header[8] = 8; header[9] = 6;
    for (let y = 0; y < size; ++y) for (let x = 0; x < size; ++x)
        if (x % 8 < 4 && y % 8 < 6) pixels.fill(255, y * (1 + size * 4) + 1 + x * 4, y * (1 + size * 4) + 5 + x * 4);
    return Buffer.concat([Buffer.from([137,80,78,71,13,10,26,10]), pngChunk('IHDR', header), pngChunk('IDAT', deflateSync(pixels)), pngChunk('IEND', Buffer.alloc(0))]);
}
function storedZip(files) {
    const locals = [], directory = [];
    let offset = 0, centralSize = 0;
    for (const [name, bytes] of files) {
        const filename = Buffer.from(name), data = Buffer.from(bytes), crc = crc32(data);
        const local = Buffer.alloc(30), central = Buffer.alloc(46);
        local.writeUInt32LE(0x04034b50); local.writeUInt16LE(20, 4); local.writeUInt32LE(crc, 14);
        local.writeUInt32LE(data.length, 18); local.writeUInt32LE(data.length, 22); local.writeUInt16LE(filename.length, 26);
        central.writeUInt32LE(0x02014b50); central.writeUInt16LE(20, 4); central.writeUInt16LE(20, 6); central.writeUInt32LE(crc, 16);
        central.writeUInt32LE(data.length, 20); central.writeUInt32LE(data.length, 24); central.writeUInt16LE(filename.length, 28); central.writeUInt32LE(offset, 42);
        locals.push(local, filename, data); directory.push(central, filename);
        offset += local.length + filename.length + data.length; centralSize += central.length + filename.length;
    }
    const eocd = Buffer.alloc(22); eocd.writeUInt32LE(0x06054b50); eocd.writeUInt16LE(files.length, 8); eocd.writeUInt16LE(files.length, 10);
    eocd.writeUInt32LE(centralSize, 12); eocd.writeUInt32LE(offset, 16);
    return Buffer.concat([...locals, ...directory, eocd]);
}
export async function runtimeAssetFixtures() {
    if (!process.env.JSONUI_CORPUS_ZIP) throw Error('Set JSONUI_CORPUS_ZIP to an external Bedrock UI archive for browser tests');
    const zip = zipReader(new Uint8Array(await readFile(process.env.JSONUI_CORPUS_ZIP)));
    const entries = packEntries(zip.names.filter(name => !name.endsWith('/')).map(name => ({name, size:zip.size(name)})), 'ui.zip');
    const files = new Map(entries.map(entry => [entry.path, entry.name]));
    const png = syntheticSheet();
    const chars = Array.from({length:16}, (_, row) => Array.from({length:16}, (_, col) => String.fromCharCode(row*16+col)).join(''));
    const jar = storedZip([
        ['assets/minecraft/font/default.json', JSON.stringify({providers:[{type:'reference',id:'minecraft:include/default'}]})],
        ['assets/minecraft/font/include/default.json', JSON.stringify({providers:[{type:'bitmap',file:'minecraft:font/ascii.png',height:8,chars}]})],
        ['assets/minecraft/textures/font/ascii.png', png]
    ]);
    const hudPath = [...files.keys()].find(path => /(^|\/)hud_screen\.json$/i.test(path));
    return {
        async hud() { if (!hudPath) throw Error('HUD fixture unavailable'); return zip.read(files.get(hudPath)); },
        async route(context, origin, { java = false } = {}) {
            const paths = [...files.keys(), ...(!java ? ['font/default8.png'] : [])];
            const requested = new Set();
            await context.route('**/*', async route => {
                const url = route.request().url();
                const reply = (body, contentType) => route.fulfill({body, contentType, headers:{'Access-Control-Allow-Origin':'*'}});
                if (url === origin + '/assets-manifest.json') return reply(JSON.stringify({repository:'Mojang/bedrock-samples',ref,files:paths}), 'application/json');
                if (url.startsWith(origin + '/')) return route.continue();
                if (url.startsWith(remote)) {
                    const path = decodeURIComponent(url.slice(remote.length));
                    requested.add(path);
                    if (!java && path === 'font/default8.png') return reply(png,'image/png');
                    if (files.has(path)) return reply(Buffer.from(await zip.read(files.get(path))),'application/json');
                }
                if (java && url === meta) return reply(JSON.stringify({versions:[{id:javaFontVersion,url:versionUrl}]}),'application/json');
                if (java && url === versionUrl) return reply(JSON.stringify({downloads:{client:{url:jarUrl,size:jar.length,sha1:createHash('sha1').update(jar).digest('hex')}}}),'application/json');
                if (java && url === jarUrl) { requested.add('java-client.jar'); return reply(jar,'application/octet-stream'); }
                return route.abort();
            });
            return requested;
        }
    };
}
