// Resolve both normal resource packs and archives containing only the ui directory.
export function validRelative(path) {
    return typeof path === 'string' && !!path && !path.startsWith('/') && !/[\\:\0]/.test(path) &&
        path.split('/').every(part => part && part !== '..' && part !== '.');
}

export function packEntries(entries, folderName = '') {
    const safe = entries.filter(entry => validRelative(entry.name));
    const manifests = safe.filter(entry => /(^|\/)manifest\.json$/i.test(entry.name));
    const registries = safe.filter(entry => /(^|\/)_ui_defs\.json$/i.test(entry.name));
    const shortest = list => list.sort((a, b) => a.name.length - b.name.length)[0];
    const manifest = shortest(manifests);
    const registry = shortest(registries);
    const uiFile = safe.find(entry => /(^|\/)ui\/[^/]+\.json$/i.test(entry.name));
    const uiArchive = shortest(safe.filter(entry => /(^|\/)__brarchive\/ui\.brarchive$/.test(entry.name)));
    const root = manifest ? manifest.name.slice(0, -'manifest.json'.length) :
        uiArchive ? uiArchive.name.slice(0, -'__brarchive/ui.brarchive'.length) :
        registry ? registry.name.slice(0, -'_ui_defs.json'.length) :
        uiFile ? uiFile.name.slice(0, uiFile.name.lastIndexOf('ui/')) : '';
    // A registry at ui/_ui_defs.json belongs to the pack root, not the UI root.
    const prefix = !manifest && !uiArchive && registry && /(?:^|\/)ui\/$/i.test(root) ? root.slice(0, -3) : root;
    const uiOnly = !manifest && !uiArchive && !uiFile && (!!registry || /^ui(?:\.zip)?$/i.test(folderName) ||
        safe.some(entry => /(?:^|\/)_global_variables\.json$/i.test(entry.name)) ||
        safe.some(entry => /(?:^|\/)[^/]+_screen\.json$/i.test(entry.name)) ||
        (safe.length > 0 && safe.every(entry => /\.json$/i.test(entry.name))));
    const result = new Map();
    for (const entry of safe) {
        if (!entry.name.startsWith(prefix))
            continue;
        let path = entry.name.slice(prefix.length);
        if (uiOnly && /\.json$/i.test(path))
            path = 'ui/' + path;
        const archive = /^__brarchive\/(ui|textures|font|texts)(\/.*)?\.brarchive$/.test(path);
        const metadata = path === 'manifest.json' || path === 'texture_backwards_compatibility_mapping.json';
        if (!validRelative(path) || !(archive || metadata || /^(ui|textures|font|fonts|texts)\//.test(path)))
            continue;
        if (result.has(path))
            throw Error(`Duplicate pack path: ${path}`);
        result.set(path, { ...entry, path });
    }
    return [...result.values()];
}

// Keep the virtual game resolution independent of the browser's physical canvas.
export function previewRaster(width, height, availableWidth, availableHeight, dpr = 1, guiScale = 1, pixelPerfect = false, maxDimension = 4096) {
    dpr = Number.isFinite(dpr) && dpr > 0 ? dpr : 1;
    guiScale = Number.isFinite(guiScale) && guiScale > 0 ? guiScale : 1;
    const guiWidth = width / guiScale, guiHeight = height / guiScale;
    const fit = Math.max(.01, Math.min(availableWidth * dpr / guiWidth, availableHeight * dpr / guiHeight));
    const maximum = Math.min(maxDimension / guiWidth, maxDimension / guiHeight);
    // At integer scale all glyph texels and UI pixels have uniform size. Fit mode is optional.
    const limit = Math.min(fit, maximum);
    const scale = pixelPerfect && maximum >= 1 ? Math.max(1, Math.floor(limit + 1e-6)) : limit;
    const w = Math.max(1, Math.round(guiWidth * scale));
    const h = Math.max(1, Math.round(guiHeight * scale));
    const display = Math.min(1, fit / scale);
    return { width: w, height: h, cssWidth: w * display / dpr, cssHeight: h * display / dpr, scale };
}

// Exact spelling wins. Case fallback must be unique, matching the native asset resolver.
export function caseIndex(paths) {
    const folded = new Map();
    for (const path of paths) {
        const key = path.toLowerCase();
        if (!folded.has(key)) folded.set(key, path);
        else if (folded.get(key) !== path) folded.set(key, null);
    }
    return folded;
}

export function casePath(paths, folded, path) {
    return paths.has(path) ? path : folded.get(path.toLowerCase()) || null;
}
