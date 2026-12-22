'use strict';

(() => {
	const host = __vimp_host;
	const utf8 = __vimp_utf8;
	const text = __vimp_text;
	const nowMs = __vimp_now;
	const EMPTY = new Uint8Array(0);

	const fresh = () => Object.assign(new Set(), { left: 12000 });

	function some(items, each, seen, rest) {
		const out = [];
		for (const item of items) {
			if (seen.left < 0) {
				out.push(rest(`${items.length - out.length} more`));
				break;
			}
			out.push(each(item));
		}
		return out.join(', ');
	}

	function inspect(x, depth, seen) {
		switch (typeof x) {
			case 'string':
				return depth === 0 ? x : JSON.stringify(x);
			case 'function':
				return `[Function${x.name ? `: ${x.name}` : ' (anonymous)'}]`;
			case 'bigint':
				return `${x}n`;
			case 'symbol':
				return x.toString();
			case 'undefined':
				return 'undefined';
			case 'object':
				break;
			default:
				return String(x);
		}
		if (x === null) return 'null';
		const kind = Object.prototype.toString.call(x);
		if (x instanceof Error || kind === '[object Error]') return x.stack ? String(x.stack) : `${x.name}: ${x.message}`;
		if (seen.has(x)) return '[Circular]';
		if (depth > 8) return Array.isArray(x) ? '[Array]' : '[Object]';
		seen.add(x);
		try {
			const inner = (v) => {
				const s = inspect(v, depth + 1, seen);
				seen.left -= v !== null && typeof v === 'object' ? 8 : s.length + 8;
				return s;
			};
			const more = (n) => `"\u2026 ${n}"`;
			const moreKeys = (n) => `"\u2026": "${n}"`;
			if (Array.isArray(x)) return x.length ? `[ ${some(x, inner, seen, more)} ]` : '[]';
			if (kind === '[object Map]') return `Map(${x.size}) { ${some([...x], ([k, v]) => `${inner(k)} => ${inner(v)}`, seen, more)} }`;
			if (kind === '[object Set]') return `Set(${x.size}) { ${some([...x], inner, seen, more)} }`;
			if (ArrayBuffer.isView(x)) return `${x.constructor.name}(${x.length}) [ ${Array.from(x).slice(0, 50).join(', ')} ]`;
			const keys = Object.keys(x);
			if (!keys.length) return '{}';
			return `{ ${some(keys, (k) => `${/^[A-Za-z_$][\w$]*$/.test(k) ? k : JSON.stringify(k)}: ${inner(x[k])}`, seen, moreKeys)} }`;
		} finally {
			seen.delete(x);
		}
	}

	function format(args) {
		if (typeof args[0] === 'string' && /%[sdifjoO%]/.test(args[0])) {
			let i = 1;
			const first = args[0].replace(/%([sdifjoO%])/g, (m, c) => {
				if (c === '%') return '%';
				if (i >= args.length) return m;
				const v = args[i++];
				if (c === 's') return typeof v === 'string' ? v : inspect(v, 1, fresh());
				if (c === 'd' || c === 'i') return String(c === 'i' ? parseInt(v, 10) : Number(v));
				if (c === 'f') return String(parseFloat(v));
				if (c === 'j') return JSON.stringify(v);
				return inspect(v, 1, fresh());
			});
			args = [first, ...args.slice(i)];
		}
		return args.map((a) => inspect(a, 0, fresh())).join(' ');
	}

	function makeConsole(name) {
		const out = (prefix) => (...args) => {
			host('print', name, prefix + format(args), '', EMPTY);
		};
		const counts = new Map();
		const times = new Map();
		const c = {
			log: out(''),
			info: out(''),
			debug: out(''),
			warn: out('warning: '),
			error: out('error: '),
			trace: (...args) => out('')(...args, new Error('trace').stack.replace(/^Error: trace\n/, '\n')),
			dir: (x) => out('')(x),
			table: (x) => out('')(x),
			assert: (ok, ...args) => {
				if (!ok) out('assertion failed: ')(...args);
			},
			count: (label = 'default') => {
				counts.set(label, (counts.get(label) || 0) + 1);
				out('')(`${label}: ${counts.get(label)}`);
			},
			countReset: (label = 'default') => counts.delete(label),
			time: (label = 'default') => times.set(label, nowMs()),
			timeLog: (label = 'default', ...args) => out('')(`${label}: ${(nowMs() - (times.get(label) ?? nowMs())).toFixed(3)}ms`, ...args),
			timeEnd: (label = 'default') => {
				c.timeLog(label);
				times.delete(label);
			},
			group: () => {},
			groupEnd: () => {},
		};
		return c;
	}

	class TextEncoder {
		get encoding() {
			return 'utf-8';
		}
		encode(s = '') {
			return utf8(String(s));
		}
	}
	class TextDecoder {
		get encoding() {
			return 'utf-8';
		}
		decode(b) {
			if (b === undefined) return '';
			if (b instanceof ArrayBuffer) return text(new Uint8Array(b));
			if (ArrayBuffer.isView(b)) return text(new Uint8Array(b.buffer, b.byteOffset, b.byteLength));
			throw new TypeError('TextDecoder.decode takes an ArrayBuffer or a view of one');
		}
	}

	let nextTimer = 0;

	const api = vimpJs({
		side: 'client',
		host,
		utf8,
		text,
		bytes: (b) => b.slice(),
		globals(res, g) {
			res.timers = new Map();
			const add = (fn, ms, args, every) => {
				if (typeof fn !== 'function') throw new TypeError('the callback must be a function');
				const id = ++nextTimer;
				const wait = Math.max(0, Number(ms) || 0);
				res.timers.set(id, { at: nowMs() + wait, every: every ? Math.max(1, wait) : 0, fn, args });
				return id;
			};
			const clear = (id) => {
				res.timers.delete(id);
			};
			g.setTimeout = (fn, ms, ...args) => add(fn, ms, args, false);
			g.setInterval = (fn, ms, ...args) => add(fn, ms, args, true);
			g.setImmediate = (fn, ...args) => add(fn, 0, args, false);
			g.clearTimeout = clear;
			g.clearInterval = clear;
			g.clearImmediate = clear;
			g.queueMicrotask = (fn) => {
				if (typeof fn !== 'function') throw new TypeError('queueMicrotask takes a function');
				Promise.resolve().then(() => api.guarded(res, '', fn, []));
			};
			g.console = makeConsole(res.name);
			g.TextEncoder = TextEncoder;
			g.TextDecoder = TextDecoder;
			g.global = g;
			g.window = g;
			g.self = g;
		},
		stopped(res) {
			if (res.timers) res.timers.clear();
		},
	});

	function runTimers(res) {
		if (!res.timers || res.timers.size === 0) return;
		const now = nowMs();
		const due = [];
		for (const [id, t] of res.timers) if (t.at <= now) due.push([id, t]);
		due.sort((a, b) => a[1].at - b[1].at);
		for (const [id, t] of due) {
			if (res.stopped) return;
			if (res.timers.get(id) !== t) continue;
			if (t.every) t.at = Math.max(t.at + t.every, now);
			else res.timers.delete(id);
			api.guarded(res, '', t.fn, t.args);
		}
	}

	return {
		start(name, g) {
			api.makeResource(name, g, []);
		},
		stop(name) {
			const r = api.resources.get(name);
			if (r) api.stop(r);
		},
		ref: (name, id, src, payload) => api.callRef(name, id, src, payload),
		tick(name) {
			const r = api.resources.get(name);
			if (!r || r.stopped) return;
			runTimers(r);
			api.tickResource(r);
		},
		native: (name, n) => api.native(name, n),
	};
})();
