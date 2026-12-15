import { build } from 'esbuild';
import { cp, mkdir } from 'node:fs/promises';
import { resolve, dirname } from 'node:path';
import { fileURLToPath } from 'node:url';

const base = dirname(fileURLToPath(import.meta.url));
const output = resolve(process.argv[2] || 'build-web/site');
const monaco = resolve(base, 'node_modules/monaco-editor');
const outdir = resolve(output, 'monaco');
await mkdir(outdir, { recursive: true });
await build({
    entryPoints: {
        editor: resolve(base, 'monaco/main.js'),
        'editor.worker': resolve(monaco, 'esm/vs/editor/editor.worker.js'),
        'json.worker': resolve(monaco, 'esm/vs/language/json/json.worker.js')
    },
    outdir,
    bundle: true,
    format: 'esm',
    platform: 'browser',
    target: ['es2022'],
    minify: true,
    legalComments: 'linked',
    loader: { '.ttf': 'file', '.woff': 'file', '.woff2': 'file' },
    assetNames: 'assets/[name]-[hash]'
});
await cp(resolve(monaco, 'LICENSE'), resolve(outdir, 'LICENSE.txt'));
