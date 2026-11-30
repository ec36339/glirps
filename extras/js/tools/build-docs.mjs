// Builds the API reference of the TypeScript API as a website. It needs no
// Emscripten.
//
// Usage: node build-docs.mjs <folder>
//
// The folder gets the website. It must be new, empty, or hold the last website
// built there. The site works only over HTTP, not as files opened in a
// browser.
//
// typeref, which makes the pages, shows no comments on members of a union or an
// intersection, or of an object type nested in another type. Describe such
// members in the comment of the declaration or member around them.

import { execFileSync } from 'node:child_process';
import { rmSync } from 'node:fs';
import { join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { build } from 'typeref';

const [output] = process.argv.slice(2);
if (!output) {
	console.error('Usage: node build-docs.mjs <folder>');
	process.exit(2);
}
const site = resolve(output);
const root = fileURLToPath(new URL('..', import.meta.url));

// The pages are made from type declarations. typeref documents only those
// inside the package folder.
const declarations = 'out/docs-lib';
rmSync(join(root, declarations), { recursive: true, force: true });
try {
	// With declaration maps, the source links lead to the TypeScript.
	execFileSync(process.execPath, [
		join(root, 'node_modules/typescript/bin/tsc'),
		'--project', 'tsconfig.lib.json',
		'--outDir', declarations,
		'--emitDeclarationOnly',
		'--declarationMap',
	], { cwd: root, stdio: 'inherit' });
} catch {
	// `tsc` has said what is wrong.
	process.exit(1);
}

const git = (...args) => execFileSync('git', args, { cwd: root, encoding: 'utf8' }).trim();
// The commit that was built. A build with local changes says so.
const commit = git('rev-parse', '--short', 'HEAD') + (git('status', '--porcelain') ? '-dirty' : '');

const pages = await build(root, {
	name: `GLIRPS for JavaScript (${commit})`,
	entryPoints: [`${declarations}/lib/glirps.d.ts`],
	out: site,
});

// typeref succeeds even if it documents next to nothing.
for (const page of ['index.html', 'classes/Synth.html', 'interfaces/SoundProgram.html']) {
	if (!pages.includes(page)) {
		console.error(`The site has no page ${page}.`);
		process.exit(1);
	}
}
console.log(`Wrote ${pages.length} files to ${site}.`);
