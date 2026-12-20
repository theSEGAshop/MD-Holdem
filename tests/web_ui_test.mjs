// web_ui_test.mjs - the lobby page as a person sees it (jsdom): the host opens a table with the page's own form, a
// second person takes a seat with "Play in this browser", the live table appears and the player's buttons play.
// The dealer is MD-Link's real adapter code (tests/mdhe_bridge). Needs: npm i jsdom
//   node tests/web_ui_test.mjs <path to mdhe_bridge>
import fs from "fs";
import { spawn } from "child_process";
import { webcrypto } from "crypto";
import { createRequire } from "module";
import { makeBroker } from "./fake_broker.mjs";
const require = createRequire(process.env.JSDOM_FROM || import.meta.url);
const { JSDOM } = require("jsdom");

const bridgePath = process.argv[2] || "../MD-Link/tests/mdhe_bridge";
const html = fs.readFileSync(new URL("../site/index.html", import.meta.url), "utf8");
const match = (f, t) => { const a = f.split("/"), b = t.split("/"); for (let i = 0; i < a.length; i++) { if (a[i] === "#") return true; if (i >= b.length) return false; if (a[i] !== "+" && a[i] !== b[i]) return false; } return a.length === b.length; };
const { makeWS } = makeBroker(match);
const WS = makeWS({ value: false });
let fails = 0;
const check = (c, m) => { if (!c) { fails++; console.log("FAIL:", m); } else console.log("ok:", m); };
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const errors = [];

function page(name, storage) {
  const dom = new JSDOM(html, {
    url: "https://thesegashop.github.io/MD-Holdem/", runScripts: "dangerously", pretendToBeVisual: true,
    beforeParse(w) {
      Object.defineProperty(w, "crypto", { value: webcrypto });
      w.WebSocket = WS; w.TextEncoder = TextEncoder; w.TextDecoder = TextDecoder;
      w.confirm = () => true;
      for (const k in storage) w.localStorage.setItem(k, storage[k]);
      w.addEventListener("error", (e) => errors.push(name + ": " + e.message));
    }
  });
  dom.window.console.error = (...a) => errors.push(name + ": " + a.join(" "));
  return dom.window;
}

const hostAid = "a1b2c3d4", hostKey = Buffer.from(webcrypto.getRandomValues(new Uint8Array(16))).toString("hex");
// the host's adapter (C), reached through its own MQTT client
const p = spawn(bridgePath, [hostAid, hostKey]);
let room = "", last = "";
{
  const ctx = new JSDOM("", { runScripts: "outside-only" }).window;
  const coreSrc = html.match(/<script id="core">([\s\S]*?)<\/script>/)[1];
  const g = { TextEncoder, TextDecoder, crypto: webcrypto, btoa, atob, Date, Math, JSON, setTimeout, setInterval, clearTimeout, clearInterval, Uint8Array, Promise };
  const vm = await import("vm"); vm.runInNewContext(coreSrc + "\nthis.NPL = NPL;", g);
  const m = new g.NPL.Mqtt(WS);
  m.onconnect = () => { m.subscribe("neopoolmd/v1/adapter/" + hostAid + "/room"); m.subscribe("neopoolmd/v1/adapter/" + hostAid + "/table"); };
  m.onmessage = (t, pl) => {
    const h = Buffer.from(pl).toString("hex");
    if (t.endsWith("/room") && t.includes("/adapter/")) p.stdin.write("ctl " + h + "\n");
    else if (t.endsWith("/table")) p.stdin.write("tbl " + h + "\n");
    else if (room && t.startsWith("neopoolmd/v1/room/" + room + "/")) p.stdin.write("in " + t.split("/").pop() + " " + h + "\n");
  };
  m.connect("wss://fake", { clientId: "pico", keepalive: 30 });
  let buf = "";
  p.stdout.on("data", (d) => { buf += d; let i; while ((i = buf.indexOf("\n")) >= 0) { const l = buf.slice(0, i); buf = buf.slice(i + 1);
    if (l.startsWith("room ")) { room = l.slice(5); if (room) m.subscribe("neopoolmd/v1/room/" + room + "/+"); }
    else if (l.startsWith("out ") && room) m.publish("neopoolmd/v1/room/" + room + "/" + hostAid, Buffer.from(l.slice(4), "hex"), false);
    else if (l.startsWith("log ")) last = l; } });
  void ctx;
}

const H = page("host", { "npl.aid": hostAid, ["npl.akey." + hostAid]: hostKey, "mdhe.name": "ACE" });
const P = page("player", { "mdhe.name": "BO" });
await sleep(1500);
check(H.document.getElementById("aidText").textContent === hostAid, "the host page uses the adapter set up in the Neo-Pool page (same storage)");
check(/on the server/.test(H.document.getElementById("connText").textContent), "the host page is on the server");
check(/No open tables/.test(P.document.getElementById("tableList").textContent), "the player sees no tables yet");

// the host opens a table with the form
H.document.getElementById("oName").value = "UI NIGHT";
H.document.getElementById("oSeats").value = "4";
H.document.getElementById("oClock").value = "15";
H.document.getElementById("bOpen").click();
await sleep(1500);
check(/Your table: UI NIGHT/.test(H.document.getElementById("mine").textContent), "the host page shows its table");
check(/UI NIGHT/.test(P.document.getElementById("tableList").textContent), "the player's page lists the table");
const webBtn = P.document.querySelector("[data-web]");
check(!!webBtn, "the player can choose Play in this browser");
webBtn && webBtn.click();
await sleep(2500);
check(/You sit at UI NIGHT/.test(P.document.getElementById("mine").textContent), "the player's page shows its seat");
check(/BO/.test(H.document.getElementById("mine").textContent), "the host page lists the player");
await sleep(3000);
check(!P.document.getElementById("pLive").hidden, "the player sees the live table");
check(P.document.getElementById("lvStatus").textContent.length > 0, "the table's status line shows (" + P.document.getElementById("lvStatus").textContent + ")");
// the host's Mega Drive (the bridge's bot) deals within a few seconds; the player presses the buttons on its turn
let clicks = 0, sawCards = false;
for (let i = 0; i < 100; i++) {
  await sleep(300);
  const act = P.document.getElementById("lvAct");
  if (P.document.querySelectorAll("#lvMine .card").length === 2) sawCards = true;
  if (!act.hidden) { (clicks % 3 === 2 ? P.document.getElementById("aRaise") : P.document.getElementById("aCall")).click(); clicks++; }
}
console.log("dealer:", last);
check(sawCards, "the player saw its two cards");
check(clicks >= 1, "the player's buttons appeared on its turn and were pressed (" + clicks + ")");
check(P.document.querySelectorAll("#lvSeats .seat").length === 4, "the live table shows 4 seats");
check(/hand [1-9]/.test(P.document.getElementById("lvPot").textContent), "the pot line shows the hand (" + P.document.getElementById("lvPot").textContent + ")");
P.document.getElementById("bLeave").click();
await sleep(1500);
check(!/BO/.test(H.document.querySelector("#mine .plist").textContent), "leaving takes the player off the host's list");
H.document.getElementById("bClose").click();
await sleep(1000);
check(errors.length === 0, "no script errors" + (errors.length ? ": " + errors.slice(0, 3).join(" | ") : ""));
p.stdin.write("quit\n");
console.log(fails ? `web_ui_test: ${fails} FAILED` : "web_ui_test: all good");
process.exit(fails ? 1 : 0);
