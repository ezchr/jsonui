import * as monaco from 'monaco-editor/esm/vs/editor/editor.api.js';
import 'monaco-editor/esm/vs/editor/editor.all.js';
import 'monaco-editor/esm/vs/language/json/monaco.contribution.js';

self.MonacoEnvironment = {
    getWorker(_, label) {
        const file = label === 'json' ? 'json.worker.js' : 'editor.worker.js';
        return new Worker(new URL(file, import.meta.url), { type: 'module' });
    }
};

export { monaco };
