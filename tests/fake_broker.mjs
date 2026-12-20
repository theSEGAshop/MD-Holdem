// fake_broker.mjs - a small MQTT 3.1.1 broker and WebSockets that reach it, for the page's tests
// (the same as the one inside tests/web_test.mjs). makeBroker(topicMatch) -> { broker, makeWS(down) }.
const dec = new TextDecoder();
export function makeBroker(topicMatch) {
  const NPL = { topicMatch };
  // ---- a small MQTT 3.1.1 broker: QoS 0, retain, last will, + and # ----
  class Broker {
    constructor() { this.clients = new Set(); this.retained = new Map(); this.log = []; }
    attach(ws) { const c = { ws, buf: new Uint8Array(0), subs: [], will: null, id: "" }; this.clients.add(c); return c; }
    detach(c, clean) {
      if (!this.clients.delete(c)) return;
      if (!clean && c.will) this.publish(c.will.topic, c.will.payload, c.will.retain);
    }
    feed(c, data) {
      const b = new Uint8Array(c.buf.length + data.length); b.set(c.buf); b.set(data, c.buf.length); c.buf = b;
      for (;;) {
        const x = c.buf; if (x.length < 2) return;
        let mul = 1, len = 0, i = 1, d;
        do { if (i >= x.length) return; d = x[i++]; len += (d & 127) * mul; mul *= 128; } while (d & 128);
        if (x.length < i + len) return;
        const type = x[0] >> 4, flags = x[0] & 15, body = x.slice(i, i + len);
        c.buf = x.slice(i + len);
        this.packet(c, type, flags, body);
      }
    }
    packet(c, type, flags, b) {
      const s = (at) => { const n = (b[at] << 8) | b[at + 1]; return [b.slice(at + 2, at + 2 + n), at + 2 + n]; };
      if (type === 1) {
        let at = 2 + 4 + 1; const f = b[at]; at += 3;
        let id; [id, at] = s(at); c.id = dec.decode(id);
        if (f & 4) { let t, p; [t, at] = s(at); [p, at] = s(at); c.will = { topic: dec.decode(t), payload: p, retain: !!(f & 0x20) }; }
        this.send(c, [0x20, 2, 0, 0]);
      } else if (type === 3) {
        let [t, at] = s(0); if ((flags >> 1) & 3) at += 2;
        this.publish(dec.decode(t), b.slice(at), !!(flags & 1));
      } else if (type === 8) {
        let at = 2;
        while (at < b.length) {
          let f; [f, at] = s(at); at++;
          const filter = dec.decode(f);
          if (!c.subs.includes(filter)) c.subs.push(filter);
          this.retained.forEach((p, topic) => { if (NPL.topicMatch(filter, topic)) this.deliver(c, topic, p, true); });
        }
        this.send(c, [0x90, 3, b[0], b[1], 0]);
      } else if (type === 10) {
        const [f] = s(2); const filter = dec.decode(f);
        c.subs = c.subs.filter((x) => x !== filter);
        this.send(c, [0xB0, 2, b[0], b[1]]);
      } else if (type === 12) this.send(c, [0xD0, 0]);
      else if (type === 14) { c.will = null; this.detach(c, true); c.ws.serverClose(); }
    }
    publish(topic, p, retain) {
      this.log.push({ topic, text: dec.decode(p), n: p.length, retain });
      if (retain) { if (p.length) this.retained.set(topic, p); else this.retained.delete(topic); }
      this.clients.forEach((c) => { if (c.subs.some((f) => NPL.topicMatch(f, topic))) this.deliver(c, topic, p, false); });
    }
    deliver(c, topic, p, retained) {
      const t = new TextEncoder().encode(topic), body = [t.length >> 8, t.length & 255, ...t, ...p];
      const len = []; let n = body.length; do { let d = n % 128; n = Math.floor(n / 128); len.push(n ? d | 128 : d); } while (n);
      this.send(c, [0x30 | (retained ? 1 : 0), ...len, ...body]);
    }
    send(c, bytes) {
      const u = new Uint8Array(bytes);
      // split some packets in two, as a real WebSocket stream may
      if (u.length > 6 && Math.random() < 0.3) { c.ws.toClient(u.slice(0, 3)); c.ws.toClient(u.slice(3)); }
      else c.ws.toClient(u);
    }
  }
  function makeWS(down) {
    return class FakeWS {
      constructor(url, proto) {
        this.url = url; this.proto = proto; this.readyState = 0;
        if (down.value) { setTimeout(() => { this.readyState = 3; this.onclose && this.onclose(); }, 1); return; }
        this.c = broker.attach(this);
        setTimeout(() => { this.readyState = 1; this.onopen && this.onopen(); }, 1);
      }
      send(d) { if (this.readyState !== 1) throw new Error("not open"); const u = new Uint8Array(d); setTimeout(() => broker.feed(this.c, u), 0); }
      toClient(u) { setTimeout(() => { if (this.readyState === 1) this.onmessage({ data: u.buffer.slice(u.byteOffset, u.byteOffset + u.length) }); }, 0); }
      serverClose() { if (this.readyState === 3) return; this.readyState = 3; setTimeout(() => this.onclose && this.onclose(), 0); }
      close() { if (this.readyState === 3) return; broker.detach(this.c, false); this.serverClose(); }
      kill() { broker.detach(this.c, false); this.serverClose(); }   // the tab crashed: no DISCONNECT
    };
  }

  const broker = new Broker();
  return { broker, makeWS };
}
