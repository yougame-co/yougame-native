// Offline fake app only: stdio replies with canned cup answers, no hosts or credentials.
// Watch Probe's cup menu: T lists (tournamentsMine + tournamentsList), 1-5 gets a cup, J/L join and
// leave it, Y plays it (tournamentsPlay's room, then mpTicket for that room as a friends room).
import { before, test } from "node:test";
import assert from "node:assert/strict";
import { execFileSync, spawn } from "node:child_process";
import { existsSync, mkdtempSync, mkdirSync, readFileSync, copyFileSync, rmSync } from "node:fs";
import { createInterface } from "node:readline";
import { fileURLToPath } from "node:url";
import path from "node:path";

const root = fileURLToPath(new URL("..", import.meta.url));
const build = path.join(root, "example/build");
const source = path.join(root, "example/watch_probe.c");
const binary = path.join(build, "watch_probe_test");
const mingw = "/opt/homebrew/bin/x86_64-w64-mingw32-gcc";
const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

const fixtureMe = "fixture-seat-a";
const fixtureName = "Synthetic Public Name";
const cupA = "11111111-2222-4333-8444-555555555555";
const cupB = "66666666-7777-4888-9999-aaaaaaaaaaaa";
const cupRoom = "cupfix12";
const noticeText = "Fixture notice: matches keep replays";
const noticeVersion = "fixture-notice-v1";
// This is deliberately not signed or usable by any service.
const ticket = (extra) =>
  `${Buffer.from(JSON.stringify({ p: fixtureMe, ...extra })).toString("base64url")}.offline`;

before(
  () => {
    mkdirSync(build, { recursive: true });
    const options = { cwd: root, env: { ...process.env, TMPDIR: build }, stdio: "pipe" };
    execFileSync(
      "clang",
      ["-std=c99", "-Wall", "-Wextra", "-Wpedantic", "-Werror", "-pthread", source, "-o", binary],
      options,
    );
    if (existsSync(mingw)) {
      execFileSync(
        mingw,
        [
          "-std=c99",
          "-O2",
          "-Wall",
          "-Wextra",
          "-Wpedantic",
          "-Werror",
          "-mwindows",
          source,
          "-o",
          path.join(build, "watch_probe.exe"),
          "-lgdi32",
          "-ladvapi32",
          "-lshell32",
          "-lole32",
        ],
        options,
      );
    }
  },
  { timeout: 60_000 },
);

const card = (id, name, status, players, max) => ({
  id,
  name,
  status,
  format: "single",
  players,
  max,
  startsAt: null,
  host: "Fixture Host",
  champion: null,
});

class FakeApp {
  constructor(t, { refuseJoin = false } = {}) {
    this.dir = mkdtempSync(path.join(build, "fake-app-"));
    const exe = path.join(this.dir, "watch_probe");
    copyFileSync(binary, exe);
    this.requests = [];
    this.screens = [];
    this.sent = [];
    this.joined = false;
    this.refuseJoin = refuseJoin;
    this.nextConn = 10;
    this.roomConn = null;
    this.problem = null;
    this.child = spawn(exe, ["--log", path.join(this.dir, "watch_probe.log")], {
      cwd: this.dir,
      env: { ...process.env, YOUGAME_STDIO: "1" },
      stdio: ["pipe", "pipe", "pipe"],
    });
    this.closed = new Promise((resolve) =>
      this.child.on("close", (code) => {
        this.exitCode = code;
        resolve(code);
      }),
    );
    this.child.stderr.on("data", () => {});
    this.child.stdin.on("error", () => {});
    createInterface({ input: this.child.stdout }).on("line", (line) => {
      try {
        assert.ok(line.startsWith("yg "), "stdout contains only bridge records");
        const m = JSON.parse(line.slice(3));
        this.requests.push(m);
        switch (m.type) {
          case "hello":
            this.reply(m, {
              player: { id: fixtureMe, name: fixtureName },
              game: { slug: "watch-probe-agent-test" },
              netBroker: {
                version: 1,
                mode: "yougame",
                limits: {
                  maxConnections: 8,
                  opensPerSecond: 10,
                  openBurst: 10,
                  maxMessageBytes: 16384,
                  messagesPerSecond: 200,
                  bytesPerSecond: 1000000,
                },
              },
            });
            break;
          case "tournamentsList":
            this.reply(m, {
              cups: [
                card(cupA, "Fixture Cup Alpha", "open", 3, 8),
                card(cupB, "Fixture Cup Beta", "running", 4, 4),
              ],
            });
            break;
          case "tournamentsMine":
            this.reply(m, { cups: [this.view(cupB)] });
            break;
          case "tournamentsGet":
            this.reply(m, this.view(m.cup));
            break;
          case "tournamentsJoin":
            if (this.refuseJoin) {
              this.write({
                re: m.id,
                ok: false,
                code: "conflict",
                error: "Fixture: sign-up is closed",
              });
              break;
            }
            this.joined = true;
            this.reply(m, { ok: true });
            break;
          case "tournamentsLeave":
            this.joined = false;
            this.reply(m, { ok: true });
            break;
          case "tournamentsPlay":
            this.reply(m, { room: cupRoom, match: "fixture-match-id" });
            break;
          case "mpTicket":
            this.reply(m, {
              ticket: ticket({ c: m.room ?? null, q: m.queue ?? "casual" }),
              url: "https://fixture.invalid",
            });
            break;
          case "friendsLive":
            this.reply(m, { matches: [] });
            break;
          case "netOpen": {
            const conn = ++this.nextConn;
            this.roomConn = conn;
            this.reply(m, { conn });
            this.push({ type: "net", conn, event: "open" });
            this.frame(conn, { t: "welcome", me: fixtureMe, host: fixtureMe, seat: 0, mr: 1 });
            break;
          }
          case "netSend":
            this.sent.push({ conn: m.conn, ...JSON.parse(m.data) });
            this.reply(m, {});
            break;
          case "netClose":
            this.reply(m, {});
            this.push({ type: "net", conn: m.conn, event: "close", code: 1000 });
            break;
          case "probeScreen":
            this.screens.push(m.rows);
            this.reply(m, {});
            break;
          default:
            throw new Error(`Unexpected call type ${m.type}`);
        }
      } catch (error) {
        this.problem = error;
        this.child.kill();
      }
    });
    t.after(async () => {
      if (this.exitCode === undefined) this.child.kill();
      await this.closed;
      rmSync(this.dir, { recursive: true, force: true });
    });
  }
  view(id) {
    const name = id === cupA ? "Fixture Cup Alpha" : "Fixture Cup Beta";
    const players = [
      { name: "Other Fixture", seed: 1 },
      ...(this.joined || id === cupB ? [{ name: fixtureName, seed: 2, you: true }] : []),
    ];
    const next =
      id === cupB
        ? {
            id: "fixture-match-id",
            bracket: "W",
            round: 1,
            slot: 0,
            p1: 0,
            p2: 1,
            status: "ready",
            winner: null,
            score: null,
            deadline: null,
            mine: true,
          }
        : null;
    return {
      id,
      name,
      status: id === cupA ? "open" : "running",
      format: "single",
      startsAt: null,
      max: 8,
      rounds: 3,
      host: "Fixture Host",
      players,
      matches: next ? [next] : [],
      champion: null,
      you: { joined: this.joined || id === cupB, host: false, signedIn: true, next },
      notice: id === cupA ? { text: noticeText, version: noticeVersion } : null,
    };
  }
  write(message) {
    if (this.exitCode === undefined) this.child.stdin.write(`yg ${JSON.stringify(message)}\n`);
  }
  reply(m, result) {
    this.write({ re: m.id, ok: true, result });
  }
  push(push) {
    this.write({ push });
  }
  frame(conn, data) {
    this.push({ type: "net", conn, event: "message", data: JSON.stringify(data) });
  }
  key(key) {
    this.push({ type: "probeKey", key });
  }
  of(type) {
    return this.requests.filter((m) => m.type === type);
  }
  async until(predicate) {
    for (let i = 0; i < 400; i++) {
      if (this.problem) throw this.problem;
      if (predicate()) return;
      assert.equal(this.exitCode, undefined, "probe exited before expected event");
      await sleep(10);
    }
    assert.fail("Timed out waiting for fake-app protocol step");
  }
  async press(key, type) {
    const before = this.of(type).length;
    this.key(key);
    await this.until(() => this.of(type).length > before);
    await sleep(40); // the answer lands, the probe reads it
    return this.of(type).at(-1);
  }
  async start() {
    await this.until(() => this.requests.some((m) => m.type === "hello"));
    await sleep(80);
  }
  async snapshot() {
    const previous = this.screens.length;
    this.push({ type: "probeScreen" });
    await this.until(() => this.screens.length > previous);
    return this.screens.at(-1);
  }
  async end() {
    this.child.stdin.end();
    assert.equal(await this.closed, 0);
    if (this.problem) throw this.problem;
  }
  log() {
    return readFileSync(path.join(this.dir, "watch_probe.log"), "utf8");
  }
}

test(
  "cups: list, get, join, leave and play send the right types and fields; names stay off the log",
  { timeout: 15_000 },
  async (t) => {
    const app = new FakeApp(t);
    await app.start();

    await app.press("T", "tournamentsList");
    await app.until(() => app.of("tournamentsMine").length === 1);
    assert.deepEqual(
      Object.keys(app.of("tournamentsList")[0]).sort(),
      ["id", "type"],
      "list asks the default state",
    );
    assert.deepEqual(Object.keys(app.of("tournamentsMine")[0]).sort(), ["id", "type"]);
    let rows = await app.snapshot();
    assert.deepEqual(
      rows.slice(2, 5),
      ["1  Fixture Cup Beta  running  2/8", "2  Fixture Cup Alpha  open  3/8", "1-5 pick  B back"],
      "my cups first, each cup once, number name state players",
    );

    const get = await app.press("2", "tournamentsGet");
    assert.equal(get.cup, cupA);
    rows = await app.snapshot();
    assert.deepEqual(rows.slice(2, 6), [
      "Fixture Cup Alpha  open  1/8",
      noticeText,
      "You: not in",
      "J join  L leave  Y play  V I won  B back",
    ]);

    const join = await app.press("J", "tournamentsJoin");
    assert.equal(join.cup, cupA);
    assert.equal(join.notice, noticeVersion);
    await app.until(() => app.of("tournamentsGet").length === 2);
    await sleep(40);
    assert.ok((await app.snapshot()).includes("You: in, seed 2"));

    const leave = await app.press("L", "tournamentsLeave");
    assert.deepEqual(Object.keys(leave).sort(), ["cup", "id", "type"]);
    assert.equal(leave.cup, cupA);
    await app.until(() => app.of("tournamentsGet").length === 3);
    await sleep(40);
    assert.ok((await app.snapshot()).includes("You: not in"));

    app.key("B");
    await sleep(40);
    assert.equal((await app.snapshot()).at(-3), "1-5 pick  B back", "B goes back to the list");
    await app.press("1", "tournamentsGet");
    rows = await app.snapshot();
    assert.ok(rows.includes("Your match: round 1, ready"));

    const play = await app.press("Y", "tournamentsPlay");
    assert.deepEqual(Object.keys(play).sort(), ["cup", "id", "type"]);
    assert.equal(play.cup, cupB);
    await app.until(() => app.roomConn !== null);
    const ask = app.of("mpTicket").at(-1);
    assert.equal(ask.room, cupRoom);
    assert.equal(ask.queue, "friends");
    assert.equal(ask.players, 2);
    assert.equal(ask.links_flag, 1);
    assert.equal(app.of("netOpen").at(-1).room, cupRoom, "the room the play answer named");
    await app.until(() => app.sent.some((f) => f.t === "ready"));
    rows = await app.snapshot();
    assert.ok(rows.includes(`Room: ${cupRoom}`));

    app.key("Q");
    await app.until(() => app.of("netClose").length === 1);
    await app.end();
    const log = app.log();
    assert.match(log, /CUP tournamentsJoin ok/);
    assert.match(log, /CUP tournamentsLeave ok/);
    for (const sensitive of [
      fixtureMe,
      fixtureName,
      "Fixture Cup",
      cupA,
      cupB,
      cupRoom,
      "fixture-match-id",
      noticeText,
      noticeVersion,
      "offline",
    ])
      assert.equal(log.includes(sensitive), false, `log keeps fixed labels only (${sensitive})`);
  },
);

test("a refusal shows as-is on one line and stays off the log", { timeout: 10_000 }, async (t) => {
  const app = new FakeApp(t, { refuseJoin: true });
  await app.start();
  await app.press("T", "tournamentsList");
  await app.until(() => app.of("tournamentsMine").length === 1);
  await sleep(40);
  await app.press("2", "tournamentsGet");
  await app.press("J", "tournamentsJoin");
  const rows = await app.snapshot();
  assert.equal(rows.at(-4), "Fixture: sign-up is closed");
  assert.equal(rows.at(-3), "J join  L leave  Y play  V I won  B back");
  await app.end();
  assert.match(app.log(), /CUP tournamentsJoin refused conflict/);
  assert.equal(app.log().includes("sign-up is closed"), false);
});

test("P and W keep their meaning", { timeout: 10_000 }, async (t) => {
  const app = new FakeApp(t);
  await app.start();
  const ask = await app.press("P", "mpTicket");
  assert.equal(ask.players, 2);
  assert.equal(ask.room, undefined);
  assert.equal(ask.queue, undefined);
  await app.press("W", "friendsLive");
  await app.end();
});

test("Windows artifact is PE when MinGW is here", (t) => {
  if (!existsSync(mingw)) {
    t.skip("no x86_64-w64-mingw32-gcc");
    return;
  }
  assert.equal(readFileSync(path.join(build, "watch_probe.exe")).subarray(0, 2).toString(), "MZ");
});
