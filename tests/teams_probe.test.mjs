// Offline fake app only: stdio replies + broker pushes, no hosts or credentials.
// Friends lobby v2 (https://yougame.co/sdk.md "Searching from a v2 lobby"): a friends-lobby-2 home declaring one
// `doubles` mode -> hello -> host start {rev, queue} -> party.queueing -> search ticket naming friends_mode ->
// /match -> matched -> party-matched on the home -> /room whose welcome.room.seats has player and open seats.
import { before, test } from 'node:test';
import assert from 'node:assert/strict';
import { execFileSync, spawn, spawnSync } from 'node:child_process';
import { mkdtempSync, mkdirSync, readFileSync, copyFileSync, rmSync } from 'node:fs';
import { createInterface } from 'node:readline';
import { fileURLToPath } from 'node:url';
import path from 'node:path';

const root = fileURLToPath(new URL('..', import.meta.url));
const build = path.join(root, 'example/build');
const source = path.join(root, 'example/teams_probe.c');
const binary = path.join(build, 'teams_probe_test');
const sleep = ms => new Promise(resolve => setTimeout(resolve, ms));
const mu = (op, rest = {}) => ({ t: 'yg.mu.lobby', v: 1, op, ...rest });
const fixtureMe = 'fixture-seat-a';
const fixtureName = 'Synthetic Public Name';
// This is deliberately not signed or usable by any service.
const ticket = extra => `${Buffer.from(JSON.stringify({ p: fixtureMe, ...extra })).toString('base64url')}.offline`;

before(() => {
  mkdirSync(build, { recursive: true });
  const options = { cwd: root, env: { ...process.env, TMPDIR: build }, stdio: 'pipe' };
  execFileSync('clang', ['-std=c99', '-Wall', '-Wextra', '-Wpedantic', '-Werror', '-pthread', '-DTP_TESTING', source, '-o', binary], options);
  execFileSync('clang', ['-std=c99', '-Wall', '-Wextra', '-Wpedantic', '-Werror', '-pthread', '-fsyntax-only', source], options);
  execFileSync('/opt/homebrew/bin/x86_64-w64-mingw32-gcc', ['-std=c99', '-O2', '-Wall', '-Wextra', '-Werror', '-mwindows', source,
    '-o', path.join(build, 'teams_probe.exe'), '-lgdi32', '-ladvapi32', '-lshell32', '-lole32'], options);
}, { timeout: 60_000 });

class FakeApp {
  constructor(t, { after, holdTicket = false, refuseTicket = false, broker = true } = {}) {
    this.dir = mkdtempSync(path.join(build, 'fake-app-'));
    const exe = path.join(this.dir, 'teams_probe');
    copyFileSync(binary, exe);
    this.sent = []; this.frames = []; this.requests = []; this.screens = [];
    this.holdTicket = holdTicket; this.refuseTicket = refuseTicket;
    this.home = null; this.homeConn = null; this.queueConn = null; this.matchConn = null;
    this.nextConn = 10; this.rev = 0; this.problem = null;
    this.child = spawn(exe, after === undefined ? [] : ['--after', String(after)], {
      cwd: this.dir, env: { ...process.env, YOUGAME_STDIO: '1' }, stdio: ['pipe', 'pipe', 'pipe'],
    });
    this.closed = new Promise(resolve => this.child.on('close', code => { this.exitCode = code; resolve(code); }));
    // Drain without echoing the child's log to test output.
    this.child.stderr.on('data', () => {});
    this.child.stdin.on('error', () => {});
    createInterface({ input: this.child.stdout }).on('line', line => {
      try {
        assert.ok(line.startsWith('yg '), 'stdout contains only bridge records');
        const m = JSON.parse(line.slice(3)); this.requests.push(m);
        switch (m.type) {
          case 'hello':
            this.reply(m, { player: { id: fixtureMe, name: fixtureName }, game: { slug: 'teams-probe-agent-test' },
              ...(broker ? { netBroker: { version: 1, mode: 'yougame', limits: {
                maxConnections: 8, opensPerSecond: 10, openBurst: 10, maxMessageBytes: 16384,
                messagesPerSecond: 200, bytesPerSecond: 1000000,
              } } } : {}),
            }); break;
          case 'mpTicket':
            if (this.holdTicket) break;
            if (this.refuseTicket) { this.write({ re: m.id, ok: false, code: 'teams_lobby_off', error: 'Fixture refusal text' }); break; }
            this.answerTicket(m); break;
          case 'netOpen': {
            const conn = ++this.nextConn;
            if (!m.room) this.queueConn = conn;
            else if (m.room === this.home) this.homeConn = conn;
            else this.matchConn = conn;
            this.reply(m, { conn }); this.push({ type: 'net', conn, event: 'open' });
            if (conn === this.homeConn) {
              this.frame(conn, { t: 'welcome', me: fixtureMe, players: [{ id: fixtureMe, name: fixtureName }],
                room: { queue: 'private', mode: 'doubles', size: 4 } });
              this.homeState();
            } else if (conn === this.queueConn) this.frame(conn, { t: 'searching' });
            else this.frame(conn, this.matchWelcome());
            break;
          }
          case 'netSend': {
            const f = JSON.parse(m.data); this.sent.push({ conn: m.conn, ...f }); this.reply(m, {});
            if (m.conn === this.homeConn && f.t === 'yg.mu.lobby') {
              if (f.op === 'hello') { this.ready = true; this.homeState(); }
              if (f.op === 'start') {
                assert.equal(f.rev, this.rev, 'start uses the latest authoritative revision');
                assert.equal(f.queue, 'casual', 'a v2 search is the host start with a queue');
                assert.equal(f.stage, undefined);
                this.homeState(true);
                this.frame(m.conn, { t: 'lobby', party: { queueing: { queue: 'casual', id: 'fixturesearch0001', n: 1,
                  mode: 'doubles', players: 4, minPlayers: 2 } } });
              }
            }
            break;
          }
          case 'netClose': this.reply(m, {}); this.push({ type: 'net', conn: m.conn, event: 'close', code: 1000 }); break;
          case 'probeScreen': this.screens.push(m.rows); this.reply(m, {}); break;
          case 'mpRoom': this.reply(m, {}); break;
          default: throw new Error(`Unexpected call type ${m.type}`);
        }
      } catch (error) { this.problem = error; this.child.kill(); }
    });
    t.after(async () => {
      if (this.exitCode === undefined) this.child.kill();
      await this.closed;
      rmSync(this.dir, { recursive: true, force: true });
    });
  }
  write(message) { if (this.exitCode === undefined) this.child.stdin.write(`yg ${JSON.stringify(message)}\n`); }
  reply(m, result) { this.write({ re: m.id, ok: true, result }); }
  push(push) { this.write({ push }); }
  frame(conn, data) { this.frames.push(data); this.push({ type: 'net', conn, event: 'message', data: JSON.stringify(data) }); }
  key(key) { this.push({ type: 'probeKey', key }); }
  advance(ms) { this.push({ type: 'probeAdvance', ms }); }
  homeState(searching = false) {
    this.frame(this.homeConn, mu('state', { rev: ++this.rev, searching, seats: [
      { seat: 0, kind: 'human', id: fixtureMe, ready: !!this.ready },
      { seat: 1, kind: 'open' }, { seat: 2, kind: 'open' }, { seat: 3, kind: 'open' },
    ] }));
  }
  answerTicket(m) {
    if (m.room && m.room !== this.home) {
      this.home = m.room; this.ready = false; this.rev = 0;
    }
    this.reply(m, { ticket: ticket({ c: m.room ?? null, q: m.room ? 'private' : 'casual', l: m.lobby }), url: 'https://fixture.invalid' });
  }
  async until(predicate) {
    for (let i = 0; i < 400; i++) {
      if (this.problem) throw this.problem;
      if (predicate()) return;
      assert.equal(this.exitCode, undefined, 'probe exited before expected event');
      await sleep(10);
    }
    assert.fail('Timed out waiting for fake-app protocol step');
  }
  async start() { await this.until(() => this.requests.some(m => m.type === 'hello')); await sleep(60); this.key('S'); }
  async queued() { await this.until(() => this.queueConn !== null); }
  async snapshot() {
    const previous = this.screens.length;
    this.push({ type: 'probeScreen' }); await this.until(() => this.screens.length > previous);
    return this.screens.at(-1);
  }
  // The declared-seats room's welcome: room.seats names each seat's team and computer (of, local), never a slot.
  matchWelcome() {
    const { full, bad } = this.match ?? {};
    const people = [
      { id: fixtureMe, connectionId: 'conn-a', localIndex: 0, slot: 0, name: fixtureName },
      { id: 'fixture-seat-b', connectionId: 'conn-b', localIndex: 0, slot: 1, name: '' },
      { id: 'fixture-seat-c', connectionId: 'conn-c', localIndex: 0, slot: 2, name: 'Zoë 🎮' },
      ...(full ? [{ id: 'fixture-seat-d', connectionId: 'conn-d', localIndex: 0, slot: 3, name: 'Fourth' }] : []),
    ];
    const seats = [
      { of: 'conn-c', local: 0, team: 1, kind: 'player' },
      { of: 'conn-a', local: 0, team: 0, kind: 'player' },
      { of: 'conn-b', local: 0, team: bad ? 1 : 0, kind: 'player' },
      full ? { of: 'conn-d', local: 0, team: 1, kind: 'player' } : { team: 1, kind: 'open' },
    ];
    return { t: 'welcome', me: fixtureMe, players: people.map(p => ({ id: p.id, name: p.name })), participants: people,
      room: { queue: 'casual', mode: 'doubles', size: 4, seats } };
  }
  async matched({ full = false, bad = false, replacement = false } = {}) {
    this.advance(20_000);
    this.match = { full, bad };
    const fresh = ticket({ c: null, q: 'casual', revision: 2 });
    this.frame(this.queueConn, { t: 'matched', room: 'matchabc', slot: 0, team: 0, ...(replacement ? { ticket: fresh } : {}) });
    await this.until(() => this.matchConn !== null);
    if (replacement) assert.equal(this.requests.filter(m => m.type === 'netOpen').at(-1).ticket, fresh);
    return this.snapshot();
  }
  async quit(key = 'Q') {
    this.key(key);
    assert.equal(await this.closed, 0);
    if (this.problem) throw this.problem;
  }
  log() { return readFileSync(path.join(this.dir, 'teams_probe.log'), 'utf8'); }
}

test('three humans: app-owned home, search nonce, open-seat setup, names, keepalive and 60-second clean exit', { timeout: 15_000 }, async t => {
  const app = new FakeApp(t);
  await app.start(); await app.queued();
  const asks = app.requests.filter(m => m.type === 'mpTicket');
  assert.equal(asks.length, 2);
  const doubles = { id: 'doubles', min: 2, max: 4, teams: true, queueTeams: 2, startAfter: 20 };
  for (const ask of asks) {
    for (const old of ['teamsLobby', 'mu_doubles', 'party_room', 'partySearch', 'party'])
      assert.equal(ask[old], undefined, `no ${old}: the old Doubles home is gone`);
    assert.equal(ask.mode, 'doubles'); assert.equal(ask.players, 4);
  }
  assert.equal(asks[0].queue, 'private');
  assert.deepEqual(asks[0].lobby, { version: 1, minPlayers: 1, maxLocalPlayers: 1,
    compatibility: 'teams-probe-v1:friends-lobby-2', friends: { teams: 2, modes: [doubles] } });
  assert.equal(asks[1].queue, 'casual'); assert.equal(asks[1].room, undefined);
  assert.deepEqual(asks[1].lobby, { version: 1, minPlayers: 2, maxLocalPlayers: 2, compatibility: 'teams-probe-v1:friends-lobby-2' });
  assert.deepEqual(asks[1].friends_mode, doubles, 'the search names the declared mode exactly');
  assert.deepEqual(app.sent.filter(f => f.t === 'yg.mu.lobby').map(f => f.op), ['hello', 'start']);
  const idle = await app.snapshot(); assert.equal(idle.length, 3); assert.match(idle[1], /^Searching… \d+s$/);
  const rows = await app.matched();
  assert.equal(rows.length, 6); assert.equal(rows[0], 'Teams Probe [app]    Q / Esc  Quit');
  assert.match(rows[1], /^Started 3 of 4 after 20s$/);
  assert.deepEqual(rows.slice(2, 6), ['Team 1: Synthetic Public Name', 'Team 1: Player 2', 'Team 2: Zoë 🎮', 'Team 2: CPU (open seat filled)']);
  assert.deepEqual(app.sent.filter(f => f.t === 'party-matched').map(f => [f.conn, f.id]), [[app.homeConn, 'fixturesearch0001']]);
  app.advance(5000); await app.until(() => app.sent.some(f => f.t === 'ping' && f.conn === app.homeConn));
  const times = app.requests.filter(m => m.type === 'mpRoom' && m.code);
  assert.ok(times.every(m => m.mode === 'doubles' && m.size === 4 && m.nativeTeams === undefined));
  const homeSummary = times.find(m => m.queue === 'private');
  const playing = times.find(m => m.queue === 'casual' && m.ready === true);
  assert.ok(playing.roomEpoch > homeSummary.roomEpoch);
  assert.equal(playing.players[0].name, fixtureName, 'playing summary preserves the welcome roster');
  app.advance(54000); await sleep(60); assert.equal(app.exitCode, undefined, 'match survives 59 seconds');
  app.advance(1000); assert.equal(await app.closed, 0);
  assert.ok(app.sent.some(f => f.op === 'leave' && f.conn === app.homeConn));
  assert.ok(app.sent.some(f => f.t === 'leave' && f.conn === app.matchConn));
  assert.ok(app.requests.some(m => m.type === 'mpRoom' && m.code === null && m.roomEpoch > playing.roomEpoch));
  assert.ok(!app.requests.some(m => ['mpResult', 'submitScore'].includes(m.type)));
  assert.ok(!app.sent.some(f => ['game-report', 'finish', 'begin', 'game-start'].includes(f.t)));
  const log = app.log();
  assert.match(log, /\d{4}-\d\d-\d\dT.*STATE match/); assert.match(log, /SETUP humans=3 open=1/);
  for (const sensitive of [fixtureMe, fixtureName, asks[0].room, 'fixturesearch0001', 'fixture-match', 'offline', 'Zoë'])
    assert.equal(log.includes(sensitive), false, 'logs contain only fixed event labels and counts');
});

test('full match and a replacement matched ticket; Esc closes every socket', { timeout: 10_000 }, async t => {
  const app = new FakeApp(t, { after: 37 }); await app.start(); await app.queued();
  assert.equal(app.requests.filter(m => m.type === 'mpTicket').at(-1).friends_mode.startAfter, 37);
  const rows = await app.matched({ full: true, replacement: true });
  assert.match(rows[1], /^Full match - 20s$/); assert.ok(rows.every(s => !s.includes('CPU')));
  await app.quit('\u001b');
  assert.equal(app.requests.filter(m => m.type === 'netClose').length, 3);
});

test('cancel a pending ticket: stale answer cannot open a socket; search can restart', { timeout: 10_000 }, async t => {
  const app = new FakeApp(t, { holdTicket: true }); await app.start();
  await app.until(() => app.requests.some(m => m.type === 'mpTicket'));
  const old = app.requests.find(m => m.type === 'mpTicket');
  app.key('C'); await sleep(60); app.answerTicket(old); await sleep(60);
  assert.equal(app.requests.some(m => m.type === 'netOpen'), false);
  assert.equal((await app.snapshot())[1], 'Ready');
  app.holdTicket = false; app.key('S'); await app.queued(); await app.quit();
});

test('cancel active search closes queue and home, sends cancel/leave, and clears foreground with an epoch', { timeout: 10_000 }, async t => {
  const app = new FakeApp(t); await app.start(); await app.queued(); app.key('C');
  await app.until(() => app.requests.some(m => m.type === 'mpRoom' && m.code === null));
  assert.equal((await app.snapshot())[1], 'Ready');
  assert.equal(app.requests.filter(m => m.type === 'netClose').length, 2);
  assert.ok(app.sent.some(f => f.op === 'cancel' && f.rev === app.rev)); assert.ok(app.sent.some(f => f.op === 'leave'));
  assert.ok(app.requests.find(m => m.type === 'mpRoom' && m.code === null).roomEpoch > 0);
  const cleared = app.requests.find(m => m.type === 'mpRoom' && m.code === null).roomEpoch;
  const previous = app.requests.filter(m => m.type === 'mpTicket').length;
  app.key('S');
  await app.until(() => app.requests.filter(m => m.type === 'mpTicket').length === previous + 2);
  const reopened = app.requests.filter(m => m.type === 'mpRoom' && m.code && m.queue === 'private').at(-1);
  assert.ok(reopened.roomEpoch > cleared, 'new home follows the cleared foreground with a newer epoch');
  await app.quit();
});

test('app and room refusal code/text stay on screen and out of logs', { timeout: 10_000 }, async t => {
  const app = new FakeApp(t, { refuseTicket: true }); await app.start();
  await app.until(() => app.requests.some(m => m.type === 'mpRoom' && m.code === null));
  assert.equal((await app.snapshot()).at(-1), 'teams_lobby_off: Fixture refusal text');
  app.refuseTicket = false; app.key('S'); await app.queued();
  app.frame(app.homeConn, mu('state', { error: 'fixture_code', message: 'Private fixture detail' }));
  assert.equal((await app.snapshot()).at(-1), 'fixture_code: Private fixture detail');
  await app.quit();
  assert.ok(!app.log().includes('Private fixture detail'));
  assert.ok(!app.log().includes('Fixture refusal text'));
});

test('reject malformed open seat instead of inventing a CPU placement', { timeout: 10_000 }, async t => {
  const app = new FakeApp(t); await app.start(); await app.queued();
  const rows = await app.matched({ bad: true });
  assert.equal(rows.at(-1), 'bad_setup: Expected four seats across two teams');
  assert.ok(!app.log().includes('STATE match\n'));
  await app.quit();
});

test('no netBroker shows the refusal and still quits', { timeout: 10_000 }, async t => {
  const app = new FakeApp(t, { broker: false });
  await app.until(() => app.requests.some(m => m.type === 'hello')); await sleep(60);
  assert.match((await app.snapshot()).at(-1), /^netBroker:/);
  assert.ok(!app.requests.some(m => m.type === 'mpTicket')); await app.quit();
});

test('after accepts only whole seconds 1..600; Windows artifact is PE', () => {
  for (const value of ['0', '601', '-1', '1.5', 'junk']) {
    assert.throws(() => execFileSync(binary, ['--after', value], { stdio: 'pipe' }), { status: 2 });
  }
  assert.equal(readFileSync(path.join(build, 'teams_probe.exe')).subarray(0, 2).toString(), 'MZ');
});

test('existing native SDK transport regression suite', { timeout: 90_000 }, t => {
  const exe = path.join(build, 'yougame_test');
  execFileSync('clang', ['-std=c99', '-Wall', '-Wextra', '-Wpedantic', '-Werror', '-pthread',
    path.join(root, 'tests/yougame_test.c'), '-o', exe], { cwd: root, env: { ...process.env, TMPDIR: build }, stdio: 'pipe' });
  const temp = mkdtempSync(path.join(build, 'sdk-regression-'));
  try {
    const result = spawnSync(exe, [temp], { stdio: 'pipe', timeout: 80_000 });
    assert.equal(result.status, 0, 'existing SDK suite succeeds');
    const count = result.stderr.toString().match(/\d+ checks, 0 failed/);
    assert.ok(count); t.diagnostic(count[0]);
  } finally { rmSync(temp, { recursive: true, force: true }); }
});
