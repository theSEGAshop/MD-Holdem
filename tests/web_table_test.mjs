// web_table_test.mjs - the lobby page (site/index.html) with real adapters: a host page opens a table, one player sits
// down with a Mega Drive and one plays in the browser. The two adapters are MD-Link's own C (mdhe.c, through
// tests/mdhe_bridge from MD-Link), each with a pretend Mega Drive, all on a pretend message server (fake_broker.mjs).
// Checks: the sealed table messages open on the adapters; everyone sits down; the dealer deals; the browser seat gets
// its own cards and its moves count; the Mega Drive seat is at the table.
//   node tests/web_table_test.mjs <path to mdhe_bridge>        (about 45 seconds)
import fs from "fs";
import vm from "vm";
import { spawn } from "child_process";
import { webcrypto } from "crypto";
import { makeBroker } from "./fake_broker.mjs";

const bridgePath = process.argv[2] || "../MD-Link/tests/mdhe_bridge";
const html = fs.readFileSync(new URL("../site/index.html", import.meta.url), "utf8");
const core = html.match(/<script id="core">([\s\S]*?)<\/script>/)[1];
const ctx = { TextEncoder, TextDecoder, crypto: webcrypto, Date, Math, JSON, setTimeout, clearTimeout, setInterval, clearInterval, console, Uint8Array, Promise, btoa, atob };
vm.runInNewContext(core + "\nthis.NPL = NPL;", ctx);
const NPL = ctx.NPL, HE = NPL.HE;
const { broker, makeWS } = makeBroker(NPL.Sec ? (f, t) => { const a = f.split("/"), b = t.split("/"); for (let i = 0; i < a.length; i++) { if (a[i] === "#") return true; if (i >= b.length) return false; if (a[i] !== "+" && a[i] !== b[i]) return false; } return a.length === b.length; } : null);
const WS = makeWS({ value: false });
let fails = 0;
const check = (c, m) => { if (!c) { fails++; console.log("FAIL:", m); } else console.log("ok:", m); };
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const until = async (fn, ms = 8000) => { const t0 = Date.now(); while (!fn() && Date.now() - t0 < ms) await sleep(100); return fn(); };
const hex = (u) => Buffer.from(u).toString("hex");
const mem = () => { const m = new Map(); return { get: (k) => (m.has(k) ? m.get(k) : null), set: (k, v) => m.set(k, v) }; };

// ---- the adapters (C), each reached through an MQTT client of its own ----
function adapter(aid, akey) {
  const p = spawn(bridgePath, [aid, hex(akey)]);
  const a = { aid, p, room: "", logs: [], last: "" };
  const m = new NPL.Mqtt(WS);
  m.onconnect = () => { m.subscribe("neopoolmd/v1/adapter/" + aid + "/room"); m.subscribe("neopoolmd/v1/adapter/" + aid + "/table"); };
  m.onmessage = (topic, pl) => {
    if (topic.endsWith("/room") && topic.includes("/adapter/")) p.stdin.write("ctl " + hex(pl) + "\n");
    else if (topic.endsWith("/table")) p.stdin.write("tbl " + hex(pl) + "\n");
    else if (a.room && topic.startsWith("neopoolmd/v1/room/" + a.room + "/")) p.stdin.write("in " + topic.split("/").pop() + " " + hex(pl) + "\n");
  };
  m.connect("wss://fake", { clientId: "pico-" + aid, keepalive: 30 });
  let buf = "";
  p.stdout.on("data", (d) => {
    buf += d; let i;
    while ((i = buf.indexOf("\n")) >= 0) {
      const line = buf.slice(0, i); buf = buf.slice(i + 1);
      if (line.startsWith("room ")) { if (a.room) m.unsubscribe("neopoolmd/v1/room/" + a.room + "/+"); a.room = line.slice(5); if (a.room) m.subscribe("neopoolmd/v1/room/" + a.room + "/+"); }
      else if (line.startsWith("out ") && a.room) m.publish("neopoolmd/v1/room/" + a.room + "/" + aid, Buffer.from(line.slice(4), "hex"), false);
      else if (line.startsWith("log ")) { a.logs.push(line); a.last = line; }
    }
  });
  return a;
}

const k1 = await NPL.Keys.make(), k2 = await NPL.Keys.make(), k3 = await NPL.Keys.make();
const hostKey = NPL.randBytes(16), mdKey = NPL.randBytes(16);
const dealer = adapter("a1b2c3d4", hostKey), mdSeat = adapter("5e6f7a8b", mdKey);
const mk = (o) => new HE.Lobby(Object.assign({ WebSocket: WS, url: "wss://fake", store: mem(), onchange() {}, onevent() {} }, o));
const host = mk({ uid: "hosthosthost", name: "ace", aid: "a1b2c3d4", akey: hostKey, ident: k1 });
const md = mk({ uid: "mdmdmdmdmdmd", name: "liz", aid: "5e6f7a8b", akey: mdKey, ident: k2 });
const web = mk({ uid: "webwebwebweb", name: "Bo!", aid: "", akey: null, ident: k3, vaid: "9c0d1e2f" });
const events = [];
web.onevent = (k, d) => events.push(["web", k, d]); md.onevent = (k, d) => events.push(["md", k, d]); host.onevent = (k, d) => events.push(["host", k, d]);
host.start(); md.start(); web.start();
await sleep(300);

// ---- the cross-checks first: the page's seals and tags against the adapter's formats ----
{
  const key = NPL.randBytes(16), pt = HE.dealerPlain({ name: "X", seats: 4, chips: 1000, sb: 10, bb: 20, clock: 30, every: 0, cpu: 1, host: "ACE", mySeat: 0, players: [] });
  const s = HE.tblSeal(key, "a1b2c3d4", 5, NPL.randBytes(8), pt), o = HE.tblOpen(key, "a1b2c3d4", s);
  check(o && hex(o.pt) === hex(pt) && pt.length === 2 + 12 + 17, "table control seals and opens (dealer plaintext " + pt.length + " bytes)");
  const sk = NPL.randBytes(16), w = HE.wrapRoomKey(sk, "HABCDEFGHJK", new Uint8Array(32).fill(7));
  check(HE.unwrapRoomKey(sk, "HABCDEFGHJK", w.box, w.tag)?.every((b) => b === 7), "room key wraps and unwraps");
  check(HE.unwrapRoomKey(sk, "HABCDEFGHJX", w.box, w.tag) === null, "a wrapped room key for another room is refused");
}

host.openTable({ name: "TEST NIGHT", seats: 6, chips: 1000, sb: 10, bb: 20, clock: 15, every: 10, cpu: true });
await until(() => dealer.room === host.host.room && md.tables.has("hosthosthost") && web.tables.has("hosthosthost"));
check(dealer.logs.some((l) => l.includes("table control: taken")), "the dealer's adapter opened its sealed table settings");
check(dealer.room === host.host.room, "the dealer's adapter is in the table's room (" + dealer.room + ")");
check(md.tables.has("hosthosthost") && web.tables.has("hosthosthost"), "both players see the table in the list");

md.join("hosthosthost", false);
await until(() => md.seat);
web.join("hosthosthost", true);
await until(() => web.seat && Object.keys(host.host.players).length === 2 && mdSeat.room === host.host.room);
check(Object.keys(host.host.players).length === 2, "the host has two players seated (" + Object.keys(host.host.players).length + ")");
check(md.seat && md.seat.seat === 1 && web.seat && web.seat.seat === 2 && web.seat.web, "the players know their seats");
check(md.seat && md.seat.code === host.host.players["mdmdmdmdmdmd"].code, "the host and the player see the same check code");
check(mdSeat.logs.some((l) => l.includes("table control: taken")), "the Mega Drive seat's adapter opened its seat");
check(mdSeat.room === host.host.room, "the Mega Drive seat's adapter is in the table's room");
check(md.seat && md.seat.rk === host.host.rk, "the player's page unwrapped the table's room key");

// the browser seat plays: CALL whenever it's its turn
let webActs = 0, webCards = new Map(), shown = [];
const bot = setInterval(() => {
  const T = web.live.T;
  if (web.live.cards) webCards.set(web.live.cards.hand, web.live.cards);
  if (T && T.showdown) T.seats.forEach((s, i) => { if (s.cards) shown.push([T.hand, i, s.cards]); });
  if (T && T.state === HE.TS_PLAYING && !T.over && T.current === 2 && !(web.act && web.act.turn === T.turn)) { web.webAct(HE.ACT_CALL, 0); webActs++; }
}, 300);
await sleep(30000);
clearInterval(bot);

const T = host.live.T, R = host.live.I;
console.log("dealer:", dealer.last); console.log("md seat:", mdSeat.last);
check(T && T.state === HE.TS_PLAYING, "the table is playing (the host's Mega Drive pressed START)");
const acts = +((dealer.last.match(/actions (\d+)/) || [])[1] || 0);
check(T && T.hand >= 1 && acts >= 8, "hands are being played (hand " + (T && T.hand) + ", " + acts + " moves)");
check(R && (R.list[1].flags & HE.R_HUMAN) && R.list[1].name === "LIZ" && (R.list[2].flags & HE.R_HUMAN) && R.list[2].name === "BO!", "the roster has LIZ and BO! in seats 2 and 3");
check(R && (R.list[3].flags & HE.R_CPU), "a CPU fills an empty seat");
check(webCards.size >= 1, "the browser seat got its own cards (" + webCards.size + " hands)");
check(webActs >= 1, "the browser seat acted (" + webActs + " times)");
check(/status 3/.test(mdSeat.last), "the Mega Drive seat's adapter is live at the table");
const bad = shown.filter(([h, s, c]) => s === 2 && webCards.has(h) && (webCards.get(h).c0 !== c[0] || webCards.get(h).c1 !== c[1]));
check(bad.length === 0, "cards shown at a showdown match the browser seat's (" + shown.filter((x) => x[1] === 2).length + " checked)");
check(!dealer.logs.some((l) => / bad [1-9]/.test(l)), "no message failed its seat-key check");

// leaving: the browser seat leaves, the host's page drops it
web.leaveSeat();
await until(() => !host.host.players["webwebwebweb"]);
check(!host.host.players["webwebwebweb"], "the host's page took the browser seat away when it left");
host.closeTable();
await until(() => md.seat === null && /role 0/.test(mdSeat.last));
check(md.seat === null && events.some((e) => e[0] === "md" && e[1] === "closed"), "closing the table frees the Mega Drive player");
check(mdSeat.logs.some((l) => l.includes("table control: taken")) && /role 0/.test(mdSeat.last), "the Mega Drive seat's adapter left the table");

dealer.p.stdin.write("quit\n"); mdSeat.p.stdin.write("quit\n");
host.stop(); md.stop(); web.stop();
console.log(fails ? `web_table_test: ${fails} FAILED` : "web_table_test: all good");
process.exit(fails ? 1 : 0);
