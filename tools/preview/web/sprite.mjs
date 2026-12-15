// Each entry holds a source interval followed by its destination interval.
function samples(origin, span, limit, extent) {
    if (span === 0)
        return [[Math.max(0, Math.min(limit - 1, Math.floor(origin))), 1, 0, extent]];

    const end = origin + span;
    const lower = Math.max(0, Math.min(extent, -origin / span * extent));
    const upper = Math.max(0, Math.min(extent, (limit - origin) / span * extent));
    const intervals = [];
    if (lower > 0)
        intervals.push([0, 1, 0, lower]);
    if (upper > lower) {
        const start = Math.max(0, origin);
        intervals.push([start, Math.min(limit, end) - start, lower, upper - lower]);
    }
    if (upper < extent)
        intervals.push([limit - 1, 1, upper, extent - upper]);
    return intervals;
}

function constantAxis(uv, extent) {
    const texel = Math.max(0, Math.min(extent - 1, uv - .5));
    const start = Math.floor(texel);
    const weight = texel - start;
    return { start, length: weight ? 2 : 1, weight };
}

function filterConstantAxes(image, x, y, surface) {
    const { start: sx, length: sw, weight: wx } = x ?? { start: 0, length: image.width, weight: 0 };
    const { start: sy, length: sh, weight: wy } = y ?? { start: 0, length: image.height, weight: 0 };
    surface.width = sw;
    surface.height = sh;
    const ctx = surface.getContext('2d', { willReadFrequently: true });
    ctx.drawImage(image, sx, sy, sw, sh, 0, 0, sw, sh);
    const input = ctx.getImageData(0, 0, sw, sh).data;
    const result = ctx.createImageData(x ? 1 : sw, y ? 1 : sh);
    const right = wx ? 4 : 0;
    const below = wy ? sw * 4 : 0;
    for (let row = 0; row < result.height; ++row) {
        for (let column = 0; column < result.width * 4; ++column) {
            const i = row * sw * 4 + column;
            const top = input[i] * (1 - wx) + input[i + right] * wx;
            const bottom = input[i + below] * (1 - wx) + input[i + below + right] * wx;
            result.data[row * result.width * 4 + column] = top * (1 - wy) + bottom * wy;
        }
    }
    surface.width = result.width;
    surface.height = result.height;
    ctx.putImageData(result, 0, 0);
    return surface;
}

export function drawSpriteQuad(ctx, image, { src: [sx, sy, sw, sh], dst: [x, y, w, h] }, sampleSurface) {
    if (sw > 0 && sh > 0 && sx >= 0 && sy >= 0 && sx + sw <= image.width && sy + sh <= image.height) {
        ctx.drawImage(image, sx, sy, sw, sh, x, y, w, h);
        return;
    }
    if (ctx.imageSmoothingEnabled && (sw === 0 || sh === 0)) {
        const fixedX = sw === 0 ? constantAxis(sx, image.width) : null;
        const fixedY = sh === 0 ? constantAxis(sy, image.height) : null;
        if (fixedX?.weight || fixedY?.weight) {
            image = filterConstantAxes(image, fixedX, fixedY, sampleSurface);
            if (fixedX)
                sx = .5;
            if (fixedY)
                sy = .5;
        }
    }
    const xs = samples(sx + Math.min(sw, 0), Math.abs(sw), image.width, w);
    const ys = samples(sy + Math.min(sh, 0), Math.abs(sh), image.height, h);
    // Canvas needs a destination transform to preserve a reversed UV axis.
    ctx.save();
    try {
        ctx.translate(x + (sw < 0 ? w : 0), y + (sh < 0 ? h : 0));
        ctx.scale(sw < 0 ? -1 : 1, sh < 0 ? -1 : 1);
        for (const [sourceX, sourceW, destX, destW] of xs) {
            for (const [sourceY, sourceH, destY, destH] of ys) {
                ctx.drawImage(image, sourceX, sourceY, sourceW, sourceH, destX, destY, destW, destH);
            }
        }
    } finally {
        ctx.restore();
    }
}
