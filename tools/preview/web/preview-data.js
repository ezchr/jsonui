// JSONC for UI metadata/completion and host data. Preserve comment-looking text in strings.
export function parseJsonc(source) {
    const stripped = String(source).replace(/^\uFEFF/, '').replace(/"(?:\\[\s\S]|[^"\\])*"|\/\/[^\r\n]*|\/\*[\s\S]*?\*\//g,
        token => token.startsWith('/') ? token.replace(/[^\r\n]/g, ' ') : token);
    return JSON.parse(stripped.replace(/"(?:\\[\s\S]|[^"\\])*"|,\s*(?=[}\]])/g,
        token => token.startsWith(',') ? token.slice(1) : token));
}

// Native $variables ($desktop_screen, $touch, safe-zone sizes, ...) come from the engine's
// platform profile; host data only carries #bindings, screen $variables and collections.
const platforms = Object.freeze({ desktop: 'windows_desktop', pocket: 'pocket_phone', tablet: 'pocket_tablet',
    gamepad: 'windows_gamepad', console: 'xbox', education: 'education', none: 'windows_desktop' });

export function platformForProfile(profile) {
    return platforms[profile] || platforms.desktop;
}

export function hostPayload(source) {
    const data = parseJsonc(source);
    if (!data || typeof data !== 'object' || Array.isArray(data))
        throw Error('Host data must be a JSON object');
    return JSON.stringify(data);
}

export function documentDefinitions(source, scope = 'preview') {
    let data;
    try { data = parseJsonc(source); }
    catch { try { data = parseJsonc(`{\n${source}\n}`); } catch { return []; } }
    if (!data || typeof data !== 'object' || Array.isArray(data))
        return [];
    const namespace = typeof data.namespace === 'string' ? data.namespace : scope;
    return Object.entries(data).filter(([key, value]) => key !== 'namespace' && !key.startsWith('$') &&
        value && typeof value === 'object' && !Array.isArray(value))
        .map(([key]) => `${namespace}.${key.split('@')[0]}`);
}
