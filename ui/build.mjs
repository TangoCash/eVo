// Bundles the interface into build/: index.html, app.js, app.css; the web
// interface (src/webif) into build/webif/.
// Target chrome80: written for Qt WebEngine 5.15 (chromium 87) first; WPE
// WebKit 2.54 on the box now takes it as well (see docs/ARCHITECTURE.md).
import * as esbuild from 'esbuild';
import { copyFile, mkdir, readdir, writeFile } from 'node:fs/promises';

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

// the web interface's page (http://box:8090/webif/; evod serves index.html of a directory)
await mkdir(`${out}/webif`, { recursive: true });
await writeFile(
	`${out}/webif/index.html`,
	`<!doctype html>
<html lang="de">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>evo</title>
<style>
@font-face { font-family: 'Inter Variable'; font-style: normal; font-display: swap; font-weight: 100 900;
  src: url(../fonts/inter-latin-wght-normal.woff2) format('woff2-variations'); }
</style>
<link rel="stylesheet" href="webif.css">
</head>
<body>
<div id="root"></div>
<script src="webif.js"></script>
</body>
</html>
`,
);

const options = {
	entryPoints: { app: 'src/main.tsx', 'webif/webif': 'src/webif/main.tsx' },
	bundle: true,
	outdir: out,
	format: 'iife',
	// conservative: Qt WebEngine 5.15 missed some of chromium 87's CSS
	// (inset: 0); chrome80 makes esbuild lower it, WPE takes both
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
