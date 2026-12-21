// Makes a zip file that depends only on the files' names and contents, the given
// time, and the release of Node, which compresses them. It holds one folder,
// named as the given one, with its files.
//
// Usage: node make-zip.mjs <folder> <zip file> <time>
//
// The time, in seconds since 1970, is the time of every file in the zip file.

import { readdir, readFile, writeFile } from 'node:fs/promises';
import { basename, join, resolve } from 'node:path';
import { crc32, deflateRawSync } from 'node:zlib';

// The most that a zip file without the Zip64 extension can hold.
const maxFiles = 0xfffe;
const maxBytes = 0xfffffffe;

/** The names of the files under `folder`, relative to it, with `/`. */
async function listFiles(folder, prefix = '') {
	const names = [];
	for (const entry of await readdir(join(folder, prefix), { withFileTypes: true })) {
		const name = prefix + entry.name;
		if (entry.isDirectory()) names.push(...(await listFiles(folder, `${name}/`)));
		else if (entry.isFile()) names.push(name);
		else throw new Error(`Neither a file nor a folder: ${join(folder, name)}`);
	}
	return names;
}

/** The date and time of MS-DOS, in UTC, which a zip file uses. */
function dosDateTime(seconds) {
	const time = new Date(seconds * 1000);
	const year = time.getUTCFullYear();
	if (!Number.isInteger(seconds) || !(year >= 1980 && year <= 2107)) {
		throw new Error(`Not a time that a zip file can hold: ${seconds}`);
	}
	return {
		date: ((year - 1980) << 9) | ((time.getUTCMonth() + 1) << 5) | time.getUTCDate(),
		time: (time.getUTCHours() << 11) | (time.getUTCMinutes() << 5) | (time.getUTCSeconds() >> 1),
	};
}

function checkLimit(value, limit) {
	if (value > limit) throw new Error('Too much for a zip file without the Zip64 extension.');
}

async function makeZip(folder, seconds) {
	const { date, time } = dosDateTime(seconds);
	const top = basename(resolve(folder));
	// In the order of code units, which no locale changes.
	const files = (await listFiles(folder)).sort();
	if (files.length === 0) throw new Error(`No files in ${folder}`);
	checkLimit(files.length, maxFiles);

	const entries = [];
	const directory = [];
	let offset = 0;
	for (const file of files) {
		const path = `${top}/${file}`;
		// Other names would need the flag for UTF-8.
		if (!/^[\x20-\x7e]+$/.test(path)) throw new Error(`Not an ASCII name: ${path}`);
		const name = Buffer.from(path, 'ascii');
		const content = await readFile(join(folder, file));
		const data = deflateRawSync(content, { level: 9 });
		checkLimit(content.length, maxBytes);
		checkLimit(data.length, maxBytes);
		checkLimit(offset, maxBytes);

		// What the local header and the central directory both have. The flags
		// and the length of the extra field stay 0.
		const common = Buffer.alloc(26);
		common.writeUInt16LE(20, 0); // Version needed: 2.0, for deflate.
		common.writeUInt16LE(8, 4); // Deflate.
		common.writeUInt16LE(time, 6);
		common.writeUInt16LE(date, 8);
		common.writeUInt32LE(crc32(content), 10);
		common.writeUInt32LE(data.length, 14);
		common.writeUInt32LE(content.length, 18);
		common.writeUInt16LE(name.length, 22);

		const local = Buffer.alloc(4);
		local.writeUInt32LE(0x04034b50, 0);
		entries.push(local, common, name, data);

		const start = Buffer.alloc(6);
		start.writeUInt32LE(0x02014b50, 0);
		start.writeUInt16LE((3 << 8) | 20, 4); // Made by Unix, version 2.0.
		// No comment, the first disk, and no internal attributes, then a regular
		// file with mode 644, whatever the file's own mode is.
		const end = Buffer.alloc(14);
		end.writeUInt32LE((0o100644 << 16) >>> 0, 6);
		end.writeUInt32LE(offset, 10);
		directory.push(start, common, end, name);

		offset += local.length + common.length + name.length + data.length;
	}

	const directorySize = directory.reduce((size, part) => size + part.length, 0);
	checkLimit(offset, maxBytes);
	checkLimit(directorySize, maxBytes);
	const end = Buffer.alloc(22);
	end.writeUInt32LE(0x06054b50, 0);
	end.writeUInt16LE(files.length, 8);
	end.writeUInt16LE(files.length, 10);
	end.writeUInt32LE(directorySize, 12);
	end.writeUInt32LE(offset, 16);
	return Buffer.concat([...entries, ...directory, end]);
}

const [folder, zipFile, seconds, ...rest] = process.argv.slice(2);
if (seconds === undefined || rest.length !== 0 || !/^[0-9]+$/.test(seconds)) {
	console.error('Usage: node make-zip.mjs <folder> <zip file> <time>');
	process.exit(2);
}
await writeFile(zipFile, await makeZip(folder, Number(seconds)));
