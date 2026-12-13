// Bundles the interface into build/: index.html, app.js, app.css.
// Target chrome87: Qt WebEngine 5.15 on the box (see docs/ARCHITECTURE.md).
import * as esbuild from 'esbuild';
import { copyFile, mkdir, readdir } from 'node:fs/promises';

const watch = process.argv.includes('--watch');
const out = 'build';

await mkdir(out, { recursive: true });
for (const f of await readdir('public'))
	await copyFile(`public/${f}`, `${out}/${f}`);
// Inter (SIL OFL 1.1), latin + latin-ext, one variable file each
await mkdir(`${out}/fonts`, { recursive: true });
for (const f of ['inter-latin-wght-normal.woff2', 'inter-latin-ext-wght-normal.woff2'])
	await copyFile(`node_modules/@fontsource-variable/inter/files/${f}`, `${out}/fonts/${f}`);
await copyFile('node_modules/@fontsource-variable/inter/LICENSE', `${out}/fonts/LICENSE-Inter.txt`);
// the fonts of the theme Borg (fonts/README.md)
for (const f of await readdir('fonts'))
	if (f !== 'README.md') await copyFile(`fonts/${f}`, `${out}/fonts/${f}`);

const options = {
	entryPoints: { app: 'src/main.tsx' },
	bundle: true,
	outdir: out,
	format: 'iife',
	// Qt WebEngine 5.15 reports chromium 87 but misses some of its CSS
	// (inset: 0 is ignored on the box); chrome80 makes esbuild lower it
	target: ['chrome80'],
	minify: !watch,
	sourcemap: watch ? 'inline' : false,
	legalComments: 'none',
	define: { 'process.env.NODE_ENV': watch ? '"development"' : '"production"' },
	logLevel: 'info',
};

if (watch) {
	const ctx = await esbuild.context(options);
	await ctx.watch();
	await ctx.serve({ servedir: out, port: 8091 });
	console.log('serving build/ on http://localhost:8091/ (?mock=1 for mock data)');
} else {
	await esbuild.build(options);
}
