"use strict";
const fs = require("fs"), vm = require("vm");
const WIN = 1, chunk = Buffer.alloc(1 << 16);
let inbuf = Buffer.alloc(0), G = null, ctx = null;
const objs = [null], ids = new Map(), remote = new Map(), pid = new WeakMap(), tid = new WeakMap();
function readMsg() {
  for (;;) {
    const i = inbuf.indexOf(10);
    if (i >= 0) { const line = inbuf.toString("utf8", 0, i); inbuf = inbuf.subarray(i + 1); return JSON.parse(line); }
    let n;
    try { n = fs.readSync(0, chunk, 0, chunk.length, null); } catch (e) { if (e.code === "EAGAIN") continue; process.exit(0); }
    if (!n) process.exit(0);
    inbuf = inbuf.length ? Buffer.concat([inbuf, chunk.subarray(0, n)]) : Buffer.from(chunk.subarray(0, n));
  }
}
function send(m) { const b = Buffer.from(JSON.stringify(m) + "\n"); for (let o = 0; o < b.length;) o += fs.writeSync(1, b, o); }
function isErr(v) { return v !== null && typeof v === "object" && Object.prototype.toString.call(v) === "[object Error]"; }
function enc(v) {
  switch (typeof v) {
    case "undefined": case "symbol": return { u: 1 };
    case "string": case "boolean": return v;
    case "number": return Number.isFinite(v) && !Object.is(v, -0) ? v : { d: Object.is(v, -0) ? "-0" : String(v) };
    case "bigint": return { d: String(Number(v)) };
  }
  if (v === null) return null;
  if (v === G) return { r: WIN };
  const r = pid.get(v); if (r !== undefined) return { r };
  let id = ids.get(v); if (id === undefined) { id = objs.length; objs.push(v); ids.set(v, id); }
  return { h: id, f: typeof v === "function" ? 1 : 0 };
}
function encErr(e) { return isErr(e) ? { E: String(e.name), m: String(e.message), s: String(e.stack || "") } : enc(e); }
function dec(x) {
  if (x === null || typeof x !== "object") return x;
  if (x.u) return undefined;
  if (x.d !== undefined) return Number(x.d);
  if (x.r !== undefined) return objs[x.r];
  if (x.h !== undefined) return x.h === WIN ? G : proxyFor(x.h, x.f);
  if (x.E !== undefined) { const C = typeof G[x.E] === "function" && /Error$/.test(x.E) ? G[x.E] : G.Error; const e = new C(x.m); if (C === G.Error && x.E !== "Error") e.name = x.E; return e; }
  return undefined;
}
function rpc(m) {
  send(m);
  for (;;) {
    const x = readMsg();
    if (x.t === "r") { if (x.e !== undefined) throw dec(x.e); return x.v; }
    serve(x);
  }
}
function serve(x) { let rep; try { rep = { t: "r", v: handle(x) }; } catch (e) { rep = { t: "r", e: encErr(e) }; } send(rep); }
function iter() { const self = this; let i = 0; return { next() { return i < self.length ? { value: self[i++], done: false } : { value: undefined, done: true }; }, [Symbol.iterator]() { return this; } }; }
const H = {
  get(t, k) {
    if (typeof k === "symbol") return k === Symbol.iterator && typeof dec(rpc({ t: "get", h: tid.get(t), k: "length" })) === "number" ? iter : undefined;
    return dec(rpc({ t: "get", h: tid.get(t), k }));
  },
  set(t, k, v) { if (typeof k === "string") rpc({ t: "set", h: tid.get(t), k, v: enc(v) }); return true; },
  has(t, k) { return typeof k === "string" && rpc({ t: "has", h: tid.get(t), k }); },
  deleteProperty(t, k) { if (typeof k === "string") rpc({ t: "del", h: tid.get(t), k }); return true; },
  defineProperty(t, k, d) { if (typeof k === "string" && "value" in d) rpc({ t: "set", h: tid.get(t), k, v: enc(d.value) }); return true; },
  ownKeys(t) {
    const ks = rpc({ t: "keys", h: tid.get(t) });
    for (const k of Reflect.ownKeys(t)) { const d = Reflect.getOwnPropertyDescriptor(t, k); if (!d.configurable && !ks.includes(k)) ks.push(k); }
    return ks;
  },
  getOwnPropertyDescriptor(t, k) {
    const own = Reflect.getOwnPropertyDescriptor(t, k); if (own && !own.configurable) return own;
    if (typeof k !== "string") return undefined;
    const d = rpc({ t: "desc", h: tid.get(t), k });
    return d ? { value: dec(d.v), writable: true, enumerable: !!d.e, configurable: true } : undefined;
  },
  getPrototypeOf(t) { const p = dec(rpc({ t: "proto", h: tid.get(t) })); return p !== null && (typeof p === "object" || typeof p === "function") ? p : null; },
  apply(t, s, a) { return dec(rpc({ t: "call", h: tid.get(t), s: enc(s), a: a.map(enc) })); },
  construct(t, a) { return dec(rpc({ t: "new", h: tid.get(t), a: a.map(enc) })); },
};
function proxyFor(id, f) {
  let p = remote.get(id); if (p) return p;
  const target = f ? function () {} : {};
  tid.set(target, id); p = new Proxy(target, H); remote.set(id, p); pid.set(p, id); return p;
}
function handle(x) {
  const o = x.h !== undefined ? objs[x.h] : undefined;
  switch (x.t) {
    case "get": return enc(o[x.k]);
    case "set": o[x.k] = dec(x.v); return null;
    case "has": return x.k in o;
    case "del": delete o[x.k]; return null;
    case "keys": return Reflect.ownKeys(o).filter(k => typeof k === "string");
    case "desc": { const d = Reflect.getOwnPropertyDescriptor(o, x.k); return d ? { v: enc("value" in d ? d.value : o[x.k]), e: d.enumerable } : null; }
    case "call": return enc(Reflect.apply(o, dec(x.s), x.a.map(dec)));
    case "new": return enc(Reflect.construct(o, x.a.map(dec)));
    case "proto": return enc(Object.getPrototypeOf(o));
    case "eval": vm.runInContext(x.src, ctx, { filename: x.n }); return null;
    case "gname": return G && Object.prototype.hasOwnProperty.call(G, x.k) ? { v: enc(G[x.k]) } : null;
    case "init":
      ctx = vm.createContext({});
      G = vm.runInContext("delete globalThis.console; globalThis", ctx);
      Object.setPrototypeOf(G, proxyFor(WIN, 0));
      return null;
  }
  throw new Error("node bridge: unknown request " + x.t);
}
function report(e) { process.stderr.write("[node] " + (e && e.stack || e) + "\n"); }
process.on("unhandledRejection", report);
process.on("uncaughtException", report);
(async () => {
  for (;;) {
    const x = readMsg(); let rep;
    try { rep = { t: "r", v: handle(x) }; } catch (e) { rep = { t: "r", e: encErr(e) }; }
    await new Promise(r => setImmediate(r));
    send(rep);
  }
})();
