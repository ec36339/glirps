// Runs `test/browser.html` in a headless browser, over the DevTools protocol.
// It fails on a failed check, and on any error or warning in the console.
//
// Usage: node browser-test.mjs <browser> <build-folder>

import { spawn } from 'node:child_process';
import { mkdtemp, readFile, rm } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import { join } from 'node:path';

import { serve } from './serve.mjs';

const [browserPath, buildFolder] = process.argv.slice(2);
if (!browserPath || !buildFolder) {
	console.error('Usage: node browser-test.mjs <browser> <build-folder>');
	process.exit(2);
}

const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));
async function until(what, probe, timeoutMs) {
	const end = Date.now() + timeoutMs;
	while (Date.now() < end) {
		const value = await probe();
		if (value) return value;
		await sleep(100);
	}
	throw new Error(`timed out waiting for ${what}`);
}

const server = await serve(buildFolder);
const profile = await mkdtemp(join(tmpdir(), 'glirps-browser-'));
const browser = spawn(browserPath, [
	'--headless=new', '--mute-audio', '--autoplay-policy=no-user-gesture-required',
	'--no-first-run', '--no-default-browser-check',
	'--remote-debugging-port=0', `--user-data-dir=${profile}`, 'about:blank',
], { stdio: 'ignore' });
const exited = new Promise((resolve) => browser.once('exit', resolve));
let failedToStart;
browser.once('error', (error) => { failedToStart = error; });

const problems = [];
let socket;
let passed = false;
try {
	const port = await until('the browser', async () => {
		if (failedToStart) throw failedToStart;
		try {
			return (await readFile(join(profile, 'DevToolsActivePort'), 'utf8')).split('\n')[0];
		} catch {
			return null;
		}
	}, 30000);
	const page = await until('a page', async () => {
		const targets = await (await fetch(`http://127.0.0.1:${port}/json/list`)).json();
		return targets.find((target) => target.type === 'page');
	}, 10000);
	socket = new WebSocket(page.webSocketDebuggerUrl);
	await new Promise((resolve, reject) => {
		socket.onopen = resolve;
		socket.onerror = reject;
	});

	let nextId = 0;
	const pending = new Map();
	socket.onmessage = ({ data }) => {
		const message = JSON.parse(data);
		if (message.id) {
			pending.get(message.id)(message);
			pending.delete(message.id);
		} else if (message.method === 'Runtime.exceptionThrown') {
			const { text, exception } = message.params.exceptionDetails;
			problems.push(`exception: ${exception?.description ?? text}`);
		} else if (message.method === 'Runtime.consoleAPICalled'
				&& ['error', 'warning'].includes(message.params.type)) {
			const text = message.params.args.map((arg) => arg.value ?? arg.description).join(' ');
			problems.push(`console ${message.params.type}: ${text}`);
		} else if (message.method === 'Log.entryAdded'
				&& ['error', 'warning'].includes(message.params.entry.level)) {
			const { level, text, url = '' } = message.params.entry;
			problems.push(`log ${level}: ${text} ${url}`);
		}
	};
	const send = (method, params = {}) => new Promise((resolve) => {
		pending.set(++nextId, resolve);
		socket.send(JSON.stringify({ id: nextId, method, params }));
	});
	const evaluate = async (expression) =>
		(await send('Runtime.evaluate', { expression, returnByValue: true })).result.result.value;

	console.log((await send('Browser.getVersion')).result.product);
	await send('Runtime.enable');
	await send('Log.enable');
	await send('Page.enable');
	const origin = `http://localhost:${server.address().port}`;
	await send('Page.navigate', { url: `${origin}/test/browser.html` });
	let report;
	try {
		report = await until('the page to finish', () => evaluate('globalThis.testReport'), 60000);
		console.log(report.lines.join('\n'));
	} catch (error) {
		console.log(String(error));
	}

	// The listening page loads and plays without a problem too.
	await send('Page.navigate', { url: `${origin}/listen/index.html` });
	const button = "document.querySelector('button[data-sound]')";
	await until('the listening page', () => evaluate(`document.readyState === 'complete' && !!${button}`), 10000);
	await evaluate(`${button}.click()`);
	await until('a sound on the listening page',
		() => evaluate("/completed/.test(document.getElementById('log').textContent)"), 20000);

	if (problems.length > 0) console.log(`Console problems:\n${problems.join('\n')}`);
	passed = report?.passed === true && problems.length === 0;
	await send('Browser.close');
} catch (error) {
	console.log(String(error));
	if (problems.length > 0) console.log(`Console problems:\n${problems.join('\n')}`);
} finally {
	socket?.close();
	browser.kill();
	if (!failedToStart) await Promise.race([exited, sleep(5000)]);
	server.close();
	// The browser may hold files in its profile a little longer.
	await rm(profile, { recursive: true, force: true, maxRetries: 10, retryDelay: 200 }).catch(() => {});
}
console.log(passed ? 'Browser test passed.' : 'Browser test failed.');
process.exit(passed ? 0 : 1);
