#!/usr/bin/env node
/* mcpe-servers -- makes worlds that outlive the tab that asked for one.
 *
 * The lobby is the board and the switch; this is the only thing that starts a
 * process or owns a directory, and the two talk through a file and a signal
 * rather than through each other. That split is deliberate: the lobby is
 * reachable from the internet and spends its day handling datagrams from
 * strangers, and it should not also be the thing that can spawn.
 *
 *     POST /create  {name, password?}   -> starts a world, returns its id
 *     GET  /list                        -> what is running
 *     POST /stop    {id, key}           -> stops one (operator key)
 *
 * It writes MCPE_SERVERS_FILE, which the lobby reads, and sends the lobby a
 * SIGHUP so it reloads without dropping the players already in a world.
 *
 * It supervises its own children rather than writing systemd units, so it needs
 * no privilege at all: no sudo rule, no polkit policy, nothing that could be
 * turned into more than it was meant to be. The cost is that a server dies when
 * this does, which is why it writes its state down and restarts what it finds.
 */

'use strict';

const http = require('http');
const crypto = require('crypto');
const fs = require('fs');
const path = require('path');
const { spawn } = require('child_process');

const NAME    = 'mcpe-servers';
const VERSION = '1';
const PORT    = Number(process.env.MCPE_MANAGER_PORT || 8478);
const HOST    = process.env.MCPE_MANAGER_HOST || '127.0.0.1';

/** The game binary. Without it this refuses to start rather than 500 per call. */
const BIN = process.env.MCPE_SERVER_BIN || '';

/** Where worlds live. One directory per server, named by its id. */
const ROOT = process.env.MCPE_SERVERS_ROOT || '';

/** The file the lobby reads, and the process to nudge once it changes. */
const SERVERS_FILE = process.env.MCPE_SERVERS_FILE || '';
const LOBBY_PIDFILE = process.env.MCPE_LOBBY_PIDFILE || '';

/* Ceilings. Anyone who can reach the page can reach /create, so every one of
 * these is the difference between a feature and a way to fill a disk.
 *
 * The port range is fixed and small on purpose: it is what the firewall rule is
 * written against, and a server that cannot get a port from it is a server that
 * does not start rather than one that lands somewhere unexpected. */
const MAX_SERVERS  = Number(process.env.MCPE_MAX_SERVERS || 8);
const MAX_AWAKE    = Number(process.env.MCPE_MAX_AWAKE || 24);
const PORT_FIRST   = Number(process.env.MCPE_PORT_FIRST || 19150);
const PORT_LAST    = Number(process.env.MCPE_PORT_LAST  || 19199);
const MAX_BODY     = 4096;
const MAX_SKIN_BODY = 96 * 1024;
const MAX_SKIN_BYTES = 64 * 1024;
const SKIN_PRESETS = new Set([
	'steve', 'alex', 'tuxedo', 'knight', 'creeper',
	'enderman', 'astronaut', 'miner', 'zombie', 'pigman'
]);
const SKINS_DIR = path.join(ROOT, 'skins');
const UPDATE_NOTICE_FILE = path.join(ROOT, 'update-notice.json');
const WEB_PRESENCE_TTL_MS = 25000;
const webPresence = new Map(); // lowerUser -> lastSeenMs
let updateNoticeCache = { checkedAt: 0, mtimeMs: -1, data: null };

function findAccountByLower(key) {
	return accounts.get(String(key || "").toLowerCase()) || null;
}

function touchPresence(acc) {
	if (!acc || !acc.user) return;
	webPresence.set(acc.user.toLowerCase(), Date.now());
}

function isWebOnline(userKey, now) {
	const ts = webPresence.get(userKey);
	return !!ts && (now - ts) < WEB_PRESENCE_TTL_MS;
}

function customSkinPath(userKey) {
	return path.join(SKINS_DIR, userKey + '.png');
}

function hasCustomSkinFile(userKey) {
	try { return fs.existsSync(customSkinPath(userKey)); } catch (e) { return false; }
}

function normalizeSkinName(v) {
	const s = typeof v === 'string' ? v.trim().toLowerCase() : '';
	if (s === 'custom' || SKIN_PRESETS.has(s)) return s;
	return 'steve';
}

function readUpdateNotice() {
	const now = Date.now();
	if (now - updateNoticeCache.checkedAt < 1000) return updateNoticeCache.data;
	updateNoticeCache.checkedAt = now;
	try {
		const st = fs.statSync(UPDATE_NOTICE_FILE);
		if (st.mtimeMs !== updateNoticeCache.mtimeMs) {
			updateNoticeCache.mtimeMs = st.mtimeMs;
			const raw = JSON.parse(fs.readFileSync(UPDATE_NOTICE_FILE, 'utf8'));
			updateNoticeCache.data = (raw && typeof raw === 'object') ? raw : null;
		}
	} catch (e) {
		updateNoticeCache.mtimeMs = -1;
		updateNoticeCache.data = null;
	}
	return updateNoticeCache.data;
}

/* A world with nobody in it is a world that should not still be costing a
 * process and a disk. The lobby knows who is connected; this only knows how
 * long ago it was told somebody was, so the page reports activity and this
 * reaps on silence. Generous, because "nobody is playing right now" is the
 * ordinary state of a server people come back to in the evening. */
const IDLE_MS  = Number(process.env.MCPE_SERVER_IDLE || 6 * 60 * 60 * 1000);
const SWEEP_MS = Number(process.env.MCPE_SERVER_SWEEP || 5 * 60 * 1000);

/** Stopping somebody else's world is an operator action, not a visitor's. */
const OPERATOR_KEY = process.env.MCPE_OPERATOR_KEY || '';

/* Creating a world costs a process and a directory, so it is rate limited by
 * source in a way that listing is not. Not a security boundary -- a source is
 * an IP and a phone network is one IP -- just a brake. */
const CREATE_PER_HOUR = Number(process.env.MCPE_CREATE_PER_HOUR || 6);

/* Accounts.
 *
 * Until now a world was owned by a *browser*: /create handed back a secret and
 * whichever localStorage held it could delete the world. That is the most that
 * can be checked without accounts, and it is not much -- clear your site data
 * and your worlds are nobody's, open the page on your phone and they are not
 * yours there either.
 *
 * An account is a name and a password and nothing else. No email, no recovery,
 * no profile: this is a login for the server list on a Minecraft build from
 * 2013, and every field that is not here is a field that cannot leak. It buys
 * exactly three things -- ownership that follows you between devices, a name
 * other players see, and a cap so one person cannot fill the box.
 *
 * Deliberately not a login for the *game*. Single player, joining, and hosting
 * your own tab all work signed out, exactly as they did.
 */
const ACCOUNTS_FILE = process.env.MCPE_ACCOUNTS_FILE || path.join(ROOT || '.', 'accounts.json');
const CHAT_FILE     = process.env.MCPE_CHAT_FILE || path.join(ROOT || '.', 'chat.json');
const DMS_FILE      = process.env.MCPE_DMS_FILE || path.join(ROOT || '.', 'dms.json');
const MODCHAT_FILE  = process.env.MCPE_MODCHAT_FILE || path.join(ROOT || '.', 'modchat.json');
const MODCHAT_NOTIFY_FILE = process.env.MCPE_MODCHAT_NOTIFY_FILE || path.join(ROOT || '.', 'modchat_notify.txt');
const MAX_MODCHAT   = 300;
const MAX_DM_THREAD = 100;
const MAX_FRIENDS   = 200;
const MODERATION_FILE = process.env.MCPE_MODERATION_FILE || path.join(ROOT || '.', 'moderation.txt');
const MAX_CHAT      = 100;
const CHAT_PER_MIN  = 20;
const CHAT_MIN_GAP_MS = 700;
const MAX_ACCOUNTS  = Number(process.env.MCPE_MAX_ACCOUNTS || 200);

/** How many worlds one account may have up at once. */
const WORLDS_PER_ACCOUNT = Number(process.env.MCPE_WORLDS_PER_ACCOUNT || 3);

/* Guessing a password should cost something. Per source and generous, because
 * a source is an IP and a phone network is one IP -- the same caveat as
 * CREATE_PER_HOUR, and the same modest goal: a brake, not a boundary. */
const LOGIN_PER_HOUR    = Number(process.env.MCPE_LOGIN_PER_HOUR || 30);
const REGISTER_PER_HOUR = Number(process.env.MCPE_REGISTER_PER_HOUR || 5);

const TOKEN_MS = 30 * 24 * 3600 * 1000;

/** How much one world may say per second before it is quietened. */
const LOG_LINES_PER_SEC = Number(process.env.MCPE_LOG_LINES_PER_SEC || 20);

if (!BIN || !ROOT || !SERVERS_FILE) {
	console.error('mcpe-servers: MCPE_SERVER_BIN, MCPE_SERVERS_ROOT and MCPE_SERVERS_FILE are all required');
	process.exit(2);
}
if (!fs.existsSync(BIN)) {
	console.error('mcpe-servers: no such binary: ' + BIN);
	process.exit(2);
}
fs.mkdirSync(ROOT, { recursive: true });

/** id -> {id, name, world, port, salt, passwordHash, child, startedAt, seenAt} */
const running = new Map();
const creates = new Map();   // source -> [timestamps]
const logins  = new Map();   // source -> [timestamps]
const signups = new Map();   // source -> [timestamps]
const chatRates = new Map(); // user -> [timestamps]
let chatMessages = [];       // [{id, user, text, ts}]
let nextChatId = 0;
let modChatMessages = [];    // [{id, user, role, text, ts, world}]
let nextModChatId = 0;
const dmThreads = new Map(); // 'a|b' (lower sorted) -> [{id, from, to, text, ts}]
let nextDmId = 0;
const dmRates = new Map();   // user -> [timestamps]

/* ---------------------------------------------------------------------------
 * Accounts
 * ------------------------------------------------------------------------- */

/** user -> {user, salt, hash, madeAt}. `hash` is scrypt, never the password. */
const accounts = new Map();
const bannedNames = new Set();

/** Signs tokens. Persisted, so a restart does not sign everybody out. */
let tokenSecret = '';

function loadAccounts() {
	let blob;
	try {
		blob = JSON.parse(fs.readFileSync(ACCOUNTS_FILE, 'utf8'));
	} catch (e) {
		tokenSecret = crypto.randomBytes(32).toString('hex');
		return;
	}
	tokenSecret = typeof blob.secret === 'string' && blob.secret.length >= 32
		? blob.secret : crypto.randomBytes(32).toString('hex');
	bannedNames.clear();
	for (const b of (Array.isArray(blob.bannedNames) ? blob.bannedNames : [])) {
		if (typeof b === 'string' && b.trim()) bannedNames.add(b.trim().toLowerCase());
	}
	for (const a of (Array.isArray(blob.accounts) ? blob.accounts : []))
		if (typeof a.user === 'string' && typeof a.salt === 'string' && typeof a.hash === 'string') {
			const isBanned = !!a.banned || bannedNames.has(a.user.toLowerCase());
			if (isBanned) bannedNames.add(a.user.toLowerCase());
			const cleanList = (arr) => Array.isArray(arr)
				? Array.from(new Set(arr.filter((v) => typeof v === 'string' && v.trim()).map((v) => v.trim().toLowerCase()))).slice(0, MAX_FRIENDS)
				: [];
			accounts.set(a.user, {
				user: a.user, salt: a.salt, hash: a.hash, madeAt: Number(a.madeAt) || 0,
				settings: typeof a.settings === 'string' ? a.settings.slice(0, 1500) : '',
				moderator: !isBanned && !!a.moderator,
				banned: isBanned,
				bannedBy: typeof a.bannedBy === 'string' ? a.bannedBy : '',
				bannedAt: Number(a.bannedAt) || 0,
				friends: cleanList(a.friends),
				friendRequestsIn: cleanList(a.friendRequestsIn),
				friendRequestsOut: cleanList(a.friendRequestsOut),
				skin: normalizeSkinName(a.skin),
				skinVer: Math.max(0, Number(a.skinVer) || 0)
			});
		}
	if (accounts.size) console.log('loaded %d account(s)', accounts.size);
}

function saveAccounts() {
	const blob = {
		secret: tokenSecret,
		accounts: Array.from(accounts.values()),
		bannedNames: Array.from(bannedNames).sort()
	};
	const tmp = ACCOUNTS_FILE + '.tmp';
	// 0600 before anything is in it: this file is the only thing standing
	// between a readable disk and everybody's worlds.
	fs.writeFileSync(tmp, JSON.stringify(blob, null, 1), { mode: 0o600 });
	fs.renameSync(tmp, ACCOUNTS_FILE);
}

function loadChat() {
	let blob;
	try {
		blob = JSON.parse(fs.readFileSync(CHAT_FILE, 'utf8'));
	} catch (e) {
		return;
	}
	const list = Array.isArray(blob.messages) ? blob.messages : [];
	chatMessages = [];
	let maxId = Number(blob.nextId) || 0;
	for (const m of list.slice(-MAX_CHAT)) {
		if (!m || typeof m.user !== 'string' || typeof m.text !== 'string') continue;
		const id = Number(m.id) || (++maxId);
		if (id > maxId) maxId = id;
		chatMessages.push({ id: id, user: m.user, text: m.text.slice(0, 160), ts: Number(m.ts) || 0 });
	}
	nextChatId = maxId;
	if (chatMessages.length) console.log('loaded %d chat message(s)', chatMessages.length);
}

function saveChat() {
	const blob = { nextId: nextChatId, messages: chatMessages };
	const tmp = CHAT_FILE + '.tmp';
	fs.writeFileSync(tmp, JSON.stringify(blob, null, 1), { mode: 0o600 });
	fs.renameSync(tmp, CHAT_FILE);
}

function writeModChatNotify(msg) {
	if (!MODCHAT_NOTIFY_FILE || !msg) return;
	const cleanField = (s) => String(s || '').replace(/[\t\r\n]/g, ' ').trim();
	const line = String(msg.id | 0) + '\t' + cleanField(msg.world) + '\t' +
		cleanField(msg.user) + '\t' + cleanField(msg.text) + '\n';
	try {
		const tmp = MODCHAT_NOTIFY_FILE + '.tmp';
		fs.writeFileSync(tmp, line, { mode: 0o644 });
		fs.renameSync(tmp, MODCHAT_NOTIFY_FILE);
	} catch (e) {
		console.log('could not write modchat notify: %s', e.message);
	}
}

function loadModChat() {
	let blob;
	try {
		blob = JSON.parse(fs.readFileSync(MODCHAT_FILE, 'utf8'));
	} catch (e) {
		return;
	}
	const list = Array.isArray(blob.messages) ? blob.messages : [];
	modChatMessages = [];
	let maxId = Number(blob.nextId) || 0;
	for (const m of list.slice(-MAX_MODCHAT)) {
		if (!m || typeof m.user !== 'string' || typeof m.text !== 'string') continue;
		const id = Number(m.id) || (++maxId);
		if (id > maxId) maxId = id;
		const role = (m.role === 'owner' || m.role === 'mod' || m.role === 'turing') ? m.role : 'mod';
		modChatMessages.push({
			id: id,
			user: m.user.slice(0, 24),
			role: role,
			text: m.text.slice(0, 500),
			ts: Number(m.ts) || 0,
			world: typeof m.world === 'string' ? m.world.slice(0, 40) : ''
		});
	}
	nextModChatId = maxId;
	if (modChatMessages.length) {
		console.log('loaded %d modchat message(s)', modChatMessages.length);
		writeModChatNotify(modChatMessages[modChatMessages.length - 1]);
	}
}

function saveModChat() {
	const blob = { nextId: nextModChatId, messages: modChatMessages };
	const tmp = MODCHAT_FILE + '.tmp';
	fs.writeFileSync(tmp, JSON.stringify(blob, null, 1), { mode: 0o600 });
	fs.renameSync(tmp, MODCHAT_FILE);
}

function appendModChat(user, role, rawText, worldId) {
	const maxLen = (role === 'turing') ? 500 : 320;
	const text = String(rawText || '').replace(/[\x00-\x1f\x7f]/g, ' ').replace(/\s+/g, ' ').trim().slice(0, maxLen);
	if (!text) return null;
	const msg = {
		id: ++nextModChatId,
		user: String(user || 'Staff').slice(0, 24),
		role: role,
		text: text,
		ts: Date.now(),
		world: String(worldId || '').slice(0, 40)
	};
	modChatMessages.push(msg);
	if (modChatMessages.length > MAX_MODCHAT) modChatMessages.splice(0, modChatMessages.length - MAX_MODCHAT);
	try { saveModChat(); } catch (e) { console.log('modchat save failed: %s', e.message); }
	writeModChatNotify(msg);
	console.log('modchat #%d [%s/%s]: %s', msg.id, msg.user, msg.role, msg.text);
	return msg;
}

function dmKeyFor(a, b) {
	const la = String(a || '').trim().toLowerCase();
	const lb = String(b || '').trim().toLowerCase();
	return la < lb ? (la + '|' + lb) : (lb + '|' + la);
}

function loadDms() {
	let blob;
	try {
		blob = JSON.parse(fs.readFileSync(DMS_FILE, 'utf8'));
	} catch (e) {
		return;
	}
	dmThreads.clear();
	let maxId = Number(blob.nextId) || 0;
	const threads = blob.threads && typeof blob.threads === 'object' ? blob.threads : {};
	for (const [k, list] of Object.entries(threads)) {
		if (!Array.isArray(list)) continue;
		const clean = [];
		for (const m of list.slice(-MAX_DM_THREAD)) {
			if (!m || typeof m.from !== 'string' || typeof m.to !== 'string' || typeof m.text !== 'string') continue;
			const id = Number(m.id) || (++maxId);
			if (id > maxId) maxId = id;
			clean.push({ id: id, from: m.from, to: m.to, text: m.text.slice(0, 160), ts: Number(m.ts) || 0 });
		}
		if (clean.length) dmThreads.set(k, clean);
	}
	nextDmId = maxId;
	if (dmThreads.size) console.log('loaded %d DM thread(s)', dmThreads.size);
}

function saveDms() {
	const threadsObj = {};
	for (const [k, list] of dmThreads.entries()) {
		if (list.length) threadsObj[k] = list;
	}
	const blob = { nextId: nextDmId, threads: threadsObj };
	const tmp = DMS_FILE + '.tmp';
	fs.writeFileSync(tmp, JSON.stringify(blob, null, 1), { mode: 0o600 });
	fs.renameSync(tmp, DMS_FILE);
}

function ensureFriendArrays(acc) {
	if (!Array.isArray(acc.friends)) acc.friends = [];
	if (!Array.isArray(acc.friendRequestsIn)) acc.friendRequestsIn = [];
	if (!Array.isArray(acc.friendRequestsOut)) acc.friendRequestsOut = [];
}

function removeItem(arr, val) {
	const idx = arr.indexOf(val);
	if (idx >= 0) arr.splice(idx, 1);
}

function addUnique(arr, val) {
	if (arr.indexOf(val) < 0) arr.push(val);
}

function friendRelation(acc, otherKey) {
	if (!acc || !otherKey) return '';
	ensureFriendArrays(acc);
	if (acc.friends.indexOf(otherKey) >= 0) return 'friend';
	if (acc.friendRequestsIn.indexOf(otherKey) >= 0) return 'incoming';
	if (acc.friendRequestsOut.indexOf(otherKey) >= 0) return 'outgoing';
	return '';
}

function applyFriendAction(actorAcc, action, rawTarget) {
	if (!actorAcc) return { ok: false, status: 401, error: 'Sign in first' };
	ensureFriendArrays(actorAcc);
	const op = String(action || '').trim().toLowerCase();
	if (op !== 'add' && op !== 'accept' && op !== 'decline' && op !== 'cancel' && op !== 'remove') {
		return { ok: false, status: 400, error: 'Unknown friend action' };
	}
	const targetKey = String(rawTarget || '').trim().toLowerCase();
	if (!targetKey) return { ok: false, status: 400, error: 'Missing player name' };
	const actorKey = actorAcc.user.toLowerCase();
	if (targetKey === actorKey) return { ok: false, status: 400, error: 'Cannot add yourself' };

	const targetAcc = accounts.get(targetKey) || null;
	if (!targetAcc) return { ok: false, status: 404, error: 'Player has no account' };
	if (isBannedName(targetKey) && (op === 'add' || op === 'accept')) {
		return { ok: false, status: 403, error: 'That player is banned' };
	}
	ensureFriendArrays(targetAcc);

	if (op === 'add') {
		if (actorAcc.friends.indexOf(targetKey) >= 0) {
			return { ok: true, status: 'friend', message: 'Already friends with ' + targetAcc.user };
		}
		if (actorAcc.friends.length >= MAX_FRIENDS) {
			return { ok: false, status: 400, error: 'Friends list is full' };
		}
		// If they already sent us a request, accept immediately!
		if (actorAcc.friendRequestsIn.indexOf(targetKey) >= 0) {
			removeItem(actorAcc.friendRequestsIn, targetKey);
			removeItem(targetAcc.friendRequestsOut, actorKey);
			addUnique(actorAcc.friends, targetKey);
			addUnique(targetAcc.friends, actorKey);
			try { saveAccounts(); } catch (e) { return { ok: false, status: 500, error: 'Could not save' }; }
			return { ok: true, status: 'friend', message: 'Now friends with ' + targetAcc.user };
		}
		if (actorAcc.friendRequestsOut.indexOf(targetKey) >= 0) {
			return { ok: true, status: 'outgoing', message: 'Request already sent to ' + targetAcc.user };
		}
		addUnique(actorAcc.friendRequestsOut, targetKey);
		addUnique(targetAcc.friendRequestsIn, actorKey);
		try { saveAccounts(); } catch (e) { return { ok: false, status: 500, error: 'Could not save' }; }
		return { ok: true, status: 'outgoing', message: 'Friend request sent to ' + targetAcc.user };
	}

	if (op === 'accept') {
		if (actorAcc.friends.indexOf(targetKey) >= 0) {
			return { ok: true, status: 'friend', message: 'Already friends with ' + targetAcc.user };
		}
		if (actorAcc.friendRequestsIn.indexOf(targetKey) < 0) {
			return { ok: false, status: 404, error: 'No pending request from ' + targetAcc.user };
		}
		removeItem(actorAcc.friendRequestsIn, targetKey);
		removeItem(targetAcc.friendRequestsOut, actorKey);
		addUnique(actorAcc.friends, targetKey);
		addUnique(targetAcc.friends, actorKey);
		try { saveAccounts(); } catch (e) { return { ok: false, status: 500, error: 'Could not save' }; }
		return { ok: true, status: 'friend', message: 'Accepted ' + targetAcc.user + ' as a friend' };
	}

	if (op === 'decline') {
		removeItem(actorAcc.friendRequestsIn, targetKey);
		removeItem(targetAcc.friendRequestsOut, actorKey);
		try { saveAccounts(); } catch (e) { return { ok: false, status: 500, error: 'Could not save' }; }
		return { ok: true, status: 'none', message: 'Declined request from ' + targetAcc.user };
	}

	if (op === 'cancel') {
		removeItem(actorAcc.friendRequestsOut, targetKey);
		removeItem(targetAcc.friendRequestsIn, actorKey);
		try { saveAccounts(); } catch (e) { return { ok: false, status: 500, error: 'Could not save' }; }
		return { ok: true, status: 'none', message: 'Canceled request to ' + targetAcc.user };
	}

	// remove
	removeItem(actorAcc.friends, targetKey);
	removeItem(targetAcc.friends, actorKey);
	removeItem(actorAcc.friendRequestsIn, targetKey);
	removeItem(actorAcc.friendRequestsOut, targetKey);
	removeItem(targetAcc.friendRequestsIn, actorKey);
	removeItem(targetAcc.friendRequestsOut, actorKey);
	try { saveAccounts(); } catch (e) { return { ok: false, status: 500, error: 'Could not save' }; }
	return { ok: true, status: 'none', message: 'Removed ' + targetAcc.user + ' from friends' };
}

function sendDirectMessage(senderAcc, rawTo, rawText) {
	if (!senderAcc) return { ok: false, status: 401, error: 'Sign in first' };
	const toKey = String(rawTo || '').trim().toLowerCase();
	if (!toKey) return { ok: false, status: 400, error: 'Missing recipient' };
	if (toKey === senderAcc.user.toLowerCase()) return { ok: false, status: 400, error: 'Cannot message yourself' };
	const targetAcc = accounts.get(toKey) || null;
	if (!targetAcc) return { ok: false, status: 404, error: 'Player has no account' };
	if (isBannedName(toKey)) return { ok: false, status: 403, error: 'That player is banned' };
	const text = cleanChatText(rawText);
	if (!text) return { ok: false, status: 400, error: 'Message is empty' };
	const now = Date.now();
	if (!isOwnerAccount(senderAcc.user) && !isModeratorAccount(senderAcc.user)) {
		const recent = (dmRates.get(senderAcc.user) || []).filter((t) => now - t < 60000);
		if (recent.length && (now - recent[recent.length - 1]) < CHAT_MIN_GAP_MS)
			return { ok: false, status: 429, error: 'Slow down a bit' };
		if (recent.length >= CHAT_PER_MIN)
			return { ok: false, status: 429, error: 'Too many messages, wait a moment' };
		recent.push(now);
		dmRates.set(senderAcc.user, recent);
	}
	const key = dmKeyFor(senderAcc.user, targetAcc.user);
	let list = dmThreads.get(key);
	if (!list) { list = []; dmThreads.set(key, list); }
	const msg = { id: ++nextDmId, from: senderAcc.user, to: targetAcc.user, text: text, ts: now };
	list.push(msg);
	if (list.length > MAX_DM_THREAD) list.splice(0, list.length - MAX_DM_THREAD);
	try { saveDms(); } catch (e) { console.log('dm save failed: %s', e.message); }
	return { ok: true, message: msg, latestId: nextDmId };
}

function dmSummaryFor(acc) {
	if (!acc) return { threads: [], latestIncomingDmId: 0 };
	const meKey = acc.user.toLowerCase();
	const sum = onlineSummary();
	const onlineSet = new Set(sum.onlineNames.map((n) => n.toLowerCase()));
	const out = [];
	let latestIn = 0;
	for (const [k, list] of dmThreads.entries()) {
		if (!list.length) continue;
		const parts = k.split('|');
		if (parts.length !== 2) continue;
		let peerKey = '';
		if (parts[0] === meKey) peerKey = parts[1];
		else if (parts[1] === meKey) peerKey = parts[0];
		else continue;
		const last = list[list.length - 1];
		let lastInId = 0;
		for (let i = list.length - 1; i >= 0; --i) {
			if (list[i].to.toLowerCase() === meKey) {
				lastInId = list[i].id;
				break;
			}
		}
		if (lastInId > latestIn) latestIn = lastInId;
		const peerAcc = accounts.get(peerKey);
		const peerName = peerAcc ? peerAcc.user : (last.from.toLowerCase() === peerKey ? last.from : last.to);
		out.push({
			peer: peerName,
			online: onlineSet.has(peerKey),
			moderator: isModeratorAccount(peerKey),
			banned: isBannedName(peerKey),
			lastId: last.id,
			lastInId: lastInId,
			lastFrom: last.from,
			lastText: last.text,
			lastTs: last.ts
		});
	}
	out.sort((a, b) => (b.lastId - a.lastId));
	return { threads: out, latestIncomingDmId: latestIn };
}

function cleanChatText(value) {
	if (typeof value !== 'string') return '';
	return value.replace(/[\x00-\x1f\x7f\t\r\n]+/g, ' ').replace(/\s+/g, ' ').trim().slice(0, 160);
}

function onlineSummary() {
	const now = Date.now();
	const seen = new Set();
	const names = [];
	for (const s of running.values()) {
		if (!s.child || !Array.isArray(s.activePlayers)) continue;
		for (const pname of s.activePlayers) {
			const key = String(pname).toLowerCase();
			if (seen.has(key)) continue;
			seen.add(key);
			names.push(pname);
		}
	}
	for (const [key, ts] of webPresence.entries()) {
		if (now - ts >= WEB_PRESENCE_TTL_MS) {
			webPresence.delete(key);
			continue;
		}
		if (seen.has(key)) continue;
		const acc = findAccountByLower(key);
		if (!acc || acc.banned) continue;
		seen.add(key);
		names.push(acc.user);
	}
	return { onlineCount: names.length, onlineNames: names };
}

/* A name is [a-z0-9_], because it is a key here, a directory-adjacent thing
 * nowhere, and something other players read everywhere. Lowercased so that
 * `Luis` and `luis` cannot be two people -- a list where two rows look the same
 * is a list where somebody joins the wrong one. */
const isOwnerAccount = (user) => typeof user === 'string' && user.toLowerCase() === 'luis';

function isModeratorAccount(user) {
	if (typeof user !== 'string' || !user) return false;
	const acc = accounts.get(user.toLowerCase());
	return !!(acc && acc.moderator && !acc.banned);
}

function isBannedName(name) {
	if (typeof name !== 'string' || !name) return false;
	const key = name.trim().toLowerCase();
	if (!key || isOwnerAccount(key)) return false;
	if (bannedNames.has(key)) return true;
	const acc = accounts.get(key);
	return !!(acc && acc.banned);
}

function moderatorNamesList() {
	const out = [];
	for (const acc of accounts.values()) {
		if (acc.moderator && !acc.banned && !isOwnerAccount(acc.user)) out.push(acc.user.toLowerCase());
	}
	out.sort();
	return out;
}

function writeModerationFile() {
	if (!MODERATION_FILE) return;
	const mods = moderatorNamesList();
	const bans = new Set();
	for (const b of bannedNames) {
		if (b && !isOwnerAccount(b)) bans.add(b.toLowerCase());
	}
	for (const acc of accounts.values()) {
		if (acc.banned && !isOwnerAccount(acc.user)) bans.add(acc.user.toLowerCase());
	}
	const body = 'mods=' + mods.join(',') + '\n' +
	             'bans=' + Array.from(bans).sort().join(',') + '\n';
	try {
		const tmp = MODERATION_FILE + '.tmp';
		fs.writeFileSync(tmp, body, { mode: 0o644 });
		fs.renameSync(tmp, MODERATION_FILE);
	} catch (e) {
		console.log('could not write moderation file: %s', e.message);
	}
}

function cleanModTarget(value) {
	if (typeof value !== 'string') return '';
	return value.trim().replace(/[\x00-\x1f\x7f,\t\r\n]+/g, '').slice(0, 32);
}

function applyModeration(actorUser, action, rawTarget) {
	const actorKey = typeof actorUser === 'string' ? actorUser.trim().toLowerCase() : '';
	const actorIsOwner = isOwnerAccount(actorKey);
	const actorIsMod = isModeratorAccount(actorKey);
	if (!actorIsOwner && !actorIsMod) {
		return { ok: false, status: 403, error: 'Only owner or moderators can do that' };
	}
	const op = String(action || '').trim().toLowerCase();
	if (op !== 'mod' && op !== 'unmod' && op !== 'ban' && op !== 'unban') {
		return { ok: false, status: 400, error: 'Unknown moderation action' };
	}
	const targetRaw = cleanModTarget(rawTarget);
	const targetKey = targetRaw.toLowerCase();
	if (!targetKey) {
		return { ok: false, status: 400, error: 'Missing player name' };
	}
	if (targetKey === actorKey) {
		return { ok: false, status: 400, error: 'You cannot do that to yourself' };
	}
	if (isOwnerAccount(targetKey)) {
		return { ok: false, status: 403, error: 'Cannot moderate the owner' };
	}

	const targetAcc = accounts.get(targetKey) || null;
	const displayName = targetAcc ? targetAcc.user : targetRaw;

	if (op === 'mod' || op === 'unmod') {
		if (!actorIsOwner) {
			return { ok: false, status: 403, error: 'Only luis can manage moderators' };
		}
		if (!targetAcc) {
			return { ok: false, status: 404, error: 'Account not found: ' + displayName };
		}
		if (op === 'mod' && targetAcc.banned) {
			return { ok: false, status: 400, error: 'Unban ' + displayName + ' first' };
		}
		targetAcc.moderator = (op === 'mod');
		try { saveAccounts(); } catch (e) { return { ok: false, status: 500, error: 'Could not save' }; }
		writeModerationFile();
		const msg = op === 'mod' ? ('Made ' + displayName + ' a moderator') : ('Removed moderator from ' + displayName);
		console.log('moderation: %s by %s', msg, actorKey);
		return { ok: true, status: 200, target: displayName, moderator: targetAcc.moderator, banned: !!targetAcc.banned, message: msg };
	}

	if (op === 'ban') {
		if (targetAcc && targetAcc.moderator && !actorIsOwner) {
			return { ok: false, status: 403, error: 'Moderators cannot ban another moderator' };
		}
		bannedNames.add(targetKey);
		if (targetAcc) {
			targetAcc.banned = true;
			targetAcc.moderator = false;
			targetAcc.bannedBy = actorKey;
			targetAcc.bannedAt = Date.now();
		}
		try { saveAccounts(); } catch (e) { return { ok: false, status: 500, error: 'Could not save' }; }
		writeModerationFile();
		const msg = 'Banned ' + displayName;
		console.log('moderation: %s by %s', msg, actorKey);
		return { ok: true, status: 200, target: displayName, moderator: false, banned: true, message: msg };
	}

	// unban
	bannedNames.delete(targetKey);
	if (targetAcc) {
		targetAcc.banned = false;
		targetAcc.bannedBy = '';
		targetAcc.bannedAt = 0;
	}
	try { saveAccounts(); } catch (e) { return { ok: false, status: 500, error: 'Could not save' }; }
	writeModerationFile();
	const msg = 'Unbanned ' + displayName;
	console.log('moderation: %s by %s', msg, actorKey);
	return { ok: true, status: 200, target: displayName, moderator: !!(targetAcc && targetAcc.moderator), banned: false, message: msg };
}

function cleanUser(value) {
	if (typeof value !== 'string') return '';
	const user = value.trim().toLowerCase();
	return /^[a-z0-9_]{3,16}$/.test(user) ? user : '';
}

/** scrypt, not sha256: this one is worth being slow to check. */
function hashPassword(password, salt, done) {
	crypto.scrypt(password, salt, 32, (err, key) => done(err ? '' : key.toString('hex')));
}

/* A token is signed rather than stored.
 *
 * The alternative is a table of live sessions, which has to be persisted, swept
 * and capped, and buys one thing this does not have: server-side logout. That
 * is not worth a fourth piece of state here -- signing out drops the token in
 * the browser, and changing your password invalidates every token ever issued,
 * because the hash is part of what is signed. */
function tokenFor(account) {
	const expiry = Date.now() + TOKEN_MS;
	const body = account.user + '.' + expiry;
	return body + '.' + crypto.createHmac('sha256', tokenSecret)
		.update(body + '.' + account.hash).digest('hex');
}

/** The account this token names (even if banned), or null. */
function accountForRaw(token) {
	if (typeof token !== 'string') return null;
	const parts = token.split('.');
	if (parts.length !== 3) return null;

	const account = accounts.get(parts[0]);
	if (!account) return null;

	const expiry = Number(parts[1]);
	if (!(expiry > Date.now())) return null;

	const body = parts[0] + '.' + parts[1];
	const want = crypto.createHmac('sha256', tokenSecret)
		.update(body + '.' + account.hash).digest('hex');
	// Shape first: timingSafeEqual throws on a length mismatch.
	if (!/^[0-9a-f]{64}$/.test(parts[2])) return null;
	if (!crypto.timingSafeEqual(Buffer.from(parts[2], 'hex'), Buffer.from(want, 'hex'))) return null;

	return account;
}

/** The active (non-banned) account this token names, or null. */
function accountFor(token) {
	const account = accountForRaw(token);
	if (!account || isBannedName(account.user)) return null;
	return account;
}

/** How many worlds this account has up. */
function worldsOf(user) {
	let n = 0;
	for (const s of running.values()) if (s.ownerAccount === user) n++;
	return n;
}

function rateLimited(table, source, perHour) {
	const now = Date.now();
	const recent = (table.get(source) || []).filter((t) => now - t < 3600000);
	if (recent.length >= perHour) return true;
	recent.push(now);
	table.set(source, recent);
	return false;
}

/* A name is shown to other players and used for nothing else. The id is what
 * becomes a directory, and it is derived here rather than taken: no dots, no
 * slashes, nothing that could climb out of ROOT however the name was written.
 * The two are separate so that a name can be anything printable without the
 * filesystem having an opinion about it. */
function parseMcpeSeed(raw) {
	const s = String(raw == null ? '' : raw).trim().slice(0, 64);
	if (!s) return '';
	if (/^-?\d+$/.test(s)) return s.slice(0, 19);
	// Authentic MCPE 0.6.1 Util::hashCode (32-bit signed Java String.hashCode),
	// so iconic word seeds like "nyan" (3396408) work identically to 2013 PE.
	let hash = 0;
	for (let i = 0; i < s.length; i++) {
		hash = (((hash << 5) - hash) + s.charCodeAt(i)) | 0;
	}
	return String(hash);
}

function cleanName(value) {
	if (typeof value !== 'string') return '';
	return value.replace(/[\x00-\x1f\x7f]/g, '').trim().slice(0, 20);
}

function idFor(name) {
	const base = name.toLowerCase().replace(/[^a-z0-9]+/g, '-').replace(/^-+|-+$/g, '').slice(0, 20) || 'world';
	if (!running.has(base)) return base;
	for (let n = 2; n < 1000; n++) {
		const candidate = (base + '-' + n).slice(0, 24);
		if (!running.has(candidate)) return candidate;
	}
	return '';
}

function freePort() {
	for (let p = PORT_FIRST; p <= PORT_LAST; p++) {
		let taken = false;
		for (const s of running.values()) if (s.port === p) { taken = true; break; }
		if (!taken) return p;
	}
	return 0;
}

/* What the lobby reads. Rewritten whole every time rather than patched, because
 * this process is the only writer and a partial file is worse than a late one:
 * the lobby treats an unparseable file as "no dedicated servers", which would
 * take every running world off the board at once. */
/* Set once this process is on its way out.
 *
 * The servers file is two things at once -- what the lobby reads, and this
 * process's own record of what should be running -- and on shutdown those two
 * disagree. Every world is stopped, so `running` empties, so publishing would
 * write [] over the record and restore() would find nothing to bring back: a
 * clean `systemctl stop` would silently deregister every world on the box.
 * Nothing is deleted by that -- the directories stay -- but a world you cannot
 * see and cannot join is gone as far as anyone playing is concerned. */
let leaving = false;

function defaultCreativeHazards(id) {
	return id !== 'global-creative';
}

function defaultCreativeNetherReactor(id) {
	return id !== 'global-creative';
}

function publish() {
	if (leaving) return;
	const list = [];
	for (const s of running.values()) {
		const players = s.child && Array.isArray(s.activePlayers) ? s.activePlayers : [];
		list.push({
			id: s.id, name: s.name, world: s.world, mode: s.mode, seed: s.seed,
			creativeHazards: s.creativeHazards !== false,
			creativeNetherReactor: s.creativeNetherReactor !== false,
			host: '127.0.0.1', port: s.port, up: !!s.child,
			players: players, playerCount: players.length, maxPlayers: 16,
			salt: s.salt, passwordHash: s.passwordHash,
			ownerHash: s.ownerHash, ownerAccount: s.ownerAccount
		});
	}

	const tmp = SERVERS_FILE + '.tmp';
	fs.writeFileSync(tmp, JSON.stringify(list, null, 1));
	fs.renameSync(tmp, SERVERS_FILE);   // atomic, so the lobby never reads a half-written list

	if (!LOBBY_PIDFILE) return;
	try {
		const pid = Number(fs.readFileSync(LOBBY_PIDFILE, 'utf8').trim());
		if (pid > 0) process.kill(pid, 'SIGHUP');
	} catch (e) {
		// The lobby not being up is not this process's problem to solve; it will
		// read the file when it starts.
	}
}

/* What a world says, into the journal with its id in front of it.
 *
 * Both streams were resume()d -- drained and dropped on the floor. That is fine
 * right up until somebody asks why a server feels slow, at which point there is
 * nothing whatsoever to look at: no tick rate, no level-load timings, not even
 * the line the binary prints when it finishes generating. A world that cannot
 * say anything cannot be diagnosed, only guessed at.
 *
 * Whole lines only, and with a brake on. This is the one place in this process
 * where something else decides how much gets written, and a server stuck in a
 * printing loop must not fill the journal or this process's memory. */
function relay(stream, entry) {
	let held = '';
	stream.setEncoding('utf8');
	stream.on('data', (chunk) => {
		held += chunk;
		// A "line" longer than this is not a line; keep the tail and move on
		// rather than growing a buffer without limit.
		if (held.length > 8192) held = held.slice(-8192);

		let nl;
		while ((nl = held.indexOf('\n')) >= 0) {
			const line = held.slice(0, nl).replace(/[\x00-\x08\x0b-\x1f\x7f]/g, '').trim();
			held = held.slice(nl + 1);
			if (!line) continue;

			if (line.startsWith('[STAFF_CMD] ')) {
				const parts = line.slice(12).trim().split(/\s+/);
				if (parts.length >= 3) {
					const out = applyModeration(parts[1], parts[0], parts.slice(2).join(' '));
					if (!out.ok) console.log('%s: staff cmd rejected (%s): %s', entry.id, line, out.error);
				}
				continue;
			}

			if (line.startsWith('[MODCHAT_CMD] ')) {
				const rest = line.slice(14).trim();
				const sp = rest.indexOf(' ');
				if (sp > 0) {
					const who = rest.slice(0, sp).trim();
					const msgText = rest.slice(sp + 1).trim();
					const isOwn = isOwnerAccount(who);
					const isMd = isModeratorAccount(who);
					if ((isOwn || isMd) && msgText) {
						const acc = findAccountByLower(who);
						appendModChat(acc ? acc.user : who, isOwn ? 'owner' : 'mod', msgText, entry.id);
					}
				}
				continue;
			}

			const pidx = line.indexOf('[PLAYERS]');
			if (pidx >= 0) {
				const raw = line.slice(pidx + 9).trim();
				const next = raw
					? raw.split(',').map((s) => cleanName(s)).filter(Boolean)
					: [];
				const prev = Array.isArray(entry.activePlayers) ? entry.activePlayers : [];
				if (prev.length !== next.length || prev.some((v, i) => v !== next[i])) {
					entry.activePlayers = next;
					if (next.length > 0) entry.seenAt = Date.now();
					publish();
					console.log('%s: players (%d): %s', entry.id, next.length, next.join(', ') || '(none)');
				}
				continue;
			}

			const now = Date.now();
			if (now - entry.saidAt >= 1000) { entry.saidAt = now; entry.said = 0; }
			if (++entry.said > LOG_LINES_PER_SEC) {
				if (entry.said === LOG_LINES_PER_SEC + 1)
					console.log('%s: (saying too much, quietening for a second)', entry.id);
				continue;
			}
			console.log('%s: %s', entry.id, line);
		}
	});
}

function awakeEntries() {
	const out = [];
	for (const s of running.values()) if (s.child && !s.sleeping) out.push(s);
	return out;
}

/* Keep resident mcpe_server processes bounded even when hundreds of worlds
 * are registered: if spawning one more would exceed MAX_AWAKE, put the
 * quietest empty world to sleep first. Never evict a world with players in it. */
function ensureAwakeHeadroom(exceptId) {
	while (awakeEntries().length >= MAX_AWAKE) {
		let victim = null;
		for (const s of running.values()) {
			if (!s.child || s.sleeping || s.id === exceptId) continue;
			if (Array.isArray(s.activePlayers) && s.activePlayers.length > 0) continue;
			if (!victim || (s.seenAt || 0) < (victim.seenAt || 0)) victim = s;
		}
		if (!victim) break;
		console.log('%s sleeping to stay within MAX_AWAKE (%d)', victim.id, MAX_AWAKE);
		sleep(victim);
	}
}

function start(entry) {
	if (entry.child) return;   // already running, or still going down
	ensureAwakeHeadroom(entry.id);
	entry.sleeping = false;
	entry.activePlayers = [];

	// Before relay() below attaches, because its handlers read these and
	// arithmetic on undefined is a brake that silently does nothing.
	entry.said = 0;
	entry.saidAt = Date.now();

	const dir = path.join(ROOT, entry.id);
	fs.mkdirSync(dir, { recursive: true });

	/* argv, never a shell string. Nothing below is interpolated into a command
	 * line, so a name of `; rm -rf /` is a name and not a second command --
	 * but the id is what reaches the filesystem anyway, and it is [a-z0-9-]. */
	const child = spawn(BIN, [
		'--port', String(entry.port),
		'--externalpath', dir,
		'--cachepath', dir,
		'--leveldir', entry.id,
		'--levelname', entry.name,
		'--gamemode', entry.mode === 'survival' ? 'survival' : 'creative'
	].concat(entry.seed ? ['--seed', entry.seed] : [])
	 .concat(entry.mode !== 'survival' && entry.creativeHazards === false ? ['--no-creative-hazards'] : [])
	 .concat(entry.mode !== 'survival' && entry.creativeNetherReactor === false ? ['--no-creative-nether-reactor'] : [])
	 .concat(MODERATION_FILE ? ['--moderation', MODERATION_FILE] : []), { cwd: dir, stdio: ['ignore', 'pipe', 'pipe'] });

	relay(child.stdout, entry);
	relay(child.stderr, entry);

	child.on('exit', (code, signal) => {
		if (entry.child === child) {
			entry.child = null;
			entry.activePlayers = [];
		}

		// Already off the board: /delete got there first, and this is just its
		// process catching up.
		if (running.get(entry.id) !== entry) {
			console.log('%s exited (code %s, signal %s)', entry.id, code, signal);
			return;
		}

		/* The world stays registered whatever its process did. Deregistering
		 * here is what emptied the whole board on 2026-08-14: the idle sweep
		 * stopped every world, each exit erased its record, and three intact
		 * directories sat under a servers file that said nothing existed. A
		 * process is how a world runs; the record is that it exists; and only
		 * /delete may touch the second. Published so the lobby knows a datagram
		 * for this route now means "wake it" rather than "carry it". */
		console.log(entry.sleeping
			? '%s asleep (code %s, signal %s)'
			: '%s exited unasked (code %s, signal %s); staying on the board, a join wakes it',
			entry.id, code, signal);
		publish();
	});

	entry.child = child;
	entry.startedAt = Date.now();
	entry.seenAt = Date.now();
	console.log('%s started on %d (pid %d)', entry.id, entry.port, child.pid);
}

/* Stops the process without forgetting the world. The entry stays in `running`
 * and in the servers file marked up:false, so the board keeps listing it and
 * the lobby knows to ask for it back. The exit handler does the bookkeeping;
 * all this does is ask. */
function sleep(entry) {
	if (!entry.child || entry.sleeping) return;
	entry.sleeping = true;
	const child = entry.child;
	try { child.kill('SIGINT'); } catch (e) { /* already gone */ }
	// SIGINT is what main_dedicated traps to save the level; a world that will
	// not go down cleanly still has to go down.
	setTimeout(() => { try { child.kill('SIGKILL'); } catch (e) {} }, 10000).unref();
}

/* The other half. Called on any sign of interest in a world with no process.
 * The ten-second floor is for a world that dies at startup: without it, the
 * joins poking at a broken world would have the manager forking the same crash
 * in a loop. */
function wake(entry) {
	if (entry.child) return;
	if (Date.now() - (entry.startedAt || 0) < 10000) return;
	console.log('%s waking up', entry.id);
	try { start(entry); publish(); }
	catch (e) { console.log('%s would not wake: %s', entry.id, e.message); }
}

/* Gone from the record, which only /delete and shutdown may ask for -- and
 * shutdown only because `leaving` has already frozen the file it would
 * otherwise rewrite. */
function stop(entry) {
	if (!running.has(entry.id)) return;
	running.delete(entry.id);
	if (entry.child) {
		const child = entry.child;
		try { child.kill('SIGINT'); } catch (e) { /* already gone */ }
		setTimeout(() => { try { child.kill('SIGKILL'); } catch (e) {} }, 10000).unref();
	}
	publish();
}

function send(res, code, body) {
	const payload = Buffer.from(JSON.stringify(body), 'utf8');
	res.writeHead(code, {
		'content-type': 'application/json',
		'content-length': payload.length,
		'access-control-allow-origin': '*',
		'access-control-allow-headers': 'content-type, x-mcpe-token, x-mcpe-operator-key',
		'cache-control': 'no-store'
	});
	res.end(payload);
}

function readBody(req, done, maxBytes) {
	const limit = maxBytes || MAX_BODY;
	let size = 0;
	const chunks = [];
	req.on('data', (c) => {
		size += c.length;
		if (size > limit) { done(undefined); req.destroy(); return; }
		chunks.push(c);
	});
	req.on('end', () => {
		if (size > limit) return;
		try { done(JSON.parse(Buffer.concat(chunks).toString('utf8') || '{}')); }
		catch (e) { done(null); }
	});
}

const sourceOf = (req) =>
	(process.env.MCPE_MANAGER_TRUST_PROXY === '1' && req.headers['x-forwarded-for']) ||
	req.socket.remoteAddress || '?';

const server = http.createServer((req, res) => {
	const route = (req.url || '/').split('?')[0].replace(/\/+$/, '') || '/';
	const reqToken = () => {
		const h = req.headers['x-mcpe-token'];
		if (typeof h === 'string' && h.trim()) return h.trim();
		const q = (req.url || '').indexOf('?');
		if (q >= 0) {
			const t = new URLSearchParams(req.url.slice(q + 1)).get('token');
			if (t) return t;
		}
		return '';
	};
	const reqOpKey = () => {
		const h = req.headers['x-mcpe-operator-key'];
		if (typeof h === 'string' && h.trim()) return h.trim();
		const q = (req.url || '').indexOf('?');
		if (q >= 0) {
			const k = new URLSearchParams(req.url.slice(q + 1)).get('key');
			if (k) return k;
		}
		return '';
	};

	if (req.method === 'OPTIONS') return send(res, 204, {});

	if (route === '/' && req.method === 'GET')
		return send(res, 200, {
			service: NAME, version: VERSION,
			purpose: 'starts and stops dedicated worlds for the Minecraft PE 0.6.1 web build',
			servers: running.size, max: MAX_SERVERS,
			awake: awakeEntries().length, maxAwake: MAX_AWAKE,
			maxPerAccount: WORLDS_PER_ACCOUNT,
			accounts: accounts.size
		});

	if (route === '/list' && req.method === 'GET') {
		const now = Date.now();
		const out = [];
		for (const s of running.values()) {
			const active = s.child && Array.isArray(s.activePlayers) ? s.activePlayers : [];
			out.push({
				id: s.id, name: s.name, world: s.world, mode: s.mode,
				locked: !!s.passwordHash, up: !!s.child,
				players: active, playerCount: active.length, maxPlayers: 16,
				upSeconds: Math.round((now - s.startedAt) / 1000),
				idleSeconds: Math.round((now - s.seenAt) / 1000)
			});
		}
		return send(res, 200, { servers: out });
	}

	if (route === '/players' && req.method === 'GET') {
		const now = Date.now();
		const viewerAcc = accountFor(reqToken());
		if (viewerAcc) touchPresence(viewerAcc);
		const seenByLower = new Map();
		const list = [];
		let onlineCount = 0;
		for (const s of running.values()) {
			if (!s.child || !Array.isArray(s.activePlayers)) continue;
			for (const pname of s.activePlayers) {
				const key = pname.toLowerCase();
				if (seenByLower.has(key)) continue;
				const pAcc = findAccountByLower(key);
				const rec = {
					name: pname,
					online: true,
					serverId: s.id,
					serverName: s.name,
					serverMode: s.mode || 'creative',
					locked: !!s.passwordHash,
					moderator: isModeratorAccount(key),
					banned: isBannedName(key),
					friendStatus: friendRelation(viewerAcc, key),
					skin: pAcc ? normalizeSkinName(pAcc.skin) : 'steve',
					skinVer: pAcc ? (Number(pAcc.skinVer) || 0) : 0
				};
				seenByLower.set(key, rec);
				list.push(rec);
				onlineCount++;
			}
		}
		for (const acc of accounts.values()) {
			const key = acc.user.toLowerCase();
			if (seenByLower.has(key)) continue;
			const inMenu = !acc.banned && isWebOnline(key, now);
			const rec = {
				name: acc.user,
				online: inMenu,
				serverId: '',
				serverName: inMenu ? 'Online' : '',
				serverMode: '',
				locked: false,
				moderator: isModeratorAccount(key),
				banned: isBannedName(key),
				friendStatus: friendRelation(viewerAcc, key),
				skin: normalizeSkinName(acc.skin),
				skinVer: Number(acc.skinVer) || 0
			};
			if (inMenu) onlineCount++;
			seenByLower.set(key, rec);
			list.push(rec);
		}
		for (const bname of bannedNames) {
			const key = bname.toLowerCase();
			if (seenByLower.has(key) || isOwnerAccount(key)) continue;
			const rec = {
				name: key,
				online: false,
				serverId: '',
				serverName: '',
				serverMode: '',
				locked: false,
				moderator: false,
				banned: true
			};
			seenByLower.set(key, rec);
			list.push(rec);
		}
		list.sort((a, b) => {
			if (a.online !== b.online) return a.online ? -1 : 1;
			if (a.banned !== b.banned) return a.banned ? 1 : -1;
			const ar = isOwnerAccount(a.name) ? 2 : (a.moderator ? 1 : 0);
			const br = isOwnerAccount(b.name) ? 2 : (b.moderator ? 1 : 0);
			if (ar !== br) return br - ar;
			return a.name.toLowerCase().localeCompare(b.name.toLowerCase());
		});
		return send(res, 200, { players: list, onlineCount: onlineCount, totalCount: list.length, latestChatId: nextChatId });
	}

	if (route === '/social' && req.method === 'GET') {
		const viewerAcc = accountFor(reqToken());
		if (viewerAcc) touchPresence(viewerAcc);
		const sum = onlineSummary();
		const last = chatMessages.length ? chatMessages[chatMessages.length - 1] : null;
		let pendingFriendRequests = 0;
		let dmSum = { threads: [], latestIncomingDmId: 0 };
		if (viewerAcc) {
			ensureFriendArrays(viewerAcc);
			pendingFriendRequests = viewerAcc.friendRequestsIn.length;
			dmSum = dmSummaryFor(viewerAcc);
		}
		const notice = readUpdateNotice();
		const now = Date.now();
		const activeNotice = (notice && Number(notice.reloadAt) > now)
			? { text: String(notice.text || 'Server updating'), reloadAt: Number(notice.reloadAt), serverNow: now }
			: null;
		const clientBuild = (notice && typeof notice.build === 'string' && notice.build)
			? notice.build
			: (process.env.MCPE_CLIENT_BUILD || '');
		return send(res, 200, {
			onlineCount: sum.onlineCount,
			onlineNames: sum.onlineNames,
			totalAccounts: accounts.size,
			latestChatId: nextChatId,
			latestChatUser: last ? last.user : '',
			latestChatText: last ? last.text : '',
			latestChatTs: last ? last.ts : 0,
			pendingFriendRequests: pendingFriendRequests,
			latestIncomingDmId: dmSum.latestIncomingDmId,
			dmThreads: dmSum.threads,
			admin: viewerAcc ? isOwnerAccount(viewerAcc.user) : false,
			moderator: viewerAcc ? isModeratorAccount(viewerAcc.user) : false,
			latestModChatId: (viewerAcc && (isOwnerAccount(viewerAcc.user) || isModeratorAccount(viewerAcc.user))) ? nextModChatId : 0,
			clientBuild: clientBuild,
			updateNotice: activeNotice
		});
	}

	if (route === '/skins' && req.method === 'GET') {
		const map = {};
		for (const acc of accounts.values()) {
			const sk = normalizeSkinName(acc.skin);
			const ver = Number(acc.skinVer) || 0;
			if (sk !== 'steve' || ver > 0) {
				map[acc.user.toLowerCase()] = { skin: sk, ver: ver };
			}
		}
		return send(res, 200, { ok: true, skins: map });
	}

	if (route.startsWith('/skins/') && route.endsWith('.png') && req.method === 'GET') {
		const uname = route.slice('/skins/'.length, -'.png'.length).toLowerCase();
		if (!/^[a-z0-9_]{1,24}$/.test(uname)) return send(res, 404, { error: 'not found' });
		const fpath = customSkinPath(uname);
		if (!fs.existsSync(fpath)) return send(res, 404, { error: 'no custom skin' });
		try {
			const data = fs.readFileSync(fpath);
			res.writeHead(200, {
				'content-type': 'image/png',
				'content-length': data.length,
				'access-control-allow-origin': '*',
				'cache-control': 'public, max-age=60'
			});
			return res.end(data);
		} catch (e) {
			return send(res, 500, { error: 'read error' });
		}
	}

	if (route === '/skin' && req.method === 'GET') {
		const acc = accountFor(reqToken());
		if (!acc) return send(res, 401, { error: 'Sign in first' });
		touchPresence(acc);
		const key = acc.user.toLowerCase();
		return send(res, 200, {
			ok: true,
			skin: normalizeSkinName(acc.skin),
			ver: Number(acc.skinVer) || 0,
			hasCustom: hasCustomSkinFile(key)
		});
	}

	if (route === '/skin' && req.method === 'POST') {
		return readBody(req, (body) => {
			if (body === undefined) return send(res, 413, { error: 'Skin file too large (max 64 KB PNG)' });
			if (!body) return send(res, 400, { error: 'bad json' });
			const acc = accountFor(body.token || reqToken());
			if (!acc) return send(res, 401, { error: 'Sign in first' });
			touchPresence(acc);
			const key = acc.user.toLowerCase();
			const requested = typeof body.skin === 'string' ? body.skin.trim().toLowerCase() : '';
			if (requested === 'custom') {
				if (typeof body.pngBase64 === 'string' && body.pngBase64.length > 0) {
					const rawB64 = body.pngBase64.replace(/^data:image\/png;base64,/, '');
					let buf;
					try { buf = Buffer.from(rawB64, 'base64'); } catch (e) { return send(res, 400, { error: 'Invalid PNG data' }); }
					if (!buf || buf.length < 24 || buf.length > MAX_SKIN_BYTES)
						return send(res, 400, { error: 'Skin PNG must be under 64 KB' });
					// Check PNG signature
					if (!(buf[0] === 0x89 && buf[1] === 0x50 && buf[2] === 0x4e && buf[3] === 0x47))
						return send(res, 400, { error: 'File must be a valid PNG image' });
					try {
						fs.mkdirSync(SKINS_DIR, { recursive: true });
						const tmp = customSkinPath(key) + '.tmp';
						fs.writeFileSync(tmp, buf);
						fs.renameSync(tmp, customSkinPath(key));
					} catch (e) {
						return send(res, 500, { error: 'Failed to save skin' });
					}
				} else if (!hasCustomSkinFile(key)) {
					return send(res, 400, { error: 'Upload a PNG first' });
				}
				acc.skin = 'custom';
			} else if (SKIN_PRESETS.has(requested)) {
				acc.skin = requested;
			} else {
				return send(res, 400, { error: 'Unknown skin preset' });
			}
			acc.skinVer = (Number(acc.skinVer) || 0) + 1;
			try { saveAccounts(); } catch (e) {}
			return send(res, 200, {
				ok: true,
				skin: acc.skin,
				ver: acc.skinVer,
				hasCustom: hasCustomSkinFile(key)
			});
		}, MAX_SKIN_BODY);
	}

	if (route === '/modchat' && req.method === 'GET') {
		const isOp = !!(OPERATOR_KEY && reqOpKey() === OPERATOR_KEY);
		const viewerAcc = isOp ? null : accountFor(reqToken());
		const isStaff = isOp || (viewerAcc && (isOwnerAccount(viewerAcc.user) || isModeratorAccount(viewerAcc.user)));
		if (!isStaff) return send(res, 403, { error: 'Moderators only' });
		if (viewerAcc) touchPresence(viewerAcc);
		const qIdx = (req.url || '').indexOf('?');
		let since = 0;
		if (qIdx >= 0) {
			const params = new URLSearchParams(req.url.slice(qIdx + 1));
			since = Math.max(0, Number(params.get('since') || 0) || 0);
		}
		const out = since > 0 ? modChatMessages.filter((m) => m.id > since) : modChatMessages.slice(-120);
		return send(res, 200, {
			messages: out,
			latestId: nextModChatId
		});
	}

	if (route === '/modchat' && req.method === 'POST') {
		return readBody(req, (body) => {
			if (body === undefined) return send(res, 413, { error: 'body too large' });
			if (!body) return send(res, 400, { error: 'bad json' });
			const opKey = String(body.key || reqOpKey() || '');
			const isOp = !!(OPERATOR_KEY && opKey === OPERATOR_KEY);
			if (isOp) {
				const sender = (typeof body.user === 'string' && body.user.trim()) ? body.user.trim().slice(0, 24) : 'Turing';
				const msg = appendModChat(sender, 'turing', body.text, '');
				if (!msg) return send(res, 400, { error: 'Message is empty' });
				return send(res, 200, { ok: true, message: msg, latestId: nextModChatId });
			}
			const account = accountFor(body.token || reqToken());
			if (!account) return send(res, 401, { error: 'Sign in first' });
			const isOwn = isOwnerAccount(account.user);
			const isMd = isModeratorAccount(account.user);
			if (!isOwn && !isMd) return send(res, 403, { error: 'Moderators only' });
			const msg = appendModChat(account.user, isOwn ? 'owner' : 'mod', body.text, '');
			if (!msg) return send(res, 400, { error: 'Message is empty' });
			return send(res, 200, { ok: true, message: msg, latestId: nextModChatId });
		});
	}

	if (route === '/chat' && req.method === 'GET') {
		const sum = onlineSummary();
		const qIdx = (req.url || '').indexOf('?');
		let since = 0;
		if (qIdx >= 0) {
			const params = new URLSearchParams(req.url.slice(qIdx + 1));
			since = Math.max(0, Number(params.get('since') || 0) || 0);
		}
		const out = since > 0 ? chatMessages.filter((m) => m.id > since) : chatMessages;
		return send(res, 200, {
			messages: out,
			latestId: nextChatId,
			onlineCount: sum.onlineCount,
			onlineNames: sum.onlineNames,
			moderators: moderatorNamesList()
		});
	}

	if (route === '/moderation' && req.method === 'POST') {
		return readBody(req, (body) => {
			if (body === undefined) return send(res, 413, { error: 'body too large' });
			if (!body) return send(res, 400, { error: 'bad json' });
			const account = accountFor(body.token);
			if (!account) return send(res, 401, { error: 'Sign in first' });
			const out = applyModeration(account.user, body.action, body.target);
			if (!out.ok) return send(res, out.status || 400, { error: out.error });
			return send(res, 200, {
				ok: true,
				target: out.target,
				moderator: out.moderator,
				banned: out.banned,
				message: out.message
			});
		});
	}

	if (route === '/friends' && req.method === 'GET') {
		const account = accountFor(reqToken());
		if (!account) return send(res, 401, { error: 'Sign in first' });
		ensureFriendArrays(account);
		return send(res, 200, {
			friends: account.friends,
			incoming: account.friendRequestsIn,
			outgoing: account.friendRequestsOut
		});
	}

	if (route === '/friends' && req.method === 'POST') {
		return readBody(req, (body) => {
			if (body === undefined) return send(res, 413, { error: 'body too large' });
			if (!body) return send(res, 400, { error: 'bad json' });
			const account = accountFor(body.token);
			if (!account) return send(res, 401, { error: 'Sign in first' });
			const out = applyFriendAction(account, body.action, body.target);
			if (!out.ok) return send(res, out.status || 400, { error: out.error });
			return send(res, 200, {
				ok: true,
				status: out.status,
				message: out.message
			});
		});
	}

	if (route === '/dms' && req.method === 'GET') {
		const account = accountFor(reqToken());
		if (!account) return send(res, 401, { error: 'Sign in first' });
		const qIdx = (req.url || '').indexOf('?');
		let peer = '';
		if (qIdx >= 0) {
			peer = (new URLSearchParams(req.url.slice(qIdx + 1)).get('with') || '').trim();
		}
		if (peer) {
			const peerKey = peer.toLowerCase();
			const peerAcc = accounts.get(peerKey);
			const sum = onlineSummary();
			const onlineSet = new Set(sum.onlineNames.map((n) => n.toLowerCase()));
			const list = dmThreads.get(dmKeyFor(account.user, peerKey)) || [];
			return send(res, 200, {
				peer: peerAcc ? peerAcc.user : peer,
				online: onlineSet.has(peerKey),
				moderator: isModeratorAccount(peerKey),
				banned: isBannedName(peerKey),
				messages: list,
				latestId: list.length ? list[list.length - 1].id : 0
			});
		}
		const dmSum = dmSummaryFor(account);
		return send(res, 200, {
			threads: dmSum.threads,
			latestIncomingDmId: dmSum.latestIncomingDmId
		});
	}

	if (route === '/dms' && req.method === 'POST') {
		return readBody(req, (body) => {
			if (body === undefined) return send(res, 413, { error: 'message too large' });
			if (!body) return send(res, 400, { error: 'bad json' });
			const rawAcc = accountForRaw(body.token);
			if (!rawAcc) return send(res, 401, { error: 'Sign in to message' });
			if (isBannedName(rawAcc.user)) return send(res, 403, { error: 'This account is banned' });
			const out = sendDirectMessage(rawAcc, body.to, body.text);
			if (!out.ok) return send(res, out.status || 400, { error: out.error });
			return send(res, 200, { ok: true, message: out.message, latestId: out.latestId });
		});
	}

	if (route === '/chat' && req.method === 'POST') {
		return readBody(req, (body) => {
			if (body === undefined) return send(res, 413, { error: 'message too large' });
			if (!body) return send(res, 400, { error: 'bad json' });
			const rawAcc = accountForRaw(body.token);
			if (!rawAcc) return send(res, 401, { error: 'Sign in to chat' });
			if (isBannedName(rawAcc.user)) return send(res, 403, { error: 'This account is banned' });
			const account = rawAcc;
			const text = cleanChatText(body.text);
			if (!text) return send(res, 400, { error: 'Message is empty' });
			if (text.startsWith('/')) {
				const dmMatch = text.match(/^\/(?:msg|dm|w)\s+([A-Za-z0-9_]{3,16})\s+(.+)$/i);
				if (dmMatch) {
					const out = sendDirectMessage(account, dmMatch[1], dmMatch[2]);
					if (!out.ok) return send(res, out.status || 400, { error: out.error });
					return send(res, 200, { ok: true, notice: 'DM sent to ' + out.message.to, dmPeer: out.message.to, latestId: nextChatId });
				}
			}
			if (text.startsWith('/') && (isOwnerAccount(account.user) || isModeratorAccount(account.user))) {
				const tm = text.match(/^\/(?:turing|modchat)\s+(.+)$/i);
				if (tm) {
					const isOwn = isOwnerAccount(account.user);
					const mc = appendModChat(account.user, isOwn ? 'owner' : 'mod', tm[1], '');
					if (!mc) return send(res, 400, { error: 'Message is empty' });
					return send(res, 200, { ok: true, notice: 'Sent to Mods + Turing chat', latestId: nextChatId });
				}
				const m = text.match(/^\/(mod|unmod|ban|unban)\s+(.+)$/i);
				if (m) {
					const out = applyModeration(account.user, m[1], m[2]);
					if (!out.ok) return send(res, out.status || 400, { error: out.error });
					return send(res, 200, { ok: true, notice: out.message, latestId: nextChatId });
				}
			}
			const now = Date.now();
			if (!isOwnerAccount(account.user) && !isModeratorAccount(account.user)) {
				const recent = (chatRates.get(account.user) || []).filter((t) => now - t < 60000);
				if (recent.length && (now - recent[recent.length - 1]) < CHAT_MIN_GAP_MS)
					return send(res, 429, { error: 'Slow down a bit' });
				if (recent.length >= CHAT_PER_MIN)
					return send(res, 429, { error: 'Too many messages, wait a moment' });
				recent.push(now);
				chatRates.set(account.user, recent);
			}
			const msg = { id: ++nextChatId, user: account.user, text: text, ts: now };
			chatMessages.push(msg);
			if (chatMessages.length > MAX_CHAT) chatMessages.splice(0, chatMessages.length - MAX_CHAT);
			try { saveChat(); } catch (e) { console.log('chat save failed: %s', e.message); }
			return send(res, 200, { ok: true, message: msg, latestId: nextChatId });
		});
	}

	/* ---------------------------------------------------------------------
	 * Accounts
	 *
	 * Three routes and no more. Registering and signing in answer the same
	 * shape, because the screen that calls them is one screen with two
	 * buttons, and /whoami is what a browser holding a month-old token uses
	 * to find out whether it is still anybody.
	 *
	 * Every failure below is the same sentence -- "that name and password do
	 * not match" -- whether the name exists or not. A login that says which
	 * half was wrong is a login that tells a stranger which names are real.
	 * ------------------------------------------------------------------- */

	if ((route === '/register' || route === '/login') && req.method === 'POST') {
		return readBody(req, (body) => {
			if (body === undefined) return send(res, 413, { error: 'body too large' });
			if (!body) return send(res, 400, { error: 'bad json' });

			const registering = route === '/register';
			const source = sourceOf(req);
			if (rateLimited(registering ? signups : logins, source,
			                registering ? REGISTER_PER_HOUR : LOGIN_PER_HOUR))
				return send(res, 429, { error: 'too many tries from here, wait a while' });

			const user = cleanUser(body.user);
			const pass = typeof body.pass === 'string' ? body.pass : '';

			if (registering) {
				// Said plainly, because these are rules about what you typed
				// and not hints about who else exists.
				if (!user) return send(res, 400, { error: 'name: 3-16 letters, numbers or _' });
				if (pass.length < 6 || pass.length > 64)
					return send(res, 400, { error: 'password: at least 6 characters' });
				if (accounts.has(user)) return send(res, 409, { error: 'that name is taken' });
				if (accounts.size >= MAX_ACCOUNTS) return send(res, 503, { error: 'no room for more accounts' });

				const salt = crypto.randomBytes(16).toString('hex');
				return hashPassword(pass, salt, (hash) => {
					if (!hash) return send(res, 500, { error: 'could not make the account' });
					if (bannedNames.has(user)) return send(res, 403, { error: 'This name is banned' });
					const account = { user: user, salt: salt, hash: hash, madeAt: Date.now(), moderator: false, banned: false, friends: [], friendRequestsIn: [], friendRequestsOut: [], skin: 'steve', skinVer: 0 };
					accounts.set(user, account);
					try { saveAccounts(); } catch (e) {
						accounts.delete(user);
						console.log('could not write accounts: %s', e.message);
						return send(res, 500, { error: 'could not make the account' });
					}
					console.log('account %s created', user);
					return send(res, 200, { ok: true, user: user, token: tokenFor(account) });
				});
			}

			const account = user && accounts.get(user);
			if (!account || !pass) return send(res, 403, { error: 'wrong name or password' });

			return hashPassword(pass, account.salt, (hash) => {
				if (!hash || hash.length !== account.hash.length ||
				    !crypto.timingSafeEqual(Buffer.from(hash, 'hex'), Buffer.from(account.hash, 'hex')))
					return send(res, 403, { error: 'wrong name or password' });
				if (isBannedName(account.user))
					return send(res, 403, { error: 'This account is banned' });
				return send(res, 200, { ok: true, user: account.user, token: tokenFor(account), admin: isOwnerAccount(account.user), moderator: isModeratorAccount(account.user), settings: account.settings || '' });
			});
		});
	}

	/* Is this token still anybody, and what does it own?
	 *
	 * Both in one answer because the page asks both at the same moment and for
	 * the same reason: the game asks canManageServer() as the selection moves,
	 * which has to be answered without a round trip, so the page keeps the list
	 * and refreshes it rather than asking per row. */
	if (route === '/whoami' && req.method === 'POST') {
		return readBody(req, (body) => {
			if (!body) return send(res, 400, { error: 'bad json' });
			const account = accountForRaw(body.token);
			if (!account) return send(res, 403, { error: 'not signed in' });
			if (isBannedName(account.user)) return send(res, 403, { error: 'This account is banned', banned: true });

			const admin = isOwnerAccount(account.user);
			const moderator = isModeratorAccount(account.user);
			const mine = [];
			for (const s of running.values())
				if (s.ownerAccount === account.user || (admin && !s.id.startsWith('global-'))) mine.push(s.id);
			return send(res, 200, { ok: true, user: account.user, admin: admin, moderator: moderator, servers: mine, max: WORLDS_PER_ACCOUNT, settings: account.settings || '' });
		});
	}

	if (route === '/settings' && req.method === 'POST') {
		return readBody(req, (body) => {
			if (body === undefined) return send(res, 413, { error: 'body too large' });
			if (!body) return send(res, 400, { error: 'bad json' });
			const account = accountFor(body.token);
			if (!account) return send(res, 403, { error: 'not signed in' });
			if (typeof body.settings !== 'string') return send(res, 400, { error: 'missing settings' });
			// Keep only printable ASCII key:value lines, capped at 1500 bytes.
			const clean = body.settings
				.replace(/\r/g, '')
				.split('\n')
				.map((l) => l.replace(/[^\x20-\x7e]/g, '').trim())
				.filter((l) => /^[a-zA-Z0-9_.-]+:[^\n]*$/.test(l))
				.join('\n')
				.slice(0, 1500);
			account.settings = clean;
			try { saveAccounts(); } catch (e) {
				return send(res, 500, { error: 'could not save settings' });
			}
			return send(res, 200, { ok: true });
		});
	}

	if (route === '/create' && req.method === 'POST') {
		return readBody(req, (body) => {
			if (body === undefined) return send(res, 413, { error: 'body too large' });
			if (!body) return send(res, 400, { error: 'bad json' });

			const source = sourceOf(req);
			const now = Date.now();
			const recent = (creates.get(source) || []).filter((t) => now - t < 3600000);
			if (recent.length >= CREATE_PER_HOUR)
				return send(res, 429, { error: 'too many worlds from here, try later' });

			if (running.size >= MAX_SERVERS)
				return send(res, 503, { error: 'no free slots' });

			/* Signed in or not.
			 *
			 * Both are allowed, and which one you used decides who owns the
			 * world: an account if there is one, otherwise the browser secret
			 * this has always minted. Keeping the anonymous path is what lets
			 * accounts be added without invalidating a single world that
			 * already exists -- the check below simply grew a second way to
			 * pass, and every old world still answers to its old key. */
			const isOperator = !!(OPERATOR_KEY && String(body.key || '') === OPERATOR_KEY);
			const account = accountFor(body.token);
			const isAdmin = !!(account && isOwnerAccount(account.user));
			if (!account && !isOperator)
				return send(res, 401, { error: 'sign in to create a server' });
			if (account && !isAdmin && worldsOf(account.user) >= WORLDS_PER_ACCOUNT)
				return send(res, 429, {
					error: 'you already have ' + WORLDS_PER_ACCOUNT + ' servers up'
				});

			const name = cleanName(body.name) || 'World';
			const id = idFor(name);
			if (!id) return send(res, 503, { error: 'no free name' });

			const port = freePort();
			if (!port) return send(res, 503, { error: 'no free port' });

			const password = typeof body.password === 'string' ? body.password : '';
			const salt = password ? crypto.randomBytes(8).toString('hex') : '';

			/* Who may delete or reconfigure this world. Handed back once, to the
			 * page that asked for it, and kept here only as a hash -- so this
			 * file being readable does not hand anybody else the world.
			 *
			 * Only minted for a world made signed out. With an account there is
			 * already something durable to hang ownership on, and a second key
			 * would only be a second way to lose it. */
			const owner = account ? '' : crypto.randomBytes(16).toString('hex');
			const entry = {
				id: id, name: name, world: cleanName(body.world) || 'dedicated', port: port,
				/* Fixed when the world is made and never after: the mode is
				 * written into level.dat at generation, so changing it here
				 * later would just be a lie the board told about the world. */
				mode: body.mode === 'survival' ? 'survival' : 'creative',
				creativeHazards: body.creativeHazards === false ? false : defaultCreativeHazards(id),
				creativeNetherReactor: body.creativeNetherReactor === false ? false : defaultCreativeNetherReactor(id),
				/* Numeric seeds stay as numbers (including "0"); text seeds like
				 * "nyan" are hashed with MCPE 0.6.1 Util::hashCode into a safe
				 * integer string. Empty means the server picks one. */
				seed: parseMcpeSeed(body.seed),
				salt: salt,
				passwordHash: password ? crypto.createHash('sha256').update(salt + password).digest('hex') : '',
				ownerHash: owner ? crypto.createHash('sha256').update(owner).digest('hex') : '',
				ownerAccount: account ? account.user : '',
				activePlayers: []
			};

			running.set(id, entry);
			try { start(entry); } catch (e) {
				running.delete(id);
				return send(res, 500, { error: 'could not start' });
			}
			recent.push(now);
			creates.set(source, recent);
			publish();

			// The only time the owner secret is ever sent anywhere. Absent when
			// an account owns the world, which is the point of having one.
			return send(res, 200, {
				id: id, name: name, locked: !!entry.passwordHash,
				owner: owner, ownerAccount: entry.ownerAccount
			});
		});
	}

	/* Activity, so that idle reaping has something to go on -- and the wake
	 * call for a world that is asleep. The lobby's switch posts it: once a
	 * minute for a world with datagrams flowing, and the moment anything
	 * knocks at one without a process. Anybody else can say a server is busy
	 * too, which is fine: the failure it buys is a world staying up that could
	 * have gone down, or waking for nobody -- and never one going down
	 * underneath a player. */
	if (route === '/seen' && req.method === 'POST') {
		return readBody(req, (body) => {
			if (!body) return send(res, 400, { error: 'bad json' });
			const entry = running.get(String(body.id || ''));
			if (entry) {
				entry.seenAt = Date.now();
				wake(entry);
			}
			return send(res, 200, { ok: true });
		});
	}

	/* Who is asking, for the routes that change a world rather than list one.
	 *
	 * Two ways in and no third: the browser that made the world, or an operator
	 * with the key. Anonymous is not one of them -- the page is public, and a
	 * delete button anybody could reach is a way to lose somebody's evening. */
	function mayManage(entry, body) {
		if (OPERATOR_KEY && String(body.key || '') === OPERATOR_KEY) return true;
		const reqAccount = accountFor(body.token);
		if (reqAccount && isOwnerAccount(reqAccount.user) && !entry.id.startsWith('global-')) return true;

		/* A world is owned one way or the other and never both, so this is a
		 * branch rather than two chances: an account-owned world has no owner
		 * hash to fall back to, and letting it fall through would only mean
		 * comparing a secret against an empty string. */
		if (entry.ownerAccount) {
			const account = accountFor(body.token);
			return !!account && account.user === entry.ownerAccount;
		}

		const owner = String(body.owner || '');
		if (!owner || !entry.ownerHash) return false;
		// A world made before owners existed has no hash, and a file edited by
		// hand could have a malformed one; timingSafeEqual throws on a length
		// mismatch, so the shape is checked before the value.
		if (!/^[0-9a-f]{64}$/.test(entry.ownerHash)) return false;
		const given = crypto.createHash('sha256').update(owner).digest('hex');
		return crypto.timingSafeEqual(Buffer.from(given, 'hex'), Buffer.from(entry.ownerHash, 'hex'));
	}

	/* Deleting a world stops it and moves its directory aside; it does not
	 * remove anything. A world is the one thing here that cannot be rebuilt --
	 * the binary, the page and the services can all be reinstalled from the
	 * repo, and what somebody spent an evening building cannot. The dot prefix
	 * keeps the leftovers out of the id space, so restore() never finds them
	 * and an operator can sweep them up whenever. */
	if (route === '/delete' && req.method === 'POST') {
		return readBody(req, (body) => {
			if (!body) return send(res, 400, { error: 'bad json' });
			const entry = running.get(String(body.id || ''));
			if (!entry) return send(res, 404, { error: 'no such server' });
			if (!mayManage(entry, body)) return send(res, 403, { error: 'not yours' });

			stop(entry);
			const dir = path.join(ROOT, entry.id);
			try {
				const stamp = new Date().toISOString().replace(/[-:T]/g, '').slice(0, 14);
				fs.renameSync(dir, path.join(ROOT, '.deleted-' + entry.id + '-' + stamp));
			} catch (e) {
				console.log('%s: could not archive %s: %s', entry.id, dir, e.message);
			}
			console.log('%s deleted', entry.id);
			return send(res, 200, { ok: true });
		});
	}

	/* Renaming, and setting or clearing the password.
	 *
	 * The mode is deliberately not here: it is written into level.dat when the
	 * world is generated, so changing it on this side would only be the board
	 * telling a story about a world that disagreed.
	 *
	 * A password change takes effect on the next datagram, because the lock
	 * lives in the lobby's switch and the lobby re-reads this file whenever it
	 * changes -- which is also why nothing needs restarting for it. */
	if (route === '/configure' && req.method === 'POST') {
		return readBody(req, (body) => {
			if (!body) return send(res, 400, { error: 'bad json' });
			const entry = running.get(String(body.id || ''));
			if (!entry) return send(res, 404, { error: 'no such server' });
			if (!mayManage(entry, body)) return send(res, 403, { error: 'not yours' });

			if (typeof body.name === 'string' && cleanName(body.name))
				entry.name = cleanName(body.name);

			/* Handing a world to an account, which only an operator may do.
			 *
			 * There is deliberately no route by which a *visitor* claims an
			 * unowned world -- that would be a race whose prize is somebody
			 * else's evening, and every world made from now on has an owner
			 * from the moment it exists. This exists for the handful made
			 * before accounts did, and it is a person with the key deciding,
			 * not the first browser to ask. */
			if (OPERATOR_KEY && String(body.key || '') === OPERATOR_KEY &&
			    typeof body.ownerAccount === 'string') {
				const to = cleanUser(body.ownerAccount);
				if (to && !accounts.has(to)) return send(res, 404, { error: 'no such account' });
				entry.ownerAccount = to;
				entry.ownerHash = '';   // one owner, one way
				console.log('%s now belongs to %s', entry.id, to || '(nobody)');
			}

			if (typeof body.password === 'string') {
				if (body.password) {
					entry.salt = crypto.randomBytes(8).toString('hex');
					entry.passwordHash = crypto.createHash('sha256')
						.update(entry.salt + body.password).digest('hex');
				} else {
					entry.salt = '';
					entry.passwordHash = '';
				}
			}

			publish();
			return send(res, 200, {
				ok: true, name: entry.name, locked: !!entry.passwordHash,
				ownerAccount: entry.ownerAccount || ''
			});
		});
	}

	// An operator putting a world to bed by hand. Asleep, not gone: it keeps
	// its place on the board and the next join wakes it, which is all "stop"
	// can safely mean now that only /delete forgets.
	if (route === '/stop' && req.method === 'POST') {
		return readBody(req, (body) => {
			if (!body) return send(res, 400, { error: 'bad json' });
			if (!OPERATOR_KEY || String(body.key || '') !== OPERATOR_KEY)
				return send(res, 403, { error: 'not an operator' });
			const entry = running.get(String(body.id || ''));
			if (!entry) return send(res, 404, { error: 'no such server' });
			sleep(entry);
			return send(res, 200, { ok: true, asleep: true });
		});
	}

	return send(res, 404, { error: 'not found', service: NAME });
});

setInterval(() => {
	const now = Date.now();
	for (const entry of running.values())
		if (entry.child && !entry.sleeping && now - entry.seenAt > IDLE_MS) {
			console.log('%s idle for %d minutes, going to sleep', entry.id, Math.round((now - entry.seenAt) / 60000));
			sleep(entry);
		}
}, SWEEP_MS).unref();

/* What was running when this last stopped.
 *
 * The servers file is this process's own record as much as it is the lobby's
 * input, so starting up means reading it back and putting the worlds it names
 * back on their ports. Without this a restart of the manager is indistinguishable
 * from every world being deleted -- the children die with it either way, but
 * only this decides whether they come back.
 *
 * Ids and ports are taken from the file rather than reallocated, so a world
 * keeps its place on the board and its directory across a restart. */
function restore() {
	let list;
	try {
		list = JSON.parse(fs.readFileSync(SERVERS_FILE, 'utf8'));
	} catch (e) {
		return;   // nothing was running, or nothing readable. Either way: start empty.
	}
	if (!Array.isArray(list)) return;

	let startedCount = 0;
	for (const entry of list) {
		const id = typeof entry.id === 'string' ? entry.id.replace(/[^a-z0-9-]/g, '') : '';
		const port = Number(entry.port);
		if (!id || !(port >= PORT_FIRST && port <= PORT_LAST)) continue;
		if (running.size >= MAX_SERVERS || running.has(id)) continue;

		const restored = {
			id: id,
			name: cleanName(entry.name) || 'World',
			world: cleanName(entry.world) || 'dedicated',
			port: port,
			mode: entry.mode === 'survival' ? 'survival' : 'creative',
			creativeHazards: typeof entry.creativeHazards === 'boolean' ? entry.creativeHazards : defaultCreativeHazards(id),
			creativeNetherReactor: typeof entry.creativeNetherReactor === 'boolean' ? entry.creativeNetherReactor : defaultCreativeNetherReactor(id),
			seed: parseMcpeSeed(entry.seed),
			salt: typeof entry.salt === 'string' ? entry.salt : '',
			passwordHash: typeof entry.passwordHash === 'string' ? entry.passwordHash : '',
			ownerHash: typeof entry.ownerHash === 'string' ? entry.ownerHash : '',
			ownerAccount: cleanUser(entry.ownerAccount),
			activePlayers: [],
			startedAt: 0,
			seenAt: 0
		};
		running.set(id, restored);
		const wantAwake = entry.up !== false && (startedCount < MAX_AWAKE || id.startsWith('global-'));
		if (wantAwake) {
			try { start(restored); startedCount++; } catch (e) { running.delete(id); }
		}
	}
	if (running.size) console.log('restored %d world(s) (%d awake)', running.size, startedCount);
}

loadAccounts();
writeModerationFile();
loadChat();
loadModChat();
loadDms();
restore();
publish();
server.listen(PORT, HOST, () => {
	console.log(NAME + '/' + VERSION + ' listening on ' + HOST + ':' + PORT +
	            ' (bin ' + BIN + ', root ' + ROOT + ', max ' + MAX_SERVERS +
	            ', ports ' + PORT_FIRST + '-' + PORT_LAST + ')');
});

for (const signal of ['SIGINT', 'SIGTERM'])
	process.on(signal, () => {
		if (leaving) return;
		leaving = true;   // before any stop(), or the record goes with them

		const children = Array.from(running.values());
		console.log(NAME + ' stopping; ' + children.length + ' world(s) going down with it');
		// Children are ours, so they go when we do -- but cleanly, so the levels
		// are saved rather than lost.
		for (const entry of children) stop(entry);

		/* Wait for them to actually be gone.
		 *
		 * This used to count to 1500ms and exit. A world saves a 21 MB
		 * chunks.dat on the way down and does not always manage it in a second
		 * and a half, and exiting first hands the rest to systemd's SIGKILL --
		 * so the save that the SIGINT above exists to allow was being cut off
		 * by the very thing that sent it. Waiting is not a courtesy here; it is
		 * the whole point of stopping them one at a time.
		 *
		 * Bounded, because a world that will not go down must not wedge a
		 * restart. TimeoutStopSec is 30s and SendSIGKILL sweeps up after it, so
		 * this stays well inside that and lets systemd be the backstop. */
		let pending = 0;
		let done = false;
		const leave = () => { if (done) return; done = true; process.exit(0); };

		for (const entry of children) {
			if (!entry.child || entry.child.exitCode !== null || entry.child.signalCode !== null)
				continue;
			pending++;
			entry.child.once('exit', () => {
				if (--pending === 0) {
					console.log('all worlds saved and stopped');
					leave();
				}
			});
		}

		if (!pending) return leave();
		setTimeout(() => {
			console.log('gave up waiting for ' + pending + ' world(s)');
			leave();
		}, 20000);
	});
