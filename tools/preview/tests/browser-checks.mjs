// Shared diagnostics for the real assembled-site tests. Expected offline asset
// failures are not fatal; a failed compile or raster pass is.
export function observeBrowser(page, origin, errors = []) {
    const messages = [];
    const record = message => {
        messages.push(message);
        if (messages.length > 30) messages.shift();
    };
    page.on('pageerror', error => { errors.push(error.message); record(`pageerror: ${error.stack || error.message}`); });
    page.on('console', message => {
        if (message.type() === 'error') record(`console: ${message.text()}`);
    });
    page.on('requestfailed', request => {
        if (request.url().startsWith(origin + '/')) record(`request: ${request.url()} ${request.failure()?.errorText}`);
    });
    page.on('response', response => {
        if (response.url().startsWith(origin + '/') && response.status() >= 400)
            record(`HTTP ${response.status()}: ${response.url()}`);
    });
    return messages;
}

export async function previewDiagnostics(page, messages) {
    const state = await page.evaluate(() => {
        const get = id => document.getElementById(id);
        return {
            status: get('status')?.textContent,
            compile: get('compile-state')?.textContent,
            compileState: get('compile-state')?.dataset.state,
            entry: get('entry')?.value,
            renderer: get('renderer')?.textContent,
            renderState: get('stage')?.dataset.renderState,
            draws: get('draw-count')?.textContent,
            templates: get('control-count')?.textContent,
            editor: get('editor-engine')?.textContent,
            assets: get('asset-state')?.textContent,
            diagnostics: get('diagnostics')?.textContent?.slice(0, 4000)
        };
    }).catch(error => ({ inspectionError: error.message }));
    return JSON.stringify({ ...state, browserMessages: messages }, null, 2);
}

// Return on either success or an explicit terminal failure, rather than waiting
// the full timeout when the page has already reported a broken engine.
export async function waitPreview(page, messages, phase, conditions = {}) {
    try {
        const result = await page.waitForFunction(options => {
            const get = id => document.getElementById(id);
            const compile = get('compile-state');
            if (compile?.dataset.state === 'error') return 'compile error';
            const render = get('stage')?.dataset.renderState;
            if (render === 'error') return 'render error';
            if (compile?.dataset.state !== 'ok') return false;
            if (options.entry && get('entry')?.value !== options.entry) return false;
            if (options.templates && parseInt(get('control-count')?.textContent) < options.templates) return false;
            if (options.templates && !Number.isFinite(parseInt(get('control-count')?.textContent))) return false;
            const counts = get('draw-count')?.textContent || '';
            if (options.rendered || options.draws || options.glyphs || options.commands) {
                if (render !== 'ok') return false;
                if (options.draws && Number(counts.match(/(\d+) draws/)?.[1] || 0) < options.draws) return false;
                if (options.glyphs && Number(counts.match(/(\d+) glyphs/)?.[1] || 0) < options.glyphs) return false;
                if (options.commands && (globalThis.jsonuiPreviewFrame?.()?.draws?.length || 0) < options.commands) return false;
            }
            if (options.editor && get('editor-engine')?.textContent !== options.editor) {
                if (get('editor-engine')?.textContent === 'Basic editor') return 'Monaco initialization failed';
                return false;
            }
            return 'ok';
        }, conditions, { timeout: 90000 });
        const outcome = await result.jsonValue();
        await result.dispose();
        if (outcome !== 'ok') throw Error(outcome);
    } catch (error) {
        throw Error(`${phase}: ${error.message}\n${await previewDiagnostics(page, messages)}`, { cause: error });
    }
}
