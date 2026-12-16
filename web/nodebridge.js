(function (g, N) {
"use strict";
var objs = [null], ids = new Map(), remote = new Map(), pid = new WeakMap(), tid = new WeakMap();
function enc(v) {
  var t = typeof v;
  if (t === "undefined" || t === "symbol") return { u: 1 };
  if (t === "string" || t === "boolean") return v;
  if (t === "number") return isFinite(v) && !(v === 0 && 1 / v < 0) ? v : { d: v === 0 ? "-0" : String(v) };
  if (v === null) return null;
  var r = pid.get(v); if (r !== undefined) return { r: r };
  var id = ids.get(v); if (id === undefined) { id = objs.length; objs.push(v); ids.set(v, id); }
  return { h: id, f: t === "function" ? 1 : 0 };
}
function encErr(e) { return e instanceof Error && !(typeof DOMException === "function" && e instanceof DOMException) ? { E: String(e.name), m: String(e.message) } : enc(e); }
function dec(x) {
  if (x === null || typeof x !== "object") return x;
  if (x.u) return undefined;
  if (x.d !== undefined) return Number(x.d);
  if (x.r !== undefined) return objs[x.r];
  if (x.h !== undefined) return proxyFor(x.h, x.f);
  if (x.E !== undefined) { var C = typeof g[x.E] === "function" && /Error$/.test(x.E) ? g[x.E] : Error; var e = new C(x.m); if (C === Error && x.E !== "Error") e.name = x.E; return e; }
  return undefined;
}
function rpc(m) {
  N.send(JSON.stringify(m));
  for (;;) {
    var line = N.recv(); if (line === undefined) throw new Error("node bridge: node exited");
    var x = JSON.parse(line);
    if (x.t === "r") { if (x.e !== undefined) throw dec(x.e); return x.v; }
    serve(x);
  }
}
function serve(x) { var rep; try { rep = { t: "r", v: handle(x) }; } catch (e) { rep = { t: "r", e: encErr(e) }; } N.send(JSON.stringify(rep)); }
var H = {
  get: function (t, k) { return typeof k === "string" ? dec(rpc({ t: "get", h: tid.get(t), k: k })) : undefined; },
  set: function (t, k, v) { if (typeof k === "string") rpc({ t: "set", h: tid.get(t), k: k, v: enc(v) }); return true; },
  has: function (t, k) { return typeof k === "string" && rpc({ t: "has", h: tid.get(t), k: k }); },
  deleteProperty: function (t, k) { if (typeof k === "string") rpc({ t: "del", h: tid.get(t), k: k }); return true; },
  ownKeys: function (t) {
    var ks = rpc({ t: "keys", h: tid.get(t) }), own = Object.getOwnPropertyNames(t);
    for (var i = 0; i < own.length; i++) { var d = Object.getOwnPropertyDescriptor(t, own[i]); if (!d.configurable && ks.indexOf(own[i]) < 0) ks.push(own[i]); }
    return ks;
  },
  getOwnPropertyDescriptor: function (t, k) {
    var own = Object.getOwnPropertyDescriptor(t, k); if (own && !own.configurable) return own;
    if (typeof k !== "string") return undefined;
    var d = rpc({ t: "desc", h: tid.get(t), k: k });
    return d ? { value: dec(d.v), writable: true, enumerable: !!d.e, configurable: true } : undefined;
  },
  getPrototypeOf: function (t) { var p = dec(rpc({ t: "proto", h: tid.get(t) })); return p !== null && (typeof p === "object" || typeof p === "function") ? p : null; },
  apply: function (t, s, a) { return dec(rpc({ t: "call", h: tid.get(t), s: enc(s), a: Array.prototype.map.call(a, enc) })); },
  construct: function (t, a) { return dec(rpc({ t: "new", h: tid.get(t), a: Array.prototype.map.call(a, enc) })); }
};
function proxyFor(id, f) {
  var p = remote.get(id); if (p) return p;
  var target = f ? function () {} : {};
  tid.set(target, id); p = new Proxy(target, H); remote.set(id, p); pid.set(p, id); return p;
}
function handle(x) {
  var o = objs[x.h];
  switch (x.t) {
    case "get": return enc(o[x.k]);
    case "set": o[x.k] = dec(x.v); return null;
    case "has": return x.k in o;
    case "del": delete o[x.k]; return null;
    case "keys": return Object.getOwnPropertyNames(o);
    case "desc": var d = Object.getOwnPropertyDescriptor(o, x.k); return d ? { v: enc("value" in d ? d.value : o[x.k]), e: !!d.enumerable } : null;
    case "call": return enc(Function.prototype.apply.call(o, dec(x.s), x.a.map(dec)));
    case "new": return enc(Reflect.construct(o, x.a.map(dec)));
    case "proto": return enc(Object.getPrototypeOf(o));
  }
  throw new Error("node bridge: unknown request " + x.t);
}
enc(g);
rpc({ t: "init" });
N.hook("*noderun*", function (src, name) { rpc({ t: "eval", src: src, n: name }); });
N.hook("*nodename*", function (k) { var v = rpc({ t: "gname", k: k }); return v === null ? [] : [dec(v.v)]; });
})(window, __native);
