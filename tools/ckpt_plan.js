// Контрольные точки сценариев (runtests.ps1): общее начало нескольких сценариев (загрузка отладочного боя, пролог
// геоскейпа до боя) прогоняется один раз и сохраняется снимком эмулятора (команда save), сценарии начинаются с load.
// Прогон после load побайтно совпадает с непрерывным (снимок — память, процессор, порты TS-Config, SD-карта, частота).
//   node tools/ckpt_plan.js <ключ сборки> <имя1> <имя2> …   (имя+nodma — тот же сценарий с ZC.FaultDmaSpi=1)
// Ключ сборки — хэш oxz.spg и образа карты: снимок годится только для своей сборки (адреса данных переезжают).
// Точка — только после waitmark (экран на месте) и только для начала, общего хотя бы двум сценариям этого прогона,
// или уже лежащего в tmp/ckpt от прошлого прогона той же сборки. Вложенные точки строятся одна из другой.
// Выход: tmp/ckpt/plan.json — { ckpt: [{ id, script, depth }], tests: { имя: путь сценария } }.
'use strict';
const fs = require('fs');
const path = require('path');
const crypto = require('crypto');

const root = path.resolve(__dirname, '..');
const dir = path.join(root, 'tmp', 'ckpt');
fs.mkdirSync(dir, { recursive: true });
const [buildKey, ...names] = process.argv.slice(2);
// другая сборка — старые снимки (по 4 МБ) прочь
const stamp = path.join(dir, 'build.txt');
if (!fs.existsSync(stamp) || fs.readFileSync(stamp, 'utf8') !== buildKey) {
	for (const f of fs.readdirSync(dir)) if (/\.(bin|oxs)$/.test(f)) fs.unlinkSync(path.join(dir, f));
	fs.writeFileSync(stamp, buildKey);
}

const sha = (s) => crypto.createHash('sha1').update(s).digest('hex').slice(0, 16);
const tests = [];
for (const n of names) {
	const m = /^(.+)\+nodma$/.exec(n);
	const file = path.join(root, 'tests', (m ? m[1] : n) + '.oxs');
	if (!fs.existsSync(file)) continue;
	const raw = fs.readFileSync(file, 'utf8').split(/\r?\n/);
	const sets = raw.filter((l) => /^#@set\s/.test(l));
	if (m) sets.push('#@set ZC.FaultDmaSpi=1');
	const cmd = [];                                   // команды: текст и номер строки
	raw.forEach((l, i) => { const t = l.trim(); if (t && !t.startsWith('#')) cmd.push({ t, i }); });
	// места разреза: после waitmark (дальше команды того же сценария)
	const cuts = [];
	cmd.forEach((c, k) => { if (/^waitmark\s/.test(c.t) && k + 1 < cmd.length) cuts.push(k + 1); });
	const base = buildKey + '\n' + sets.join('\n') + '\n';
	const keys = []; let acc = base;
	let ci = 0;
	for (let k = 0; k < cmd.length && ci < cuts.length; k++) {
		acc += cmd[k].t + '\n';
		if (k + 1 === cuts[ci]) { keys.push({ k: k + 1, id: sha(acc) }); ci++; }
	}
	tests.push({ n, raw, sets, cmd, keys });
}

// сколько сценариев делят каждое начало
const cnt = {};
for (const t of tests) for (const x of t.keys) cnt[x.id] = (cnt[x.id] || 0) + 1;
const have = (id) => fs.existsSync(path.join(dir, id + '.bin'));

const ck = {};                                        // id -> { id, k, test, parent }
const plan = { ckpt: [], tests: {} };
// точка сценария — самое глубокое начало, общее хотя бы двум (или уже снятое); нужны только такие точки
const best = new Map();
for (const t of tests) {
	let b = null;
	for (const x of t.keys) if (cnt[x.id] >= 2 || have(x.id)) b = x;
	if (!b) continue;
	best.set(t, b);
	if (!ck[b.id]) ck[b.id] = { id: b.id, k: b.k, test: t, parent: null };
}
// родитель точки — самая глубокая нужная точка того же начала (строится из неё, а не с нуля)
for (const c of Object.values(ck)) {
	for (const x of c.test.keys) if (x.k < c.k && ck[x.id]) c.parent = ck[x.id];
}
for (const [t, b] of best) {
	// сценарий: настройки, load, остаток с места разреза
	const cut = t.cmd[b.k - 1].i;                      // строка waitmark
	const body = [...t.sets, `load tmp/ckpt/${b.id}.bin`, ...t.raw.slice(cut + 1)];
	const out = path.join(dir, 't_' + t.n.replace(/[^\w+]/g, '_') + '.oxs');
	fs.writeFileSync(out, body.join('\n'));
	plan.tests[t.n] = path.relative(root, out);
}
for (const c of Object.values(ck)) {
	if (have(c.id)) continue;                         // снята в прошлом прогоне этой же сборки
	const t = c.test, from = c.parent;
	let lines;
	if (from) lines = [...t.sets, `load tmp/ckpt/${from.id}.bin`, ...t.cmd.slice(from.k, c.k).map((x) => x.t)];
	else lines = [...t.sets, ...t.cmd.slice(0, c.k).map((x) => x.t)];
	lines.push(`save tmp/ckpt/${c.id}.bin`, 'exit 0');
	const s = path.join(dir, c.id + '.oxs');
	fs.writeFileSync(s, lines.join('\n'));
	let depth = 0; for (let p = c.parent; p; p = p.parent) if (!have(p.id)) depth++;
	plan.ckpt.push({ id: c.id, script: path.relative(root, s), depth });
}
fs.writeFileSync(path.join(dir, 'plan.json'), JSON.stringify(plan, null, 1));
console.log(`ckpt: ${plan.ckpt.length} new, ${Object.keys(plan.tests).length} of ${tests.length} tests from checkpoints`);
