// Serves a build folder to this computer only, for the browser test, the
// listening page, and the API reference.
//
// Usage: node serve.mjs <folder> [port]
//
// It prints the address of the folder's listening page, if it has one, and else
// of its `index.html`.

import { existsSync } from 'node:fs';
import { readFile } from 'node:fs/promises';
import { createServer } from 'node:http';
import { extname, join, resolve, sep } from 'node:path';
import { fileURLToPath } from 'node:url';

// Set here, as the system's table can give a script the wrong type.
const contentTypes = {
	'.css': 'text/css; charset=utf-8',
	'.html': 'text/html; charset=utf-8',
	'.js': 'text/javascript; charset=utf-8',
	'.json': 'application/json; charset=utf-8',
	'.mjs': 'text/javascript; charset=utf-8',
	'.wasm': 'application/wasm',
};

/** Resolves to the listening server. Port 0 picks a free one. */
export function serve(folder, port = 0) {
	const root = resolve(folder);
	const server = createServer(async (request, response) => {
		try {
			const { pathname } = new URL(request.url, 'http://localhost');
			const path = join(root, decodeURIComponent(pathname));
			const type = contentTypes[extname(path)];
			if (!path.startsWith(root + sep) || !type) throw new Error('not served');
			const content = await readFile(path);
			response.writeHead(200, { 'Content-Type': type, 'Cache-Control': 'no-store' });
			response.end(content);
		} catch {
			response.writeHead(404);
			response.end();
		}
	});
	return new Promise((done, fail) => {
		server.once('error', fail);
		server.listen(port, '127.0.0.1', () => done(server));
	});
}

if (process.argv[1] && resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
	const [folder, port = '8765'] = process.argv.slice(2);
	if (!folder) {
		console.error('Usage: node serve.mjs <folder> [port]');
		process.exit(2);
	}
	const server = await serve(folder, Number(port));
	const listen = 'listen/index.html';
	const page = existsSync(join(folder, listen)) ? listen : 'index.html';
	console.log(`http://localhost:${server.address().port}/${page}`);
}
