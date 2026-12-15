export function zipReader(bytes) {
    const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
    let eocd = -1;
    for (let i = bytes.length - 22; i >= Math.max(0, bytes.length - 65557); --i) {
        if (view.getUint32(i, true) === 0x06054b50 && i + 22 + view.getUint16(i + 20, true) === bytes.length) {
            eocd = i;
            break;
        }
    }
    if (eocd < 0)
        throw Error('ZIP directory not found');
    const count = view.getUint16(eocd + 10, true);
    if (view.getUint16(eocd + 4, true) || view.getUint16(eocd + 6, true) || count === 65535)
        throw Error('Unsupported ZIP format');
    let at = view.getUint32(eocd + 16, true);
    const entries = new Map(), decoder = new TextDecoder();
    for (let i = 0; i < count; ++i) {
        if (at + 46 > bytes.length || view.getUint32(at, true) !== 0x02014b50)
            throw Error('Invalid ZIP directory');
        const flags = view.getUint16(at + 8, true), method = view.getUint16(at + 10, true);
        const compressed = view.getUint32(at + 20, true), size = view.getUint32(at + 24, true);
        const nameSize = view.getUint16(at + 28, true), extra = view.getUint16(at + 30, true), comment = view.getUint16(at + 32, true);
        const offset = view.getUint32(at + 42, true);
        if (at + 46 + nameSize + extra + comment > bytes.length)
            throw Error('Invalid ZIP directory size');
        const name = decoder.decode(bytes.subarray(at + 46, at + 46 + nameSize));
        entries.set(name, { flags, method, compressed, size, offset });
        at += 46 + nameSize + extra + comment;
    }
    return {
        names: [...entries.keys()],
        size(name) { return entries.get(name)?.size; },
        async read(name) {
            const entry = entries.get(name);
            if (!entry || entry.flags & 1 || entry.size > 32 * 1024 * 1024)
                throw Error('Missing or oversized ZIP entry');
            const { offset, compressed, size, method } = entry;
            if (offset + 30 > bytes.length || view.getUint32(offset, true) !== 0x04034b50)
                throw Error('Invalid ZIP local header');
            const start = offset + 30 + view.getUint16(offset + 26, true) + view.getUint16(offset + 28, true);
            if (start + compressed > bytes.length)
                throw Error('ZIP entry exceeds file');
            const data = bytes.subarray(start, start + compressed);
            if (method === 0 && compressed === size)
                return data.slice();
            if (method !== 8)
                throw Error('Unsupported ZIP compression');
            const reader = new Blob([data]).stream().pipeThrough(new DecompressionStream('deflate-raw')).getReader();
            const result = new Uint8Array(size);
            let used = 0;
            try {
                for (;;) {
                    const part = await reader.read();
                    if (part.done)
                        break;
                    if (used + part.value.length > size)
                        throw Error('ZIP expansion exceeds advertised size');
                    result.set(part.value, used);
                    used += part.value.length;
                }
            }
            finally {
                await reader.cancel();
            }
            if (used !== size)
                throw Error('ZIP size mismatch');
            return result;
        }
    };
}
