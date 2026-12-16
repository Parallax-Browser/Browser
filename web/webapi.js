(function (g, N) {
"use strict";
var d = g.document;
function def(o, m) { for (var k in m) if (!(k in o)) Object.defineProperty(o, k, { value: m[k], writable: true, configurable: true }); }
function accessor(o, k, get, set) { if (!(k in o)) Object.defineProperty(o, k, { get: get, set: set, configurable: true }); }
function global(m) { def(g, m); }
function protoOf(name) { return g[name] && g[name].prototype; }
var later = function (f) { setTimeout(f, 0); };

var shadowModes = new WeakMap(), shadowRoots = new WeakSet();
class ShadowRoot {}
function prepareRoot(root, host, o) {
  if (shadowRoots.has(root)) return root;
  shadowRoots.add(root);
  var parent = Object.getPrototypeOf(root);
  if (Object.getPrototypeOf(ShadowRoot.prototype) !== parent) Object.setPrototypeOf(ShadowRoot.prototype, parent);
  Object.setPrototypeOf(root, ShadowRoot.prototype);
  var adopted = [], els = [];
  Object.defineProperties(root, {
    host: { value: host, configurable: true }, mode: { get: () => shadowModes.get(host) || "open", configurable: true },
    delegatesFocus: { value: !!(o && o.delegatesFocus) }, slotAssignment: { value: "named" },
    adoptedStyleSheets: { get: () => adopted, set: v => {
      els.forEach(e => { if (e.parentNode) e.parentNode.removeChild(e); }); adopted.forEach(s => { s._adopters = (s._adopters || []).filter(e => els.indexOf(e) < 0); });
      adopted = Array.prototype.slice.call(v || []); els = adopted.map(s => { var e = d.createElement("style"); e.textContent = s._source ? s._source() : ""; root.appendChild(e); if (s._adopters) s._adopters.push(e); return e; });
    }, configurable: true },
    styleSheets: { get: () => Array.prototype.map.call(root.querySelectorAll("style"), e => e.sheet), configurable: true },
    activeElement: { get: () => { var a = d.activeElement; return a && a.getRootNode() === root ? a : null; }, configurable: true }
  });
  return root;
}
g.ShadowRoot = ShadowRoot;

def(Promise, {
  withResolvers: function () { var r = {}; r.promise = new this(function (a, b) { r.resolve = a; r.reject = b; }); return r; },
  try: function (f, ...a) { return new this(function (res) { res(f(...a)); }); }
});
def(Array, { fromAsync: async function (src, f, self) { var out = [], i = 0; for await (var v of src) { out.push(f ? await f.call(self, v, i) : v); i++; } return out; } });
function setRec(o) { if (o === null || typeof o !== "object" || typeof o.has !== "function" || typeof o.keys !== "function") throw new TypeError("not a set-like object"); return o; }
function* setKeys(o) { var it = o.keys(); for (var r = it.next(); !r.done; r = it.next()) yield r.value; }
def(Set.prototype, {
  union(o) { setRec(o); var r = new Set(this); for (var v of setKeys(o)) r.add(v); return r; },
  intersection(o) { setRec(o); var r = new Set(); for (var v of this) if (o.has(v)) r.add(v); return r; },
  difference(o) { setRec(o); var r = new Set(); for (var v of this) if (!o.has(v)) r.add(v); return r; },
  symmetricDifference(o) { setRec(o); var r = new Set(this); for (var v of setKeys(o)) if (this.has(v)) r.delete(v); else r.add(v); return r; },
  isSubsetOf(o) { setRec(o); for (var v of this) if (!o.has(v)) return false; return true; },
  isSupersetOf(o) { setRec(o); for (var v of setKeys(o)) if (!this.has(v)) return false; return true; },
  isDisjointFrom(o) { setRec(o); for (var v of this) if (o.has(v)) return false; return true; }
});
function upsert(m, k, f) { if (m.has(k)) return m.get(k); var v = f(k); m.set(k, v); return v; }
[Map, WeakMap].forEach(function (M) { def(M.prototype, { getOrInsert(k, v) { return upsert(this, k, () => v); }, getOrInsertComputed(k, f) { return upsert(this, k, f); } }); });
def(Math, { sumPrecise: function (it) { var s = 0, c = 0; for (var v of it) { var t = s + v; c += Math.abs(s) >= Math.abs(v) ? (s - t) + v : (v - t) + s; s = t; } return s + c; }, f16round: function (x) { if (!isFinite(x) || x === 0) return +x; var e = Math.max(Math.floor(Math.log2(Math.abs(x))), -14), q = Math.pow(2, e - 10), r = x / q, n = Math.round(r); if (Math.abs(r % 1) === 0.5 && n % 2) n -= 1; var y = n * q; return Math.abs(y) > 65504 ? (x < 0 ? -Infinity : Infinity) : y; } });
def(String.prototype, {
  isWellFormed() { return !/\p{Surrogate}/u.test(String(this)); },
  toWellFormed() { return String(this).replace(/\p{Surrogate}/gu, "\uFFFD"); }
});
def(RegExp, { escape: function (s) { return String(s).replace(/[\\^$.*+?()[\]{}|\/]/g, "\\$&").replace(/[-,=<>#&!%:;@~'`"\s]/g, c => "\\x" + c.charCodeAt(0).toString(16).padStart(2, "0")); } });
def(Error, { isError: function (e) { return e instanceof Error; }, captureStackTrace: function (o) { if (o && !("stack" in o)) Object.defineProperty(o, "stack", { value: String(o.name || "Error") + (o.message ? ": " + o.message : ""), writable: true, configurable: true }); } });
(function () {
  var IP = Object.getPrototypeOf(Object.getPrototypeOf([][Symbol.iterator]()));
  if (!IP || g.Iterator) return;
  function Iterator() {}
  Iterator.prototype = IP;
  function helper(src, step) { var h = Object.create(IP), done = false; h.next = function () { if (done) return { done: true, value: undefined }; var r = step(); if (r.done) done = true; return r; }; h.return = function () { done = true; if (src.return) src.return(); return { done: true, value: undefined }; }; return h; }
  Iterator.from = function (o) { var it = typeof o[Symbol.iterator] === "function" ? o[Symbol.iterator]() : o; if (it instanceof Iterator) return it; return helper(it, () => it.next()); };
  def(IP, {
    map(f) { var s = this, i = 0; return helper(s, () => { var r = s.next(); return r.done ? r : { done: false, value: f(r.value, i++) }; }); },
    filter(f) { var s = this, i = 0; return helper(s, () => { for (;;) { var r = s.next(); if (r.done || f(r.value, i++)) return r; } }); },
    take(n) { var s = this, c = 0; return helper(s, () => { if (c++ >= n) { if (s.return) s.return(); return { done: true, value: undefined }; } return s.next(); }); },
    drop(n) { var s = this, c = 0; return helper(s, () => { while (c < n) { c++; var x = s.next(); if (x.done) return x; } return s.next(); }); },
    flatMap(f) { var s = this, i = 0, inner = null; return helper(s, () => { for (;;) { if (inner) { var x = inner.next(); if (!x.done) return x; inner = null; } var r = s.next(); if (r.done) return r; var v = f(r.value, i++); inner = Iterator.from(v); } }); },
    reduce(f, init) { var r, i = 0, acc = init; if (arguments.length < 2) { r = this.next(); if (r.done) throw new TypeError("reduce of empty iterator"); acc = r.value; i = 1; } while (!(r = this.next()).done) acc = f(acc, r.value, i++); return acc; },
    toArray() { var a = [], r; while (!(r = this.next()).done) a.push(r.value); return a; },
    forEach(f) { var r, i = 0; while (!(r = this.next()).done) f(r.value, i++); },
    some(f) { var r, i = 0; while (!(r = this.next()).done) if (f(r.value, i++)) { if (this.return) this.return(); return true; } return false; },
    every(f) { var r, i = 0; while (!(r = this.next()).done) if (!f(r.value, i++)) { if (this.return) this.return(); return false; } return true; },
    find(f) { var r, i = 0; while (!(r = this.next()).done) if (f(r.value, i++)) { if (this.return) this.return(); return r.value; } }
  });
  global({ Iterator: Iterator });
})();
if (g.Document) def(g.Document.prototype, {
  startViewTransition(f) { var u = typeof f === "function" ? f : f && f.update, p = Promise.resolve().then(() => u && u()); return { updateCallbackDone: p, ready: p, finished: p, skipTransition() {}, types: new Set() }; }
});

var listenerMap = new WeakMap();
var winNative = { addEventListener: g.addEventListener, removeEventListener: g.removeEventListener, dispatchEvent: g.dispatchEvent };
var nodeProto = protoOf("Node"), nodeNative = nodeProto ? { addEventListener: nodeProto.addEventListener, removeEventListener: nodeProto.removeEventListener, dispatchEvent: nodeProto.dispatchEvent } : winNative;
function nativeFor(o) { return o === g || o === undefined || o === null ? winNative : typeof o.nodeType === "number" ? nodeNative : null; }
class EventTarget {
  addEventListener(t, f, o) { var n = nativeFor(this); if (n) return n.addEventListener.call(this || g, t, f, o); if (!f) return; var m = listenerMap.get(this); if (!m) listenerMap.set(this, m = {}); var l = m[t] || (m[t] = []); if (o && o.signal && o.signal.aborted) return; if (!l.some(e => e.f === f)) l.push({ f: f, once: !!(o && o.once) }); if (o && o.signal) o.signal.addEventListener("abort", () => this.removeEventListener(t, f)); }
  removeEventListener(t, f) { var n = nativeFor(this); if (n) return n.removeEventListener.call(this || g, t, f); var m = listenerMap.get(this); if (m && m[t]) m[t] = m[t].filter(e => e.f !== f); }
  dispatchEvent(ev) {
    var n = nativeFor(this); if (n) return n.dispatchEvent.call(this || g, ev);
    var m = listenerMap.get(this), l = m && m[ev.type] ? m[ev.type].slice() : [];
    try { ev.target = this; ev.currentTarget = this; } catch (e) {}
    var h = this["on" + ev.type]; if (typeof h === "function") l.unshift({ f: h });
    for (var i = 0; i < l.length; i++) { if (l[i].once) this.removeEventListener(ev.type, l[i].f); try { if (typeof l[i].f === "function") l[i].f.call(this, ev); else l[i].f.handleEvent(ev); } catch (e) { console.error(e); } }
    return !ev.defaultPrevented;
  }
}
global({ EventTarget: EventTarget });
if (nodeProto && Object.getPrototypeOf(nodeProto) === Object.prototype) Object.setPrototypeOf(nodeProto, EventTarget.prototype);
if (!("Window" in g)) {
  var Window = function () { throw new TypeError("Illegal constructor"); };
  Object.setPrototypeOf(Window.prototype, EventTarget.prototype);
  Object.defineProperty(Window, Symbol.hasInstance, { value: function (v) { return v === g; } });
  global({ Window: Window });
  Object.setPrototypeOf(g, Window.prototype);
}
function eventClass(name, Parent, defaults) {
  if (name in g) return g[name];
  var C = ({ [name]: class extends Parent { constructor(type, init) { super(type, init); if (init) for (var k in defaults) if (k in init) define(this, k, init[k]); } } })[name];
  for (var k in defaults) Object.defineProperty(C.prototype, k, { value: defaults[k], writable: true, configurable: true });
  var o = {}; o[name] = C; global(o); return C;
}
function define(o, k, v) { Object.defineProperty(o, k, { value: v, writable: true, configurable: true, enumerable: true }); }
var mods = { ctrlKey: false, shiftKey: false, altKey: false, metaKey: false };
function getModifierState(k) { return !!(k === "Control" ? this.ctrlKey : k === "Shift" ? this.shiftKey : k === "Alt" ? this.altKey : k === "Meta" ? this.metaKey : false); }
var UIEvent = eventClass("UIEvent", g.Event, { view: g, detail: 0, which: 0 });
var MouseEvent = eventClass("MouseEvent", UIEvent, Object.assign({ screenX: 0, screenY: 0, clientX: 0, clientY: 0, button: 0, buttons: 0, relatedTarget: null, movementX: 0, movementY: 0 }, mods));
function derived(name, get) { accessor(MouseEvent.prototype, name, get, function (v) { define(this, name, v); }); }
derived("x", function () { return this.clientX; }); derived("y", function () { return this.clientY; });
derived("pageX", function () { return this.clientX + (g.pageXOffset || 0); }); derived("pageY", function () { return this.clientY + (g.pageYOffset || 0); });
function offset(e, v, side) { var t = e.target; return v - (t && t.getBoundingClientRect ? t.getBoundingClientRect()[side] : 0); }
derived("offsetX", function () { return offset(this, this.clientX, "left"); }); derived("offsetY", function () { return offset(this, this.clientY, "top"); });
def(MouseEvent.prototype, { getModifierState: getModifierState });
var PointerEvent = eventClass("PointerEvent", MouseEvent, { pointerId: 1, width: 1, height: 1, pressure: 0, tangentialPressure: 0, tiltX: 0, tiltY: 0, twist: 0, pointerType: "mouse", isPrimary: true });
def(PointerEvent.prototype, { getCoalescedEvents: function () { return []; }, getPredictedEvents: function () { return []; } });
var WheelEvent = eventClass("WheelEvent", MouseEvent, { deltaX: 0, deltaY: 0, deltaZ: 0, deltaMode: 0 });
["DOM_DELTA_PIXEL", "DOM_DELTA_LINE", "DOM_DELTA_PAGE"].forEach(function (n, i) { def(WheelEvent, { [n]: i }); def(WheelEvent.prototype, { [n]: i }); });
var KeyboardEvent = eventClass("KeyboardEvent", UIEvent, Object.assign({ key: "", code: "", location: 0, repeat: false, isComposing: false, keyCode: 0, charCode: 0 }, mods));
def(KeyboardEvent.prototype, { getModifierState: getModifierState });
["DOM_KEY_LOCATION_STANDARD", "DOM_KEY_LOCATION_LEFT", "DOM_KEY_LOCATION_RIGHT", "DOM_KEY_LOCATION_NUMPAD"].forEach(function (n, i) { def(KeyboardEvent, { [n]: i }); def(KeyboardEvent.prototype, { [n]: i }); });
var FocusEvent = eventClass("FocusEvent", UIEvent, { relatedTarget: null });
var InputEvent = eventClass("InputEvent", UIEvent, { data: null, inputType: "", isComposing: false, dataTransfer: null });
var TouchEvent = eventClass("TouchEvent", UIEvent, Object.assign({ touches: [], targetTouches: [], changedTouches: [] }, mods));
var CompositionEvent = eventClass("CompositionEvent", UIEvent, { data: "" });
var PromiseRejectionEvent = eventClass("PromiseRejectionEvent", g.Event, { promise: null, reason: undefined });
eventClass("ErrorEvent", g.Event, { message: "", filename: "", lineno: 0, colno: 0, error: null });
eventClass("ProgressEvent", g.Event, { lengthComputable: false, loaded: 0, total: 0 });
eventClass("PopStateEvent", g.Event, { state: null });
eventClass("HashChangeEvent", g.Event, { oldURL: "", newURL: "" });
eventClass("MessageEvent", g.Event, { data: null, origin: "", lastEventId: "", source: null, ports: [] });
eventClass("TransitionEvent", g.Event, { propertyName: "", elapsedTime: 0, pseudoElement: "" });
eventClass("AnimationEvent", g.Event, { animationName: "", elapsedTime: 0, pseudoElement: "" });
eventClass("PageTransitionEvent", g.Event, { persisted: false });
eventClass("SubmitEvent", g.Event, { submitter: null });
eventClass("CloseEvent", g.Event, { code: 0, reason: "", wasClean: false });
eventClass("StorageEvent", g.Event, { key: null, oldValue: null, newValue: null, url: "", storageArea: null });
eventClass("ClipboardEvent", g.Event, { clipboardData: null });
(function () {
  var map = {};
  function use(C, types) { types.split(" ").forEach(function (t) { map[t] = C.prototype; }); }
  use(MouseEvent, "mousedown mouseup mousemove mouseover mouseout mouseenter mouseleave dblclick mouseevent");
  use(PointerEvent, "click contextmenu auxclick pointerdown pointerup pointermove pointerover pointerout pointerenter pointerleave pointercancel");
  use(WheelEvent, "wheel"); use(KeyboardEvent, "keydown keyup keypress keyboardevent keyboard"); use(FocusEvent, "focus blur focusin focusout"); use(InputEvent, "input beforeinput");
  use(TouchEvent, "touchstart touchend touchmove touchcancel"); use(UIEvent, "uievent");
  N.eventProtos(map);
})();

(function () {
  var TA = Object.getPrototypeOf(Uint8Array.prototype);
  function hidden(o, m) { for (var k in m) if (!(k in o)) Object.defineProperty(o, k, { value: m[k], writable: true, configurable: true }); }
  hidden(TA, {
    toSorted: function (cmp) { return this.slice().sort(cmp); },
    toReversed: function () { return this.slice().reverse(); },
    with: function (i, v) { var n = this.length, k = Math.trunc(Number(i)) || 0; if (k < 0) k += n; if (k < 0 || k >= n) throw new RangeError("Invalid typed array index"); var c = this.slice(); c[k] = v; return c; }
  });
  var HEX = "0123456789abcdef";
  function bin(u) { var s = ""; for (var i = 0; i < u.length; i += 4096) s += String.fromCharCode.apply(null, u.subarray(i, i + 4096)); return s; }
  hidden(Uint8Array.prototype, {
    toBase64: function (o) { var s = g.btoa(bin(this)); if (o && o.alphabet === "base64url") s = s.replace(/\+/g, "-").replace(/\//g, "_"); if (o && o.omitPadding) s = s.replace(/=+$/, ""); return s; },
    toHex: function () { var s = ""; for (var i = 0; i < this.length; i++) s += HEX[this[i] >> 4] + HEX[this[i] & 15]; return s; }
  });
  hidden(Uint8Array, {
    fromBase64: function (s, o) { if (typeof s !== "string") throw new TypeError("Uint8Array.fromBase64 needs a string"); if (o && o.alphabet === "base64url") s = s.replace(/-/g, "+").replace(/_/g, "/"); var b; try { b = g.atob(s); } catch (e) { throw new SyntaxError("Invalid base64"); } var u = new Uint8Array(b.length); for (var i = 0; i < b.length; i++) u[i] = b.charCodeAt(i); return u; },
    fromHex: function (s) { if (typeof s !== "string") throw new TypeError("Uint8Array.fromHex needs a string"); if (s.length % 2 || /[^0-9a-f]/i.test(s)) throw new SyntaxError("Invalid hex"); var u = new Uint8Array(s.length / 2); for (var i = 0; i < u.length; i++) u[i] = parseInt(s.substr(2 * i, 2), 16); return u; }
  });
  function transfer(len) { var n = len === undefined ? this.byteLength : Number(len), out = new ArrayBuffer(n); new Uint8Array(out).set(new Uint8Array(this, 0, Math.min(n, this.byteLength))); return out; }
  hidden(ArrayBuffer.prototype, { transfer: transfer, transferToFixedLength: transfer });
  ["dispose", "asyncDispose"].forEach(function (n) { if (!Symbol[n]) Object.defineProperty(Symbol, n, { value: Symbol("Symbol." + n) }); });
})();

var observers = [], records = [];
function contains(a, b) { while (b) { if (b === a) return true; b = b.parentNode || (b.nodeType === 11 && shadowRoots.has(b) ? b.host : null); } return false; }
function topOf(n) { var r = N.root(n); if (r === undefined) { r = n; while (r.parentNode) r = r.parentNode; } return r; }
class MutationObserver {
  constructor(cb) { this._cb = cb; this._t = []; this._q = []; }
  observe(target, options) {
    var o = options || {}, pl = N.pending(); if (pl) distribute(pl, false, pl.seen, false);
    this._t = this._t.filter(e => e.target !== target);
    this._t.push({ target: target, childList: !!o.childList, attributes: !!(o.attributes || o.attributeFilter), characterData: !!o.characterData, subtree: !!o.subtree, filter: o.attributeFilter });
    if (observers.indexOf(this) < 0) observers.push(this);
    N.observe(true);
  }
  disconnect() { var pl = N.pending(); if (pl) distribute(pl, false, pl.seen, false); this._t = []; this._q = []; var i = observers.indexOf(this); if (i >= 0) observers.splice(i, 1); }
  takeRecords() { var l = N.pending(); if (l) distribute(l, false, l.seen, false); var q = this._q; this._q = []; return q; }
}
var registry = new Map(), upgraded = new WeakMap(), ceWaiters = {}, ceConnected = new WeakSet(), ceSeen = new WeakMap();
function distribute(list, reactionsOnly, seen, notify) {
  var i, j, k;
  if (registry.size) for (i = (seen || 0) * 4; i < list.length; i += 4) reaction(list[i], list[i + 1], list[i + 2], list[i + 3]);
  if (reactionsOnly) return;
  for (j = 0; j < observers.length; j++) {
    var ob = observers[j];
    for (i = 0; i < list.length; i += 4) {
      var type = list[i], target = list[i + 1], node = list[i + 2], attr = list[i + 3];
      for (k = 0; k < ob._t.length; k++) {
        var t = ob._t[k];
        if (t.target !== target && !(t.subtree && contains(t.target, target))) continue;
        if (type <= 2 && !t.childList) continue;
        if (type === 3 && (!t.attributes || (t.filter && t.filter.indexOf(attr) < 0))) continue;
        if (type === 4 && !t.characterData) continue;
        ob._q.push({ type: type <= 2 ? "childList" : type === 3 ? "attributes" : "characterData", target: target, addedNodes: type === 1 ? [node] : [], removedNodes: type === 2 ? [node] : [], attributeName: type === 3 ? attr : null, oldValue: null, previousSibling: null, nextSibling: null });
        break;
      }
    }
  }
  if (!notify) return;
  for (j = 0; j < observers.length; j++) { var o = observers[j]; if (o._q.length) { var q = o._q; o._q = []; try { o._cb.call(o, q, o); } catch (e) { console.error(e); } } }
}
N.deliver(function (list, reactionsOnly, seen) { distribute(list, reactionsOnly, seen, true); });
function rect(el) { return el.getBoundingClientRect ? el.getBoundingClientRect() : { x: 0, y: 0, width: 0, height: 0, top: 0, left: 0, right: 0, bottom: 0 }; }
var geo = [];
function geoWatch(o) { if (geo.indexOf(o) < 0) geo.push(o); N.observe(3); }
function geoDrop(o) { var i = geo.indexOf(o); if (i >= 0) geo.splice(i, 1); }
N.geometry(function () {
  geo.slice().forEach(function (o) { try { o._check(); } catch (e) { console.error(e); } });
});
function domRect(l, t, r, b) { return { x: l, y: t, left: l, top: t, right: r, bottom: b, width: r - l, height: b - t }; }
function margins(s, w) {
  var m = String(s).trim().split(/\s+/).map(function (x) { var n = parseFloat(x) || 0; return x.slice(-1) === "%" ? n * w / 100 : n; });
  return [m[0] || 0, m.length > 1 ? m[1] : m[0] || 0, m.length > 2 ? m[2] : m[0] || 0, m.length > 3 ? m[3] : m.length > 1 ? m[1] : m[0] || 0];
}
class IntersectionObserver {
  constructor(cb, o) {
    if (typeof cb !== "function") throw new TypeError("IntersectionObserver needs a callback");
    this._cb = cb; this._els = []; this._q = []; this.root = (o && o.root) || null; this.rootMargin = (o && o.rootMargin) || "0px";
    this.thresholds = [].concat((o && o.threshold) || 0).map(Number).sort(function (a, b) { return a - b; });
  }
  observe(el) { if (this._els.some(e => e.el === el)) return; this._els.push({ el: el, state: -2 }); geoWatch(this); }
  unobserve(el) { this._els = this._els.filter(e => e.el !== el); if (!this._els.length) geoDrop(this); }
  disconnect() { this._els = []; this._q = []; geoDrop(this); }
  takeRecords() { var q = this._q; this._q = []; return q; }
  _check() {
    var root = this.root && this.root.nodeType === 1 ? this.root : null;
    var rr = root ? root.getBoundingClientRect() : domRect(0, 0, g.innerWidth, g.innerHeight), m = margins(this.rootMargin, rr.width || rr.right - rr.left);
    var area = domRect(rr.left - m[3], rr.top - m[0], rr.right + m[1], rr.bottom + m[2]);
    for (var i = 0; i < this._els.length; i++) {
      var e = this._els[i], r = rect(e.el), shown = !!(r.width || r.height || r.left || r.top);
      var l = Math.max(r.left, area.left), t = Math.max(r.top, area.top), x = Math.min(r.right, area.right), y = Math.min(r.bottom, area.bottom);
      var hit = shown && e.el.isConnected !== false && x >= l && y >= t && (!root || root.contains(e.el));
      var size = r.width * r.height, ratio = !hit ? 0 : size ? Math.min(1, (x - l) * (y - t) / size) : 1;
      var state = -1; if (hit) { state = 0; while (state < this.thresholds.length && this.thresholds[state] <= ratio) state++; }
      if (state === e.state) continue;
      e.state = state;
      this._q.push({ target: e.el, isIntersecting: hit, intersectionRatio: ratio, boundingClientRect: r, intersectionRect: hit ? domRect(l, t, x, y) : domRect(0, 0, 0, 0), rootBounds: area, time: performance.now() });
    }
    if (this._q.length) this._cb.call(this, this.takeRecords(), this);
  }
}
class ResizeObserver {
  constructor(cb) { if (typeof cb !== "function") throw new TypeError("ResizeObserver needs a callback"); this._cb = cb; this._els = []; }
  observe(el) { if (this._els.some(e => e.el === el)) return; this._els.push({ el: el, w: 0, h: 0 }); geoWatch(this); }
  unobserve(el) { this._els = this._els.filter(e => e.el !== el); if (!this._els.length) geoDrop(this); }
  disconnect() { this._els = []; geoDrop(this); }
  _check() {
    var out = [];
    for (var i = 0; i < this._els.length; i++) {
      var e = this._els[i], r = rect(e.el), w = r.width, h = r.height;
      if (w === e.w && h === e.h) continue;
      e.w = w; e.h = h;
      var cs = getComputedStyle(e.el), px = function (n) { return parseFloat(cs.getPropertyValue(n)) || 0; };
      var pl = px("padding-left"), pt = px("padding-top"), bw = px("border-left-width") + px("border-right-width"), bh = px("border-top-width") + px("border-bottom-width");
      var cw = Math.max(0, w - pl - px("padding-right") - bw), ch = Math.max(0, h - pt - px("padding-bottom") - bh);
      var box = [{ inlineSize: w, blockSize: h }];
      out.push({ target: e.el, contentRect: domRect(pl, pt, pl + cw, pt + ch), borderBoxSize: box, contentBoxSize: [{ inlineSize: cw, blockSize: ch }] });
    }
    if (out.length) this._cb.call(this, out, this);
  }
}
class PerformanceObserver { constructor() {} observe() {} disconnect() {} takeRecords() { return []; } }
PerformanceObserver.supportedEntryTypes = [];
global({ MutationObserver: MutationObserver, WebKitMutationObserver: MutationObserver, IntersectionObserver: IntersectionObserver, ResizeObserver: ResizeObserver, PerformanceObserver: PerformanceObserver });

var building = [];
var NativeHTMLElement = g.HTMLElement;
function HTMLElement() {
  if (building.length) return building.pop();
  for (var e of registry) if (e[1].ctor === new.target) { var el = d.createElement(e[0]); Object.setPrototypeOf(el, new.target.prototype); upgraded.set(el, e[1]); return el; }
  throw new TypeError("Illegal constructor");
}
HTMLElement.prototype = NativeHTMLElement.prototype;
Object.defineProperty(HTMLElement.prototype, "constructor", { value: HTMLElement, writable: true, configurable: true });
g.HTMLElement = HTMLElement;
function upgrade(el) {
  var name = el.localName || (el.tagName || "").toLowerCase(), def_ = registry.get(el.getAttribute && el.getAttribute("is") || name);
  if (!def_ || upgraded.has(el) || el.ownerDocument !== d || N.inert(el)) return;
  upgraded.set(el, def_);
  try {
    Object.setPrototypeOf(el, def_.ctor.prototype); building.push(el); Reflect.construct(def_.ctor, []);
    var obs = def_.observed, p = def_.ctor.prototype;
    if (obs && p.attributeChangedCallback) for (var a of obs) if (el.hasAttribute(a)) ceAttribute(el, a);
    ceConnect(el);
  } catch (e) { building.length = 0; console.error(e); }
}
function ceConnect(el) { if (el.isConnected && !ceConnected.has(el)) { ceConnected.add(el); if (el.connectedCallback) el.connectedCallback(); } }
function ceAttribute(el, name) {
  var seen = ceSeen.get(el); if (!seen) ceSeen.set(el, seen = Object.create(null));
  var old = name in seen ? seen[name] : null, now = el.getAttribute(name);
  seen[name] = now; el.attributeChangedCallback(name, old, now, null);
}
function walkElements(root, f) { if (root.nodeType === 1) { f(root); var sr = N.shadowOf(root); if (sr) walkElements(sr, f); } if (!root.querySelectorAll) return; var l = root.querySelectorAll("*"); for (var i = 0; i < l.length; i++) { f(l[i]); var s = N.shadowOf(l[i]); if (s) walkElements(s, f); } }
function reaction(type, target, node, attr) {
  if (type === 1 && node.nodeType === 1 && node.isConnected) walkElements(node, el => { if (!upgraded.has(el)) upgrade(el); else ceConnect(el); });
  else if (type === 2 && node.nodeType === 1) walkElements(node, el => { if (ceConnected.has(el) && (!el.isConnected || target.isConnected)) { ceConnected.delete(el); if (el.disconnectedCallback) el.disconnectedCallback(); } });
  else if (type === 3) { var u = upgraded.get(target); if (u && u.observed && u.observed.indexOf(attr) >= 0 && target.attributeChangedCallback) ceAttribute(target, attr); }
}
var ceReserved = ["annotation-xml", "color-profile", "font-face", "font-face-src", "font-face-uri", "font-face-format", "font-face-name", "missing-glyph"];
function validCEName(n) {
  if (!n || n.indexOf("-") < 0 || ceReserved.indexOf(n) >= 0) return false;
  return /^[a-z](?:[^\0\t\n\f\r \/>A-Z]*)$/u.test(n);
}
var customElements = {
  define(name, ctor, opts) {
    name = String(name);
    if (typeof ctor !== "function") throw new TypeError("The constructor is not a function");
    if (!validCEName(name)) throw new DOMException("'" + name + "' is not a valid custom element name", "SyntaxError");
    if (registry.has(name)) throw new DOMException("'" + name + "' has already been defined", "NotSupportedError");
    registry.set(name, { ctor: ctor, observed: ctor.observedAttributes, ext: opts && opts.extends });
    N.observe(2);
    var ext = opts && opts.extends, hit = el => ext ? el.localName === ext && el.getAttribute("is") === name : el.localName === name;
    var l = d.getElementsByTagName("*"); for (var i = 0; i < l.length; i++) if (hit(l[i])) upgrade(l[i]);
    walkElements(d.documentElement, el => { if (!el.isConnected) return; var r = el.getRootNode(); if (r !== d && hit(el)) upgrade(el); });
    if (ceWaiters[name]) { ceWaiters[name](ctor); delete ceWaiters[name]; }
  },
  get(name) { var e = registry.get(name); return e && e.ctor; },
  getName(c) { for (var e of registry) if (e[1].ctor === c) return e[0]; return null; },
  upgrade(root) { walkElements(root, upgrade); },
  whenDefined(name) { name = String(name); if (!validCEName(name)) return Promise.reject(new DOMException("'" + name + "' is not a valid custom element name", "SyntaxError")); var e = registry.get(name); return e ? Promise.resolve(e.ctor) : new Promise(r => { ceWaiters[name] = r; }); }
};
global({ customElements: customElements });
function upgradeCopy(n) { if (registry.size && n && (n.nodeType === 1 || n.nodeType === 11) && !N.inert(n)) walkElements(n, el => { if (!upgraded.has(el)) upgrade(el); }); return n; }
var nativeImport = d.importNode, nativeClone = protoOf("Node") && protoOf("Node").cloneNode;
if (nativeImport) Object.defineProperty(d, "importNode", { value: function (n, deep) { var r = nativeImport.apply(this, arguments); return this === d ? upgradeCopy(r) : r; }, writable: true, configurable: true });
if (nativeClone) Object.defineProperty(protoOf("Node"), "cloneNode", { value: function (deep) { var r = nativeClone.apply(this, arguments); return N.inert(this) ? r : upgradeCopy(r); }, writable: true, configurable: true });
var nativeCreate = d.createElement;
if (nativeCreate) Object.defineProperty(d, "createElement", { value: function (n, o) { var el = nativeCreate.call(this, n); if (o && o.is) el.setAttribute("is", o.is); if (registry.size) upgrade(el); return el; }, writable: true, configurable: true });

var EP = protoOf("Element"), NP = protoOf("Node"), HP = HTMLElement.prototype, DP = protoOf("Document");
var LP = d.childNodes && Object.getPrototypeOf(d.childNodes);
if (LP && LP !== Object.prototype) {
  if (!LP[Symbol.iterator]) Object.defineProperty(LP, Symbol.iterator, { value: Array.prototype.values, writable: true, configurable: true });
  ["forEach", "entries", "keys", "values"].forEach(function (k) { if (!Object.prototype.hasOwnProperty.call(LP, k)) Object.defineProperty(LP, k, { value: Array.prototype[k], writable: true, configurable: true }); });
}
function toNode(x) { return typeof x === "object" && x && x.nodeType ? x : d.createTextNode(String(x)); }
if (EP) {
  def(EP, {
    replaceChildren: function () { while (this.firstChild) this.removeChild(this.firstChild); for (var i = 0; i < arguments.length; i++) this.appendChild(toNode(arguments[i])); },
    getAttributeNames: function () { return N.attrNames(this); },
    getClientRects: function () { var r = rect(this); return r.width || r.height ? [r] : []; },
    attachShadow: function (o) {
      if (N.shadowOf(this) && this.__declarative !== false && shadowModes.has(this)) throw new DOMException("Shadow root already attached", "NotSupportedError");
      var declared = !!N.shadowOf(this), root = N.attachShadow(this);
      if (!root) throw new DOMException("attachShadow", "NotSupportedError");
      if (declared) while (root.firstChild) root.removeChild(root.firstChild);
      shadowModes.set(this, o && o.mode === "closed" ? "closed" : "open");
      return prepareRoot(root, this, o);
    },
    animate: function () { var a = new EventTarget(); a.cancel = a.pause = a.play = a.reverse = function () {}; a.finished = Promise.resolve(a); a.ready = a.finished; a.finish = function () { if (a.onfinish) a.onfinish(); }; later(a.finish); return a; },
    getAnimations: function () { return []; },
    setPointerCapture: function () {}, releasePointerCapture: function () {}, hasPointerCapture: function () { return false; },
    requestFullscreen: function () { return Promise.resolve(); },
    scroll: function (x, y) { if (typeof x === "object") { if (x.top !== undefined) this.scrollTop = x.top; if (x.left !== undefined) this.scrollLeft = x.left; } else { this.scrollLeft = x; this.scrollTop = y; } },
    scrollTo: function (x, y) { this.scroll(x, y); }, scrollBy: function (x, y) { if (typeof x === "object") { y = x.top || 0; x = x.left || 0; } this.scrollLeft += x || 0; this.scrollTop += y || 0; }
  });
  accessor(NP, "isConnected", function () { for (var n = this; ;) { n = topOf(n); if (n === d) return true; if (n.nodeType === 11 && shadowRoots.has(n)) { n = n.host; continue; } return false; } });
  accessor(EP, "shadowRoot", function () { var r = N.shadowOf(this); return r && shadowModes.get(this) !== "closed" ? prepareRoot(r, this) : null; });
  accessor(EP, "assignedSlot", function () { var h = this.parentNode, r = h && h.nodeType === 1 && N.shadowOf(h); if (!r) return null; var name = this.getAttribute && this.getAttribute("slot") || ""; return Array.prototype.find.call(r.querySelectorAll("slot"), s => (s.getAttribute("name") || "") === name) || null; });
  var slotAssigned = function (sl) {
    var root = sl.getRootNode(); if (!root || root.nodeType !== 11 || !shadowRoots.has(root)) return [];
    var host = root.host, name = sl.getAttribute("name") || "";
    if (Array.prototype.find.call(root.querySelectorAll("slot"), x => (x.getAttribute("name") || "") === name) !== sl) return [];
    return Array.prototype.filter.call(host.childNodes, n => n.nodeType === 1 ? (n.getAttribute("slot") || "") === name : n.nodeType === 3 && name === "");
  };
  var slotFlat = function (sl, out) {
    var a = slotAssigned(sl); if (!a.length) a = Array.prototype.slice.call(sl.childNodes);
    a.forEach(n => { if (n.nodeType === 1 && n.localName === "slot" && shadowRoots.has(n.getRootNode())) slotFlat(n, out); else out.push(n); });
    return out;
  };
  def(EP, {
    assignedNodes: function (o) { return this.localName !== "slot" ? [] : o && o.flatten ? slotFlat(this, []) : slotAssigned(this); },
    assignedElements: function (o) { return this.assignedNodes(o).filter(n => n.nodeType === 1); }
  });
}
if (NP) def(NP, { getRootNode: function (o) { var n = this; for (;;) { n = topOf(n); if (o && o.composed && n.nodeType === 11 && shadowRoots.has(n)) { n = n.host; continue; } return n; } }, isEqualNode: function (o) { return !!o && (this.outerHTML === undefined ? this.textContent === o.textContent : this.outerHTML === o.outerHTML); }, isSameNode: function (o) { return o === this; },
  compareDocumentPosition: function (o) { if (o === this) return 0; if (contains(this, o)) return 20; if (contains(o, this)) return 10; var a = [], n; for (n = this; n; n = n.parentNode) a.unshift(n); var b = []; for (n = o; n; n = n.parentNode) b.unshift(n); var i = 0; while (a[i] === b[i]) i++; if (!a[i - 1]) return 1; for (n = a[i]; n; n = n.nextSibling) if (n === b[i]) return 4; return 2; } });

var excNames = ["IndexSizeError", "DOMStringSizeError", "HierarchyRequestError", "WrongDocumentError", "InvalidCharacterError", "NoDataAllowedError", "NoModificationAllowedError", "NotFoundError", "NotSupportedError", "InUseAttributeError", "InvalidStateError", "SyntaxError", "InvalidModificationError", "NamespaceError", "InvalidAccessError", "ValidationError", "TypeMismatchError", "SecurityError", "NetworkError", "AbortError", "URLMismatchError", "QuotaExceededError", "TimeoutError", "InvalidNodeTypeError", "DataCloneError"];
var excConsts = ["INDEX_SIZE_ERR", "DOMSTRING_SIZE_ERR", "HIERARCHY_REQUEST_ERR", "WRONG_DOCUMENT_ERR", "INVALID_CHARACTER_ERR", "NO_DATA_ALLOWED_ERR", "NO_MODIFICATION_ALLOWED_ERR", "NOT_FOUND_ERR", "NOT_SUPPORTED_ERR", "INUSE_ATTRIBUTE_ERR", "INVALID_STATE_ERR", "SYNTAX_ERR", "INVALID_MODIFICATION_ERR", "NAMESPACE_ERR", "INVALID_ACCESS_ERR", "VALIDATION_ERR", "TYPE_MISMATCH_ERR", "SECURITY_ERR", "NETWORK_ERR", "ABORT_ERR", "URL_MISMATCH_ERR", "QUOTA_EXCEEDED_ERR", "TIMEOUT_ERR", "INVALID_NODE_TYPE_ERR", "DATA_CLONE_ERR"];
class AggregateError extends Error {
  constructor(errors, message, options) { super(message, options); Object.defineProperty(this, "errors", { value: Array.from(errors), writable: true, configurable: true }); }
}
Object.defineProperty(AggregateError.prototype, "name", { value: "AggregateError", writable: true, configurable: true });
global({ AggregateError: AggregateError });
class DOMException extends Error {
  constructor(m, n) { var k = excConsts.indexOf(m); if (n === undefined && k >= 0) n = excNames[k]; super(m); this.name = n || "Error"; this.code = excNames.indexOf(this.name) + 1; }
}
excConsts.forEach(function (c, i) { var p = { value: i + 1, enumerable: true }; Object.defineProperty(DOMException, c, p); Object.defineProperty(DOMException.prototype, c, p); });
function domErr(n) { return new DOMException(excConsts[excNames.indexOf(n)] || n, n); }
global({ DOMException: DOMException });

var NodeFilter = { FILTER_ACCEPT: 1, FILTER_REJECT: 2, FILTER_SKIP: 3, SHOW_ALL: 0xFFFFFFFF, SHOW_ELEMENT: 1, SHOW_ATTRIBUTE: 2, SHOW_TEXT: 4, SHOW_CDATA_SECTION: 8, SHOW_ENTITY_REFERENCE: 16, SHOW_ENTITY: 32, SHOW_PROCESSING_INSTRUCTION: 64, SHOW_COMMENT: 128, SHOW_DOCUMENT: 256, SHOW_DOCUMENT_TYPE: 512, SHOW_DOCUMENT_FRAGMENT: 1024, SHOW_NOTATION: 2048 };
function parentOf(n) { return n.parentNode; }
function indexOf(n) { var i = 0; while ((n = n.previousSibling)) i++; return i; }
function lengthOf(n) { var t = n.nodeType; if (t === 3 || t === 8) return n.data.length; var c = 0; for (var k = n.firstChild; k; k = k.nextSibling) c++; return c; }
function childAt(n, i) { var k = n.firstChild; while (k && i--) k = k.nextSibling; return k || null; }
function rootOf(n) { while (n.parentNode) n = n.parentNode; return n; }
function following(n, root) { if (n.firstChild) return n.firstChild; while (n && n !== root) { if (n.nextSibling) return n.nextSibling; n = n.parentNode; } return null; }
function preceding(n, root) { if (n === root) return null; var p = n.previousSibling; if (p) { while (p.lastChild) p = p.lastChild; return p; } return n.parentNode; }
var live = [];
function keepLive(x) { live.push(x); if (live.length > 256) live.shift(); }

class Traversal {
  _filter(n) {
    if (!((this.whatToShow >>> (n.nodeType - 1)) & 1)) return 3;
    var f = this.filter; if (!f) return 1;
    if (this._busy) throw domErr("InvalidStateError");
    this._busy = true; try { return Number(typeof f === "function" ? f(n) : f.acceptNode(n)) | 0; } finally { this._busy = false; }
  }
}
class TreeWalker extends Traversal {
  constructor(root, show, filter) { super(); this.root = root; this.currentNode = root; this.whatToShow = show === undefined ? 0xFFFFFFFF : show >>> 0; this.filter = filter || null; }
  parentNode() { var n = this.currentNode; while (n && n !== this.root) { n = n.parentNode; if (n && this._filter(n) === 1) return this.currentNode = n; } return null; }
  _child(first) {
    var n = first ? this.currentNode.firstChild : this.currentNode.lastChild;
    while (n) {
      var r = this._filter(n);
      if (r === 1) return this.currentNode = n;
      if (r === 3) { var c = first ? n.firstChild : n.lastChild; if (c) { n = c; continue; } }
      while (n) { var s = first ? n.nextSibling : n.previousSibling; if (s) { n = s; break; } var p = n.parentNode; if (!p || p === this.root || p === this.currentNode) return null; n = p; }
    }
    return null;
  }
  firstChild() { return this._child(true); }
  lastChild() { return this._child(false); }
  _sibling(next) {
    var n = this.currentNode; if (n === this.root) return null;
    for (;;) {
      var s = next ? n.nextSibling : n.previousSibling;
      while (s) { n = s; var r = this._filter(n); if (r === 1) return this.currentNode = n; s = next ? n.firstChild : n.lastChild; if (r === 2 || !s) s = next ? n.nextSibling : n.previousSibling; }
      n = n.parentNode; if (!n || n === this.root || this._filter(n) === 1) return null;
    }
  }
  nextSibling() { return this._sibling(true); }
  previousSibling() { return this._sibling(false); }
  previousNode() {
    var n = this.currentNode;
    while (n !== this.root) {
      var s = n.previousSibling;
      while (s) { n = s; var r = this._filter(n); while (r !== 2 && n.lastChild) { n = n.lastChild; r = this._filter(n); } if (r === 1) return this.currentNode = n; s = n.previousSibling; }
      if (n === this.root || !n.parentNode) return null;
      n = n.parentNode; if (this._filter(n) === 1) return this.currentNode = n;
    }
    return null;
  }
  nextNode() {
    var n = this.currentNode, r = 1;
    for (;;) {
      while (r !== 2 && n.firstChild) { n = n.firstChild; r = this._filter(n); if (r === 1) return this.currentNode = n; }
      var t = n, sib = null; while (t && t !== this.root) { sib = t.nextSibling; if (sib) break; t = t.parentNode; }
      if (!sib) return null;
      n = sib; r = this._filter(n); if (r === 1) return this.currentNode = n;
    }
  }
}
class NodeIterator extends Traversal {
  constructor(root, show, filter) { super(); this.root = root; this.whatToShow = show === undefined ? 0xFFFFFFFF : show >>> 0; this.filter = filter || null; this.referenceNode = root; this.pointerBeforeReferenceNode = true; keepLive(this); }
  _step(next) {
    var n = this.referenceNode, before = this.pointerBeforeReferenceNode;
    for (;;) {
      if (next) { if (!before) { n = following(n, this.root); if (!n) return null; } before = false; }
      else { if (before) { n = preceding(n, this.root); if (!n) return null; } before = true; }
      this._cand = n; this._candBefore = before;
      var r = this._filter(n);
      if (r === 1) { this.referenceNode = this._cand; this.pointerBeforeReferenceNode = this._candBefore; this._cand = null; return n; }
      n = this._cand; before = this._candBefore;
    }
  }
  nextNode() { return this._step(true); }
  previousNode() { return this._step(false); }
  detach() {}
  _adjust(node, ref, before) {
    if (node === this.root || !contains(node, ref)) return [ref, before];
    if (before) { var nx = following(node, this.root); while (nx && contains(node, nx)) nx = following(nx, this.root); if (nx) return [nx, true]; before = false; }
    var p = node.previousSibling; if (p) { while (p.lastChild) p = p.lastChild; } else p = node.parentNode;
    return [p, before];
  }
  _removing(node) {
    var a = this._adjust(node, this.referenceNode, this.pointerBeforeReferenceNode); this.referenceNode = a[0]; this.pointerBeforeReferenceNode = a[1];
    if (this._cand) { a = this._adjust(node, this._cand, this._candBefore); this._cand = a[0]; this._candBefore = a[1]; }
  }
  _inserted() {}
}

function cmpPoints(an, ao, bn, bo) {
  if (an === bn) return ao < bo ? -1 : ao > bo ? 1 : 0;
  var pa = [], pb = [], n; for (n = an; n; n = n.parentNode) pa.unshift(n); for (n = bn; n; n = n.parentNode) pb.unshift(n);
  var i = 0; while (i < pa.length && i < pb.length && pa[i] === pb[i]) i++;
  if (i === pa.length) return ao <= indexOf(pb[i]) ? -1 : 1;
  if (i === pb.length) return indexOf(pa[i]) < bo ? -1 : 1;
  return indexOf(pa[i]) < indexOf(pb[i]) ? -1 : 1;
}
class Range {
  constructor(doc) { doc = doc || d; this._doc = doc; this.startContainer = this.endContainer = doc; this.startOffset = this.endOffset = 0; keepLive(this); }
  get collapsed() { return this.startContainer === this.endContainer && this.startOffset === this.endOffset; }
  get commonAncestorContainer() { var n = this.startContainer; while (n && !contains(n, this.endContainer)) n = n.parentNode; return n; }
  _check(n, o) { if (!n) throw new TypeError("Range: node expected"); if (n.nodeType === 10) throw domErr("InvalidNodeTypeError"); if (o < 0 || o > lengthOf(n)) throw domErr("IndexSizeError"); }
  setStart(n, o) { o = o >>> 0; this._check(n, o); if (rootOf(n) !== rootOf(this.endContainer) || cmpPoints(n, o, this.endContainer, this.endOffset) > 0) { this.endContainer = n; this.endOffset = o; } this.startContainer = n; this.startOffset = o; }
  setEnd(n, o) { o = o >>> 0; this._check(n, o); if (rootOf(n) !== rootOf(this.startContainer) || cmpPoints(n, o, this.startContainer, this.startOffset) < 0) { this.startContainer = n; this.startOffset = o; } this.endContainer = n; this.endOffset = o; }
  _par(n) { var p = n.parentNode; if (!p) throw domErr("InvalidNodeTypeError"); return p; }
  setStartBefore(n) { this.setStart(this._par(n), indexOf(n)); }
  setStartAfter(n) { this.setStart(this._par(n), indexOf(n) + 1); }
  setEndBefore(n) { this.setEnd(this._par(n), indexOf(n)); }
  setEndAfter(n) { this.setEnd(this._par(n), indexOf(n) + 1); }
  collapse(toStart) { if (toStart) { this.endContainer = this.startContainer; this.endOffset = this.startOffset; } else { this.startContainer = this.endContainer; this.startOffset = this.endOffset; } }
  selectNode(n) { var p = this._par(n), i = indexOf(n); this.startContainer = this.endContainer = p; this.startOffset = i; this.endOffset = i + 1; }
  selectNodeContents(n) { if (n.nodeType === 10) throw domErr("InvalidNodeTypeError"); this.startContainer = this.endContainer = n; this.startOffset = 0; this.endOffset = lengthOf(n); }
  cloneRange() { var r = new Range(this._doc); r.startContainer = this.startContainer; r.startOffset = this.startOffset; r.endContainer = this.endContainer; r.endOffset = this.endOffset; return r; }
  detach() {}
  compareBoundaryPoints(how, o) {
    if (how < 0 || how > 3) throw domErr("NotSupportedError"); if (rootOf(this.startContainer) !== rootOf(o.startContainer)) throw domErr("WrongDocumentError");
    var a = how === 1 || how === 2 ? [this.endContainer, this.endOffset] : [this.startContainer, this.startOffset];
    if (how === 0 || how === 3) a = how === 0 ? [this.startContainer, this.startOffset] : [this.startContainer, this.startOffset];
    var b = how === 0 || how === 1 ? [o.startContainer, o.startOffset] : [o.endContainer, o.endOffset];
    if (how === 3) { a = [this.startContainer, this.startOffset]; b = [o.endContainer, o.endOffset]; }
    if (how === 1) { a = [this.endContainer, this.endOffset]; b = [o.startContainer, o.startOffset]; }
    if (how === 2) { a = [this.endContainer, this.endOffset]; b = [o.endContainer, o.endOffset]; }
    return cmpPoints(a[0], a[1], b[0], b[1]);
  }
  comparePoint(n, o) { if (rootOf(n) !== rootOf(this.startContainer)) throw domErr("WrongDocumentError"); this._check(n, o); return cmpPoints(n, o, this.startContainer, this.startOffset) < 0 ? -1 : cmpPoints(n, o, this.endContainer, this.endOffset) > 0 ? 1 : 0; }
  isPointInRange(n, o) { return rootOf(n) === rootOf(this.startContainer) && this.comparePoint(n, o) === 0; }
  intersectsNode(n) { if (rootOf(n) !== rootOf(this.startContainer)) return false; var p = n.parentNode; if (!p) return true; var i = indexOf(n); return cmpPoints(p, i, this.endContainer, this.endOffset) < 0 && cmpPoints(p, i + 1, this.startContainer, this.startOffset) > 0; }
  _contents(mode) {
    var sc = this.startContainer, so = this.startOffset, ec = this.endContainer, eo = this.endOffset;
    var frag = this._doc.createDocumentFragment(); if (this.collapsed) return frag;
    var isData = n => n.nodeType === 3 || n.nodeType === 8;
    var piece = (n, a, b) => { var c = n.cloneNode(false); c.data = n.data.slice(a, b); if (mode) n.data = n.data.slice(0, a) + n.data.slice(b); return c; };
    if (sc === ec && isData(sc)) { frag.appendChild(piece(sc, so, eo)); if (mode) { this.startContainer = this.endContainer = sc; this.startOffset = this.endOffset = so; } return frag; }
    var common = this.commonAncestorContainer;
    var first = contains(sc, ec) ? null : sc; while (first && first.parentNode !== common) first = first.parentNode;
    var last = contains(ec, sc) ? null : ec; while (last && last.parentNode !== common) last = last.parentNode;
    var mid = [], k = first ? first.nextSibling : childAt(common, so), stop = last || childAt(common, eo);
    for (; k && k !== stop; k = k.nextSibling) mid.push(k);
    if (mode !== 2 && mid.some(n => n.nodeType === 10)) throw domErr("HierarchyRequestError");
    var newC = sc, newO = so;
    if (!contains(sc, ec)) { var r = sc; while (r.parentNode && !contains(r.parentNode, ec)) r = r.parentNode; newC = r.parentNode; newO = indexOf(r) + 1; }
    if (first) {
      if (isData(first)) frag.appendChild(piece(sc, so, lengthOf(sc)));
      else { var c = first.cloneNode(false), sub = new Range(this._doc); sub.startContainer = sc; sub.startOffset = so; sub.endContainer = first; sub.endOffset = lengthOf(first); c.appendChild(sub._contents(mode)); frag.appendChild(c); }
    }
    for (var i = 0; i < mid.length; i++) { if (mode === 0) frag.appendChild(mid[i].cloneNode(true)); else if (mode === 1) frag.appendChild(mid[i]); else mid[i].parentNode.removeChild(mid[i]); }
    if (last) {
      if (isData(last)) frag.appendChild(piece(ec, 0, eo));
      else { var c2 = last.cloneNode(false), sub2 = new Range(this._doc); sub2.startContainer = last; sub2.startOffset = 0; sub2.endContainer = ec; sub2.endOffset = eo; c2.appendChild(sub2._contents(mode)); frag.appendChild(c2); }
    }
    if (mode) { this.startContainer = this.endContainer = newC; this.startOffset = this.endOffset = newO; }
    return frag;
  }
  cloneContents() { return this._contents(0); }
  extractContents() { return this._contents(1); }
  deleteContents() { this._contents(2); }
  insertNode(node) {
    var sc = this.startContainer, so = this.startOffset;
    if (sc.nodeType === 8 || (sc.nodeType === 3 && !sc.parentNode) || node === sc) throw domErr("HierarchyRequestError");
    var ref = sc.nodeType === 3 ? sc : childAt(sc, so), parent = ref ? ref.parentNode : sc;
    if (parent.nodeType === 9 && (node.nodeType === 3 || (node.nodeType === 1 && parent.documentElement && parent.documentElement !== node))) throw domErr("HierarchyRequestError");
    if (contains(node, parent)) throw domErr("HierarchyRequestError");
    if (sc.nodeType === 3) ref = sc.splitText(so);
    if (node === ref) ref = ref.nextSibling;
    if (node.parentNode) node.parentNode.removeChild(node);
    var off = ref ? indexOf(ref) : lengthOf(parent); off += node.nodeType === 11 ? lengthOf(node) : 1;
    var wasCollapsed = this.collapsed;
    parent.insertBefore(node, ref);
    if (wasCollapsed) { this.endContainer = parent; this.endOffset = off; }
  }
  surroundContents(np) {
    var a = this.startContainer, b = this.endContainer;
    if (a.nodeType === 3) a = a.parentNode; if (b.nodeType === 3) b = b.parentNode;
    if (a !== b) throw new DOMException("BAD_BOUNDARYPOINTS_ERR", "InvalidStateError");
    var t = np.nodeType; if (t === 9 || t === 10 || t === 11) throw domErr("InvalidNodeTypeError");
    var frag = this.extractContents(); while (np.firstChild) np.removeChild(np.firstChild);
    this.insertNode(np); np.appendChild(frag); this.selectNode(np);
  }
  toString() {
    var sc = this.startContainer, ec = this.endContainer, s = "";
    if (sc === ec && sc.nodeType === 3) return sc.data.slice(this.startOffset, this.endOffset);
    var n = sc.nodeType === 3 || sc.nodeType === 8 ? sc : childAt(sc, this.startOffset) || following(sc, null);
    if (sc.nodeType !== 3 && !childAt(sc, this.startOffset)) { n = sc; while (n && !n.nextSibling) n = n.parentNode; n = n && n.nextSibling; }
    var stop = ec.nodeType === 3 || ec.nodeType === 8 ? null : childAt(ec, this.endOffset);
    if (!stop && ec.nodeType !== 3 && ec.nodeType !== 8) { var t = ec; while (t && !t.nextSibling) t = t.parentNode; stop = t && t.nextSibling; }
    for (; n && n !== stop; n = following(n, null)) { if (n.nodeType === 3) s += n === sc ? n.data.slice(this.startOffset) : n === ec ? n.data.slice(0, this.endOffset) : n.data; if (n === ec && ec.nodeType === 3) break; }
    return s;
  }
  getBoundingClientRect() { var n = this.commonAncestorContainer; if (n && n.nodeType === 3) n = n.parentNode; return n && n.getBoundingClientRect ? n.getBoundingClientRect() : new DOMRect(); }
  getClientRects() { return []; }
  createContextualFragment(html) { var t = d.createElement("template"); t.innerHTML = html; return t.content; }
  _removing(node) {
    var p = node.parentNode, i = indexOf(node);
    if (contains(node, this.startContainer)) { this.startContainer = p; this.startOffset = i; } else if (this.startContainer === p && this.startOffset > i) this.startOffset--;
    if (contains(node, this.endContainer)) { this.endContainer = p; this.endOffset = i; } else if (this.endContainer === p && this.endOffset > i) this.endOffset--;
  }
  _inserted(parent, i, n) {
    if (this.startContainer === parent && this.startOffset > i) this.startOffset += n;
    if (this.endContainer === parent && this.endOffset > i) this.endOffset += n;
  }
}
["START_TO_START", "START_TO_END", "END_TO_END", "END_TO_START"].forEach(function (k, i) { Object.defineProperty(Range, k, { value: i, enumerable: true }); Object.defineProperty(Range.prototype, k, { value: i }); });
global({ NodeFilter: NodeFilter, TreeWalker: TreeWalker, NodeIterator: NodeIterator, Range: Range });

(function () {
  if (!NP) return;
  var rm = NP.removeChild, ins = NP.insertBefore, app = NP.appendChild, rep = NP.replaceChild;
  function removing(n) { if (n && n.parentNode) for (var i = 0; i < live.length; i++) live[i]._removing(n); }
  function inserted(parent, first, count) { if (live.length && first && first.parentNode === parent) { var at = indexOf(first); for (var i = 0; i < live.length; i++) live[i]._inserted(parent, at, count); } }
  function prep(n) { if (!live.length || !n) return [n, 1]; if (n.nodeType === 11) return [n.firstChild, lengthOf(n)]; removing(n); return [n, 1]; }
  var set = (k, f) => Object.defineProperty(NP, k, { value: f, writable: true, configurable: true });
  set("removeChild", function (c) { if (live.length && c && c.parentNode === this) removing(c); return rm.call(this, c); });
  set("insertBefore", function (c, ref) { var p = prep(c); var r = ins.call(this, c, ref === undefined ? null : ref); inserted(this, p[0], p[1]); framesAdded(c); return r; });
  set("appendChild", function (c) { var p = prep(c); var r = app.call(this, c); inserted(this, p[0], p[1]); framesAdded(c); return r; });
  set("replaceChild", function (c, old) { if (live.length && old && old.parentNode === this && c !== old) removing(old); var p = prep(c); var r = rep.call(this, c, old); inserted(this, p[0], p[1]); return r; });
})();

var NSX = "http://www.w3.org/1999/xhtml", NSSVG = "http://www.w3.org/2000/svg", NSMATH = "http://www.w3.org/1998/Math/MathML";
var mkEl = nativeCreate || d.createElement, mkNS = d.createElementNS, mkText = d.createTextNode, mkComment = d.createComment, mkFrag = d.createDocumentFragment;
function checkQName(ns, q) {
  if (!/^[A-Za-z_:\u0080-￿][-A-Za-z0-9_.:\u0080-￿]*$/.test(q)) throw domErr("InvalidCharacterError");
  var parts = q.split(":"); if (parts.length > 2 || parts.some(p => !/^[A-Za-z_\u0080-￿]/.test(p))) throw domErr("NamespaceError");
  var prefix = parts.length === 2 ? parts[0] : null;
  if ((prefix && !ns) || (prefix === "xml" && ns !== "http://www.w3.org/XML/1998/namespace") || ((q === "xmlns" || prefix === "xmlns") !== (ns === "http://www.w3.org/2000/xmlns/"))) throw domErr("NamespaceError");
}
function createNS(doc, ns, q) {
  ns = ns === null || ns === undefined || ns === "" ? null : String(ns); q = String(q); checkQName(ns, q);
  var e;
  if (ns === NSX) e = mkEl.call(d, q.indexOf(":") < 0 ? q : q.split(":")[1]);
  else if (ns === NSSVG || ns === NSMATH) e = mkNS.call(d, ns, q);
  else { e = mkNS.call(d, NSSVG, q); e.__ns = ns; }
  var c = q.indexOf(":"); Object.defineProperty(e, "prefix", { value: c < 0 ? null : q.slice(0, c), configurable: true }); if (c >= 0) Object.defineProperty(e, "localName", { value: q.slice(c + 1), configurable: true });
  return e;
}
function own(e, doc) { if (e && doc !== d) Object.defineProperty(e, "__od", { value: doc, configurable: true }); return e; }
function fillHtml(doc, src) {
  var h = doc.createElement("html"), head = doc.createElement("head"), body = doc.createElement("body");
  var tmp = doc.createElement("html"); tmp.innerHTML = src;
  var inHead = true, n = tmp.firstChild;
  function take(c) {
    var t = c.nodeType === 1 ? c.tagName : "";
    if (t === "HEAD") { while (c.firstChild) head.appendChild(c.firstChild); return; }
    if (t === "BODY") { inHead = false; var a = c.attributes; for (var i = 0; a && i < a.length; i++) body.setAttribute(a[i].name, a[i].value); while (c.firstChild) body.appendChild(c.firstChild); return; }
    if (inHead && (t === "TITLE" || t === "META" || t === "LINK" || t === "STYLE" || t === "BASE" || t === "SCRIPT" && !body.firstChild || c.nodeType === 8 || (c.nodeType === 3 && !/\S/.test(c.data)))) { if (c.nodeType !== 3) head.appendChild(c); return; }
    inHead = false; body.appendChild(c);
  }
  while (n) { var next = n.nextSibling; take(n); n = next; }
  while (doc.documentElement) doc.removeChild(doc.documentElement);
  h.appendChild(head); h.appendChild(body); doc.appendChild(h);
}
function docMethods(doc) {
  var m = {
    createElement: n => own(mkEl.call(d, n), doc), createElementNS: (ns, q) => own(createNS(doc, ns, q), doc),
    createTextNode: t => own(mkText.call(d, t), doc), createComment: t => own(mkComment.call(d, t), doc), createDocumentFragment: () => own(mkFrag.call(d), doc),
    createRange: () => new Range(doc), createTreeWalker: (r, s, f) => { if (!r) throw domErr("NotSupportedError"); return new TreeWalker(r, s, f); }, createNodeIterator: (r, s, f) => { if (!r) throw domErr("NotSupportedError"); return new NodeIterator(r, s, f); },
    importNode: (n, deep) => own(n.cloneNode(!!deep), doc), adoptNode: n => { if (n.parentNode) n.parentNode.removeChild(n); return own(n, doc); },
    getElementById: id => { for (var n = doc.firstChild; n; n = following(n, doc)) if (n.nodeType === 1 && n.id === String(id)) return n; return null; }
  };
  var buf = null;
  m.open = () => { buf = ""; while (doc.firstChild) doc.removeChild(doc.firstChild); return doc; };
  m.write = function () { if (buf === null) m.open(); buf += Array.prototype.join.call(arguments, ""); };
  m.writeln = function () { m.write(Array.prototype.join.call(arguments, "") + "\n"); };
  m.close = () => {
    if (buf === null) return; var src = buf; buf = null;
    var dt = /^\s*<!DOCTYPE\s+([^\s>]+)(?:\s+PUBLIC\s+"([^"]*)"(?:\s+"([^"]*)")?)?[^>]*>/i.exec(src);
    if (dt) { src = src.slice(dt[0].length); doc.appendChild(implementation.createDocumentType(dt[1], dt[2], dt[3])); }
    fillHtml(doc, src);
  };
  for (var k in m) Object.defineProperty(doc, k, { value: m[k], writable: true, configurable: true });
  Object.defineProperty(doc, "implementation", { value: implementation, configurable: true });
  Object.defineProperty(doc, "styleSheets", { get: () => styleSheetsOf(doc), configurable: true });
  Object.defineProperty(doc, "images", { get: () => doc.getElementsByTagName("img"), configurable: true });
  Object.defineProperty(doc, "links", { get: () => doc.querySelectorAll("a[href],area[href]"), configurable: true });
  Object.defineProperty(doc, "forms", { get: () => doc.getElementsByTagName("form"), configurable: true });
  Object.defineProperty(doc, "title", { get: () => { var t = doc.getElementsByTagName("title")[0]; return t ? t.textContent : ""; }, set: v => { var t = doc.getElementsByTagName("title")[0]; if (!t) { var hd = doc.getElementsByTagName("head")[0]; if (!hd) return; t = hd.appendChild(doc.createElement("title")); } t.textContent = v; }, configurable: true });
  return doc;
}
function newDoc(rootName, rootNS) {
  var doc = docMethods(N.newDocument());
  if (rootName) doc.appendChild(doc.createElementNS(rootNS, rootName));
  return doc;
}
function htmlDoc(title, frame) {
  var doc = docMethods(frame ? N.newDocument(frame) : N.newDocument()), h = doc.createElement("html"), hd = doc.createElement("head"), b = doc.createElement("body");
  if (title !== undefined) { var t = doc.createElement("title"); t.appendChild(doc.createTextNode(title)); hd.appendChild(t); }
  h.appendChild(hd); h.appendChild(b); doc.appendChild(h);
  return doc;
}
var implementation = {
  hasFeature: function () { return true; },
  createDocument: function (ns, q, doctype) { var doc = docMethods(N.newDocument()); if (doctype) doc.appendChild(doctype); if (q) doc.appendChild(doc.createElementNS(ns, q)); return doc; },
  createHTMLDocument: htmlDoc,
  createDocumentType: function (q, pub, sys) { q = String(q); if (!/^[A-Za-z_:][-A-Za-z0-9_.:]*$/.test(q)) throw domErr("InvalidCharacterError"); if (/^:|:$|:.*:/.test(q)) throw domErr("NamespaceError"); var c = mkComment.call(d, ""); Object.defineProperty(c, "nodeType", { value: 10 }); Object.defineProperty(c, "name", { value: q }); Object.defineProperty(c, "nodeName", { value: q }); Object.defineProperty(c, "publicId", { value: pub || "" }); Object.defineProperty(c, "systemId", { value: sys || "" }); return c; }
};
var set2 = (k, v) => Object.defineProperty(d, k, { value: v, writable: true, configurable: true });
set2("implementation", implementation);
set2("createElementNS", (ns, q) => createNS(d, ns, q));
set2("createRange", () => new Range(d));
set2("createTreeWalker", (r, s, f) => { if (!r) throw domErr("NotSupportedError"); return new TreeWalker(r, s, f); });
set2("createNodeIterator", (r, s, f) => { if (!r) throw domErr("NotSupportedError"); return new NodeIterator(r, s, f); });

if (NP) Object.defineProperty(NP, "splitText", { value: function (o) {
  if (this.nodeType !== 3) return undefined; o = o >>> 0; var len = this.data.length; if (o > len) throw domErr("IndexSizeError");
  var rest = (this.ownerDocument || d).createTextNode(this.data.slice(o)), p = this.parentNode;
  if (p) { var at = indexOf(this); p.insertBefore(rest, this.nextSibling);
    for (var i = 0; i < live.length; i++) { var r = live[i]; if (!r.startContainer) continue;
      if (r.startContainer === this && r.startOffset > o) { r.startContainer = rest; r.startOffset -= o; } else if (r.startContainer === p && r.startOffset === at + 1) r.startOffset++;
      if (r.endContainer === this && r.endOffset > o) { r.endContainer = rest; r.endOffset -= o; } else if (r.endContainer === p && r.endOffset === at + 1) r.endOffset++; } }
  this.data = this.data.slice(0, o); return rest; }, writable: true, configurable: true });

var XMLP = g.DOMParser;
g.DOMParser = class DOMParser {
  parseFromString(text, type) {
    if (String(type).indexOf("html") >= 0 && type !== "application/xhtml+xml") { var doc = htmlDoc(); var s = String(text).replace(/^\s*<!DOCTYPE[^>]*>/i, ""); fillHtml(doc, s); return doc; }
    var x = new XMLP().parseFromString(String(text), type), d2 = docMethods(N.newDocument());
    if (x && x.documentElement) d2.appendChild(own(x.documentElement, d2));
    else { var e = d2.createElement("parsererror"); e.textContent = "XML parsing error"; d2.appendChild(e); }
    return d2;
  }
};

function sameOrigin(u) { try { return new URL(u, d.baseURI || g.location.href).origin === new URL(g.location.href).origin; } catch (e) { return false; } }
function loadFrame(el) {
  var src = el.getAttribute(el.tagName === "OBJECT" ? "data" : "src"); if (!src || el.__src === src || /^(about:|javascript:|data:)/i.test(src) || !sameOrigin(src)) return;
  Object.defineProperty(el, "__src", { value: src, writable: true, configurable: true });
  var x = new XMLHttpRequest();
  x.onload = function () {
    if (el.__src !== src) return;
    var type = (x.getResponseHeader("content-type") || "").split(";")[0].trim().toLowerCase(), doc;
    if (x.status >= 200 && x.status < 300) {
      if (/xml/.test(type)) doc = new g.DOMParser().parseFromString(x.responseText, "application/xml");
      else { doc = htmlDoc("", el); if (type === "text/html" || !type) fillHtml(doc, x.responseText.replace(/^\s*<!DOCTYPE[^>]*>/i, "")); else if (/^text\//.test(type)) { var pre = doc.createElement("pre"); pre.textContent = x.responseText; doc.body.appendChild(pre); } }
      var hdr = /charset\s*=\s*["']?([^"';\s]+)/i.exec(x.getResponseHeader("content-type") || ""), lab = hdr ? hdr[1] : (/<meta[^>]+charset\s*=\s*["']?([^"'\s;>\/]+)/i.exec(String(x.responseText).slice(0, 4096)) || [])[1], cn = (lab && N.encname(lab)) || "UTF-8";
      ["characterSet", "charset", "inputEncoding"].forEach(function (k) { Object.defineProperty(doc, k, { value: cn, configurable: true }); });
      frameDocs.set(el, doc);
      if (/xml/.test(type) && doc.documentElement && doc.documentElement.getAttribute("xmlns") === NSX) runFrameScripts(doc);
    } else if (el.tagName === "OBJECT") return;
    var ev = new Event("load"); if (typeof el.onload === "function") el.onload.call(el, ev); el.dispatchEvent(ev);
  };
  x.open("GET", src); x.send();
}
function runFrameScripts(doc) {
  var l = doc.getElementsByTagName("script");
  for (var i = 0; i < l.length; i++) try { new Function("window", "parent", "top", "document", l[i].textContent).call(g, g, g, g, doc); } catch (e) { console.error(e); }
}
var watched = new WeakSet();
function watchFrame(el) {
  if (watched.has(el)) return; watched.add(el);
  new MutationObserver(() => loadFrame(el)).observe(el, { attributes: true });
}
function framesAdded(n) {
  if (!n || n.nodeType !== 1 || !n.isConnected) return;
  var t = n.tagName; if (t === "IFRAME" || t === "OBJECT" || t === "FRAME") { watchFrame(n); loadFrame(n); }
  else if (n.firstElementChild) { var l = n.querySelectorAll("iframe,object"); for (var i = 0; i < l.length; i++) { watchFrame(l[i]); loadFrame(l[i]); } }
}

function splitRules(css) {
  var out = [], depth = 0, start = 0, q = "", i, c;
  css = css.replace(/\/\*[\s\S]*?\*\//g, "");
  for (i = 0; i < css.length; i++) {
    c = css[i];
    if (q) { if (c === "\\") i++; else if (c === q) q = ""; continue; }
    if (c === '"' || c === "'") q = c;
    else if (c === "{") depth++;
    else if (c === "}") { if (depth > 0) depth--; if (!depth) { out.push(css.slice(start, i + 1).trim()); start = i + 1; } }
    else if (c === ";" && !depth) { out.push(css.slice(start, i + 1).trim()); start = i + 1; }
  }
  var rest = css.slice(start).trim(); if (rest) out.push(rest);
  return out;
}
function makeRule(sheet, text) {
  var b = text.indexOf("{"), sel = b < 0 ? "" : text.slice(0, b).trim(), style;
  return { cssText: text, selectorText: sel, parentStyleSheet: sheet, type: sel[0] === "@" ? (/^@media/i.test(sel) ? 4 : /^@font-face/i.test(sel) ? 5 : /^@(-\w+-)?keyframes/i.test(sel) ? 7 : /^@supports/i.test(sel) ? 12 : /^@page/i.test(sel) ? 6 : /^@namespace/i.test(sel) ? 10 : /^@charset/i.test(sel) ? 2 : /^@layer|^@container|^@property|^@scope|^@starting-style/i.test(sel) ? 0 : 3) : 1,
    get style() { if (!style) { var e = d.createElement("div"); e.setAttribute("style", b < 0 ? "" : text.slice(b + 1, text.lastIndexOf("}"))); style = e.style; } return style; },
    get cssRules() { return b < 0 ? [] : splitRules(text.slice(b + 1, text.lastIndexOf("}"))).map(t => makeRule(sheet, t)); } };
}
class CSSStyleSheet {
  constructor() { this._text = ""; this._parsed = null; this.ownerNode = null; this.href = null; this.disabled = false; this.media = []; this._adopters = []; var list = []; Object.defineProperty(this, "_list", { value: list }); }
  _source() { return this.ownerNode ? this.ownerNode.textContent : this._text; }
  get cssRules() { var src = this._source(); if (src !== this._parsed) { this._parsed = src; var r = splitRules(src), l = this._list; l.length = r.length; for (var i = 0; i < r.length; i++) l[i] = makeRule(this, r[i]); } return this._list; }
  get rules() { return this.cssRules; }
  _write(text, rules) {
    if (this.ownerNode) this.ownerNode.textContent = text; else this._text = text;
    this._parsed = text; this._adopters.forEach(s => s.textContent = text);
  }
  insertRule(rule, index) {
    var l = this.cssRules; index = index === undefined ? 0 : index >>> 0; if (index > l.length) throw domErr("IndexSizeError");
    rule = String(rule).trim(); if (!/[{;]/.test(rule)) throw domErr("SyntaxError");
    l.splice(index, 0, makeRule(this, rule));
    if (index === l.length - 1 && this.ownerNode) { var t = d.createTextNode("\n" + rule); this.ownerNode.appendChild(t); this._parsed += "\n" + rule; }
    else this._write(l.map(r => r.cssText).join("\n"));
    return index;
  }
  deleteRule(index) { var l = this.cssRules; if (index >= l.length) throw domErr("IndexSizeError"); l.splice(index, 1); this._write(l.map(r => r.cssText).join("\n")); }
  addRule(sel, style, index) { this.insertRule(sel + "{" + style + "}", index === undefined ? this.cssRules.length : index); return -1; }
  removeRule(i) { this.deleteRule(i || 0); }
  replaceSync(text) { this._write(String(text)); this._parsed = null; }
  replace(text) { this.replaceSync(text); return Promise.resolve(this); }
}
global({ CSSStyleSheet: CSSStyleSheet });
var sheets = new WeakMap();
function sheetOf(el) {
  var t = el.tagName; if (t !== "STYLE" && !(t === "LINK" && /stylesheet/i.test(el.rel))) return undefined;
  if (rootOf(el).nodeType !== 9) return null;
  var s = sheets.get(el); if (!s) { s = new CSSStyleSheet(); if (t === "STYLE") s.ownerNode = el; else { s.href = el.href; s.ownerNode = null; Object.defineProperty(s, "ownerNode", { value: null }); } s._el = el; sheets.set(el, s); }
  return s;
}
function styleSheetsOf(doc) { var l = doc === d ? doc.querySelectorAll('style,link[rel~="stylesheet"]') : doc.getElementsByTagName("style"), r = []; for (var i = 0; i < l.length; i++) { var s = sheetOf(l[i]); if (s) r.push(s); } return r; }
if (EP) { accessor(EP, "sheet", function () { return sheetOf(this); }); accessor(EP, "getSVGDocument", function () { var el = this; return el.tagName === "IFRAME" || el.tagName === "OBJECT" || el.tagName === "EMBED" ? function () { return el.contentDocument; } : undefined; }); }
if (EP) Object.defineProperty(EP, "getNumberOfChars", { get: function () { var el = this; return el.namespaceURI === NSSVG ? function () { return el.textContent.length; } : undefined; }, configurable: true });
Object.defineProperty(d, "styleSheets", { get: () => styleSheetsOf(d), configurable: true });
var adopted = [], adoptedEls = [];
Object.defineProperty(d, "adoptedStyleSheets", { get: () => adopted, set: v => {
  adoptedEls.forEach(e => { if (e.parentNode) e.parentNode.removeChild(e); }); adopted.forEach(s => { s._adopters = []; });
  adopted = Array.prototype.slice.call(v || []); adoptedEls = adopted.map(s => { var e = d.createElement("style"); e.textContent = s._source(); (d.head || d.documentElement).appendChild(e); s._adopters.push(e); return e; });
}, configurable: true });

var frameDocs = new WeakMap();
var frameWindows = new WeakMap(), parentWindow = null;
function postTo(where, data, origin) { if (typeof origin === "object" && origin) origin = origin.targetOrigin; N.post(where, JSON.stringify(data === undefined ? null : data), origin === undefined ? "*" : String(origin)); }
function remoteWindow(where) {
  var w = { closed: false, length: 0, location: {}, postMessage: function (data, origin) { postTo(where, data, origin); }, focus() {}, blur() {}, close() {}, addEventListener() {}, removeEventListener() {} };
  w.window = w.self = w.frames = w; return w;
}
function frameWindow(el) { var w = frameWindows.get(el); if (!w) { frameWindows.set(el, w = remoteWindow(el)); w.parent = w.top = g; w.frameElement = el; } return w; }
if (N.framed()) {
  parentWindow = remoteWindow(0); parentWindow.parent = parentWindow.top = parentWindow;
  Object.defineProperty(g, "parent", { value: parentWindow, writable: true, configurable: true });
  Object.defineProperty(g, "top", { value: parentWindow, writable: true, configurable: true });
}
N.onunhandled(function (promise, reason) {
  var ev = new PromiseRejectionEvent("unhandledrejection", { promise: promise, reason: reason, cancelable: true });
  g.dispatchEvent(ev);
});
N.onmessage(function (json, origin, el) {
  if (json === null) {
    if (el && !sameOrigin(el.getAttribute("src") || "")) { var l = new Event("load"); if (typeof el.onload === "function") el.onload.call(el, l); el.dispatchEvent(l); }
    return;
  }
  var e = new MessageEvent("message", { data: JSON.parse(json), origin: origin, source: el ? (sameOrigin(el.getAttribute("src") || "") && el.contentWindow) || frameWindow(el) : parentWindow, ports: [] });
  g.dispatchEvent(e);
});
function frameDoc(el) { var t = el.tagName; if (t !== "IFRAME" && t !== "FRAME" && t !== "OBJECT") return undefined; var doc = frameDocs.get(el); if (!doc) { frameDocs.set(el, doc = htmlDoc("", el)); watchFrame(el); Object.defineProperty(doc, "defaultView", { value: { document: doc, getComputedStyle: g.getComputedStyle, parent: g, top: g, postMessage: function (data, origin) { postTo(el, data, origin); } }, configurable: true }); } return doc; }
if (EP) {
  accessor(EP, "contentDocument", function () { return this.isConnected ? frameDoc(this) : null; });
  accessor(EP, "contentWindow", function () {
    if ((this.tagName === "IFRAME" || this.tagName === "FRAME") && this.isConnected && !sameOrigin(this.getAttribute("src") || "")) return frameWindow(this);
    var doc = this.isConnected ? frameDoc(this) : null; return doc ? doc.defaultView : null; });

  var kids = (el, names) => { var r = []; for (var c = el.firstChild; c; c = c.nextSibling) if (c.nodeType === 1 && names.indexOf(c.tagName) >= 0) r.push(c); return r; };
  var make = (el, n) => el.ownerDocument.createElement(n);
  var T = {
    createCaption() { var c = kids(this, ["CAPTION"])[0]; if (!c) this.insertBefore(c = make(this, "caption"), this.firstChild); return c; },
    deleteCaption() { var c = kids(this, ["CAPTION"])[0]; if (c) this.removeChild(c); },
    createTHead() { var h = kids(this, ["THEAD"])[0]; if (!h) { var ref = this.firstChild; while (ref && (ref.nodeType !== 1 || ref.tagName === "CAPTION" || ref.tagName === "COLGROUP")) ref = ref.nextSibling; this.insertBefore(h = make(this, "thead"), ref); } return h; },
    deleteTHead() { var h = kids(this, ["THEAD"])[0]; if (h) this.removeChild(h); },
    createTFoot() { var f = kids(this, ["TFOOT"])[0]; if (!f) this.appendChild(f = make(this, "tfoot")); return f; },
    deleteTFoot() { var f = kids(this, ["TFOOT"])[0]; if (f) this.removeChild(f); },
    createTBody() { var b = make(this, "tbody"), all = kids(this, ["TBODY"]); this.insertBefore(b, all.length ? all[all.length - 1].nextSibling : null); return b; }
  };
  var TP = protoOf("HTMLTableElement") || EP;
  for (var k in T) Object.defineProperty(TP, k, { value: T[k], writable: true, configurable: true });
  accessor(EP, "caption", function () { return this.tagName === "TABLE" ? kids(this, ["CAPTION"])[0] || null : undefined; }, function (v) { if (this.tagName === "TABLE") { T.deleteCaption.call(this); if (v) this.insertBefore(v, this.firstChild); } else Object.defineProperty(this, "caption", { value: v, writable: true, configurable: true }); });
  accessor(EP, "tHead", function () { return this.tagName === "TABLE" ? kids(this, ["THEAD"])[0] || null : undefined; });
  accessor(EP, "tFoot", function () { return this.tagName === "TABLE" ? kids(this, ["TFOOT"])[0] || null : undefined; });
}
if (g.Event) def(g.Event.prototype, {
  initEvent: function (t, b, c) { this.type = t; this.bubbles = !!b; this.cancelable = !!c; },
  initUIEvent: function (t, b, c, view, detail) { this.initEvent(t, b, c); this.view = view; this.detail = detail; },
  initMouseEvent: function (t, b, c, view, detail, sx, sy, cx, cy, ctrl, alt, shift, meta, button, rel) { this.initUIEvent(t, b, c, view, detail); this.screenX = sx; this.screenY = sy; this.clientX = cx; this.clientY = cy; this.ctrlKey = ctrl; this.altKey = alt; this.shiftKey = shift; this.metaKey = meta; this.button = button; this.relatedTarget = rel; },
  initCustomEvent: function (t, b, c, detail) { this.initEvent(t, b, c); this.detail = detail; }
});
function makeSelection() { return { rangeCount: 0, anchorNode: null, focusNode: null, anchorOffset: 0, focusOffset: 0, isCollapsed: true, type: "None", removeAllRanges() {}, addRange() {}, removeRange() {}, collapse() {}, selectAllChildren() {}, getRangeAt() { return d.createRange(); }, toString() { return ""; }, containsNode() { return false; } }; }
var sel = makeSelection();
def(d, {
  getSelection: function () { return sel; },
  importNode: function (n, deep) { var r = nativeClone ? nativeClone.call(n, !!deep) : n.cloneNode(!!deep); return this === d ? upgradeCopy(r) : r; },
  adoptNode: function (n) { if (n.parentNode) n.parentNode.removeChild(n); return n; },
  hasFocus: function () { return true; },
  elementFromPoint: function (x, y) { return N.hit(x, y); },
  elementsFromPoint: function (x, y) { var r = []; for (var n = N.hit(x, y); n && n.nodeType === 1; n = n.parentNode) r.push(n); return r; },
  execCommand: function () { return false; }, queryCommandSupported: function () { return false; },
  visibilityState: "visible", hidden: false,
  fonts: { ready: Promise.resolve(), status: "loaded", load() { return Promise.resolve([]); }, check() { return true; }, add() {}, forEach() {}, addEventListener() {} }
});
accessor(d, "scripts", function () { return d.getElementsByTagName("script"); });
accessor(d, "currentScript", function () { return N.currentScript(); });
accessor(d, "scrollingElement", function () { return d.documentElement; });
global({ getSelection: function () { return sel; }, devicePixelRatio: 1,
  getScreenDetails: undefined });
accessor(g, "scrollX", function () { return g.pageXOffset || 0; });
accessor(g, "scrollY", function () { return g.pageYOffset || 0; });
accessor(g, "outerWidth", function () { return g.innerWidth; });
accessor(g, "outerHeight", function () { return g.innerHeight; });
global({ visualViewport: Object.assign(new EventTarget(), { get width() { return g.innerWidth; }, get height() { return g.innerHeight; }, scale: 1, offsetLeft: 0, offsetTop: 0, pageLeft: 0, pageTop: 0 }),
  isSecureContext: location.protocol === "https:", origin: location.origin,
  postMessage: function (data) { later(function () { var e = new MessageEvent("message", { data: data, origin: location.origin, source: g, ports: [] }); g.dispatchEvent(e); }); },
  reportError: function (e) { console.error(e); },
  requestIdleCallback: function (f) { return setTimeout(function () { var t = performance.now(); f({ didTimeout: false, timeRemaining: function () { return Math.max(0, 40 - (performance.now() - t)); } }); }, 1); },
  cancelIdleCallback: function (i) { clearTimeout(i); }
});
def(performance, { timeOrigin: Date.now() - performance.now(), mark() {}, measure() {}, clearMarks() {}, clearMeasures() {}, getEntries() { return []; }, getEntriesByType() { return []; }, getEntriesByName() { return []; }, setResourceTimingBufferSize() {}, addEventListener() {},
  timing: { navigationStart: Date.now(), fetchStart: Date.now(), domLoading: Date.now() }, navigation: { type: 0 } });
def(navigator, { languages: ["en-US", "en"], hardwareConcurrency: 2, maxTouchPoints: 0, vendor: "", product: "Gecko", doNotTrack: null, webdriver: false,
  sendBeacon: function () { return true; }, vibrate: function () { return false; },
  clipboard: { writeText() { return Promise.resolve(); }, readText() { return Promise.resolve(""); } },
  connection: { effectiveType: "4g", saveData: false, addEventListener() {} },
  permissions: { query() { return Promise.resolve({ state: "denied", addEventListener() {} }); } },
  mediaDevices: { enumerateDevices() { return Promise.resolve([]); }, addEventListener() {} } });

var B64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
function utf8(s) { var r = []; for (var i = 0; i < s.length; i++) { var c = s.codePointAt(i); if (c > 0xFFFF) i++; else if (c >= 0xD800 && c <= 0xDFFF) c = 0xFFFD; if (c < 128) r.push(c); else if (c < 2048) r.push(192 | c >> 6, 128 | c & 63); else if (c < 65536) r.push(224 | c >> 12, 128 | c >> 6 & 63, 128 | c & 63); else r.push(240 | c >> 18, 128 | c >> 12 & 63, 128 | c >> 6 & 63, 128 | c & 63); } return r; }
function fromUtf8(b) { return N.utf8(b && b.BYTES_PER_ELEMENT === 1 ? b : new Uint8Array(b)); }
function bufferBytes(a, what) {
  if (a instanceof ArrayBuffer || (typeof SharedArrayBuffer === "function" && a instanceof SharedArrayBuffer)) return new Uint8Array(a);
  if (ArrayBuffer.isView(a)) return new Uint8Array(a.buffer, a.byteOffset, a.byteLength);
  throw new TypeError("Failed to execute '" + what + "': The provided value is not of type '(ArrayBuffer or ArrayBufferView)'.");
}
class TextEncoder {
  get encoding() { return "utf-8"; }
  encode(s) { return new Uint8Array(utf8(s === undefined ? "" : String(s))); }
  encodeInto(s, a) {
    if (!(a instanceof Uint8Array)) throw new TypeError("Failed to execute 'encodeInto' on 'TextEncoder': parameter 2 is not of type 'Uint8Array'.");
    s = String(s); var read = 0, written = 0, n = a.length;
    for (var i = 0; i < s.length; i++) {
      var c = s.codePointAt(i), units = c > 0xFFFF ? 2 : 1; if (units === 1 && c >= 0xD800 && c <= 0xDFFF) c = 0xFFFD;
      var len = c < 128 ? 1 : c < 2048 ? 2 : c < 65536 ? 3 : 4; if (written + len > n) break;
      if (len === 1) a[written] = c; else if (len === 2) { a[written] = 192 | c >> 6; a[written + 1] = 128 | c & 63; }
      else if (len === 3) { a[written] = 224 | c >> 12; a[written + 1] = 128 | c >> 6 & 63; a[written + 2] = 128 | c & 63; }
      else { a[written] = 240 | c >> 18; a[written + 1] = 128 | c >> 12 & 63; a[written + 2] = 128 | c >> 6 & 63; a[written + 3] = 128 | c & 63; }
      written += len; read += units; i += units - 1;
    }
    return { read: read, written: written };
  }
}
var decoderState = new WeakMap();
class TextDecoder {
  constructor(label, options) {
    var name = N.encname(label === undefined ? "utf-8" : String(label));
    if (!name || name === "replacement") throw new RangeError("Failed to construct 'TextDecoder': The encoding label provided ('" + label + "') is invalid.");
    if (options !== undefined && options !== null && typeof options !== "object" && typeof options !== "function") throw new TypeError("Failed to construct 'TextDecoder': The provided value is not of type 'TextDecoderOptions'.");
    var o = options || {};
    decoderState.set(this, { name: name, fatal: !!o.fatal, ignoreBOM: !!o.ignoreBOM, pending: null, started: false });
  }
  get encoding() { return decoderState.get(this).name.toLowerCase(); }
  get fatal() { return decoderState.get(this).fatal; }
  get ignoreBOM() { return decoderState.get(this).ignoreBOM; }
  decode(input, options) {
    var st = decoderState.get(this); if (!st) throw new TypeError("Illegal invocation");
    if (options !== undefined && options !== null && typeof options !== "object" && typeof options !== "function") throw new TypeError("Failed to execute 'decode' on 'TextDecoder': The provided value is not of type 'TextDecodeOptions'.");
    var stream = !!(options && options.stream), b = input === undefined || input === null ? new Uint8Array(0) : bufferBytes(input, "decode' on 'TextDecoder");
    b = new Uint8Array(b);
    if (st.pending && st.pending.length) { var m = new Uint8Array(st.pending.length + b.length); m.set(st.pending); m.set(b, st.pending.length); b = m; }
    var r = N.decode(b, st.name, stream), s = r[0];
    st.pending = r[1] < b.length ? b.slice(r[1]) : null;
    if (st.fatal && r[2]) { st.pending = null; st.started = false; throw new TypeError("Failed to execute 'decode' on 'TextDecoder': The encoded data was not valid for encoding " + st.name.toLowerCase()); }
    if (!st.started && s.length) { st.started = true; if (!st.ignoreBOM && s.charCodeAt(0) === 0xFEFF && /^UTF-(8|16LE|16BE)$/.test(st.name)) s = s.slice(1); }
    if (!stream) { st.pending = null; st.started = false; }
    return s;
  }
}
global({ TextEncoder: TextEncoder, TextDecoder: TextDecoder,
  btoa: function (s) { s = String(s); var r = ""; for (var i = 0; i < s.length; i += 3) { var a = s.charCodeAt(i), b = s.charCodeAt(i + 1), c = s.charCodeAt(i + 2); if (a > 255 || b > 255 || c > 255) throw new Error("InvalidCharacterError: btoa"); var n = a << 16 | (b || 0) << 8 | (c || 0); r += B64[n >> 18] + B64[n >> 12 & 63] + (i + 1 < s.length ? B64[n >> 6 & 63] : "=") + (i + 2 < s.length ? B64[n & 63] : "="); } return r; },
  atob: function (s) { s = String(s).replace(/[\t\n\f\r ]/g, "").replace(/=+$/, ""); if (s.length % 4 === 1 || /[^A-Za-z0-9+\/]/.test(s)) throw new Error("InvalidCharacterError: atob"); var r = "", n = 0, bits = 0; for (var i = 0; i < s.length; i++) { n = n << 6 | B64.indexOf(s[i]); bits += 6; if (bits >= 8) { bits -= 8; r += String.fromCharCode(n >> bits & 255); } } return r; }
});
global({ crypto: {
  getRandomValues: function (a) { var b = new Uint8Array(a.buffer, a.byteOffset, a.byteLength); for (var i = 0; i < b.length; i++) b[i] = N.random(); return a; },
  randomUUID: function () { var b = this.getRandomValues(new Uint8Array(16)); b[6] = b[6] & 15 | 64; b[8] = b[8] & 63 | 128; var h = Array.from(b, x => (x < 16 ? "0" : "") + x.toString(16)).join(""); return h.slice(0, 8) + "-" + h.slice(8, 12) + "-" + h.slice(12, 16) + "-" + h.slice(16, 20) + "-" + h.slice(20); }
} });
function clone(v, seen) {
  if (v === null || typeof v !== "object") { if (typeof v === "function" || typeof v === "symbol") throw new Error("DataCloneError"); return v; }
  if (seen.has(v)) return seen.get(v);
  var r;
  if (Array.isArray(v)) r = []; else if (v instanceof Date) return new Date(v.getTime()); else if (v instanceof RegExp) return new RegExp(v.source, v.flags);
  else if (v instanceof Map) { r = new Map(); seen.set(v, r); for (var e of v) r.set(clone(e[0], seen), clone(e[1], seen)); return r; }
  else if (v instanceof Set) { r = new Set(); seen.set(v, r); for (var x of v) r.add(clone(x, seen)); return r; }
  else if (ArrayBuffer.isView(v)) return new v.constructor(v.buffer.slice(0), v.byteOffset, v.length);
  else if (v instanceof ArrayBuffer) return v.slice(0); else r = {};
  seen.set(v, r); for (var k of Object.keys(v)) r[k] = clone(v[k], seen); return r;
}
global({ structuredClone: function (v) { return clone(v, new Map()); } });

var SPECIAL = { "ftp": 21, "file": null, "http": 80, "https": 443, "ws": 80, "wss": 443 };
function special(s) { return Object.prototype.hasOwnProperty.call(SPECIAL, s); }
function codes(s) { return Array.from(String(s), function (c) { var n = c.codePointAt(0); return n >= 0xd800 && n <= 0xdfff ? "\ufffd" : c; }); }
function hex2(b) { return "%" + (b < 16 ? "0" : "") + b.toString(16).toUpperCase(); }
function pct(c, set) {
  var n = c.codePointAt(0);
  if (n > 0x20 && n < 0x7f && set.indexOf(c) < 0) return c;
  if (n < 0x80) return hex2(n);
  if (n >= 0xd800 && n <= 0xdfff) n = 0xfffd;
  var b = n < 0x800 ? [0xc0 | n >> 6, 0x80 | n & 63] : n < 0x10000 ? [0xe0 | n >> 12, 0x80 | n >> 6 & 63, 0x80 | n & 63] : [0xf0 | n >> 18, 0x80 | n >> 12 & 63, 0x80 | n >> 6 & 63, 0x80 | n & 63];
  return b.map(hex2).join("");
}
var C0SET = "", FRAGSET = ' "<>`', QUERYSET = ' "#<>', SQUERYSET = QUERYSET + "'", PATHSET = QUERYSET + "?^`{}", USERSET = PATHSET + "/:;=@[\\]|", FORMSET = USERSET + "$%&+,!'()~";
function encodeAll(s, set) { var r = "", c = codes(s); for (var i = 0; i < c.length; i++) r += c[i] === " " && set.indexOf(" ") < 0 ? " " : pct(c[i], set); return r; }
function pctDecode(s) {
  if (s.indexOf("%") < 0) return codes(s).join("");
  var b = [], c = codes(s);
  for (var i = 0; i < c.length; i++) {
    if (c[i] === "%" && /^[0-9a-fA-F]{2}$/.test((c[i + 1] || "") + (c[i + 2] || ""))) { b.push(parseInt(c[i + 1] + c[i + 2], 16)); i += 2; continue; }
    var n = c[i].codePointAt(0);
    if (n < 0x80) b.push(n); else pct(c[i], "").slice(1).split("%").forEach(function (h) { b.push(parseInt(h, 16)); });
  }
  var r = "";
  for (var k = 0; k < b.length; k++) {
    var x = b[k], need = x < 0x80 ? 0 : x >= 0xc2 && x < 0xe0 ? 1 : x >= 0xe0 && x < 0xf0 ? 2 : x >= 0xf0 && x < 0xf5 ? 3 : -1;
    if (need < 0) { r += "\ufffd"; continue; }
    var v = need === 0 ? x : x & (0x3f >> need), ok = 0;
    for (; ok < need; ok++) { var y = b[k + 1], lo = ok ? 0x80 : x === 0xe0 ? 0xa0 : x === 0xf0 ? 0x90 : 0x80, hi = ok ? 0xbf : x === 0xed ? 0x9f : x === 0xf4 ? 0x8f : 0xbf; if (y === undefined || y < lo || y > hi) break; v = v << 6 | y & 63; k++; }
    r += ok < need ? "\ufffd" : String.fromCodePoint(v);
  }
  return r;
}
function punyAdapt(delta, n, first) { delta = first ? Math.floor(delta / 700) : delta >> 1; delta += Math.floor(delta / n); var k = 0; while (delta > 455) { delta = Math.floor(delta / 35); k += 36; } return k + Math.floor(36 * delta / (delta + 38)); }
function punyDigit(d) { return String.fromCharCode(d + (d < 26 ? 97 : 22)); }
function punyEncode(label) {
  var cp = Array.from(label, function (c) { return c.codePointAt(0); }), out = cp.filter(function (c) { return c < 128; }).map(function (c) { return String.fromCharCode(c); }).join("");
  var h = out.length, b = h, n = 128, delta = 0, bias = 72;
  if (b) out += "-";
  while (h < cp.length) {
    var m = Infinity; for (var i = 0; i < cp.length; i++) if (cp[i] >= n && cp[i] < m) m = cp[i];
    delta += (m - n) * (h + 1); n = m;
    for (var j = 0; j < cp.length; j++) {
      if (cp[j] < n) delta++;
      if (cp[j] !== n) continue;
      var q = delta;
      for (var k = 36; ; k += 36) { var t = k <= bias ? 1 : k >= bias + 26 ? 26 : k - bias; if (q < t) break; out += punyDigit(t + (q - t) % (36 - t)); q = Math.floor((q - t) / (36 - t)); }
      out += punyDigit(q); bias = punyAdapt(delta, h + 1, h === b); delta = 0; h++;
    }
    delta++; n++;
  }
  return out;
}
function punyDecode(s) {
  var out = [], b = s.lastIndexOf("-"), i = 0, n = 128, bias = 72;
  for (var j = 0; j < b; j++) { var c = s.charCodeAt(j); if (c > 127) return null; out.push(c); }
  for (var p = b > 0 ? b + 1 : 0; p < s.length;) {
    var old = i, w = 1;
    for (var k = 36; ; k += 36) {
      var ch = s.charCodeAt(p++), d = ch >= 48 && ch < 58 ? ch - 22 : ch >= 97 && ch < 123 ? ch - 97 : ch >= 65 && ch < 91 ? ch - 65 : -1;
      if (d < 0) return null;
      i += d * w; var t = k <= bias ? 1 : k >= bias + 26 ? 26 : k - bias; if (d < t) break; w *= 36 - t;
      if (i > 0x7fffffff) return null;
    }
    bias = punyAdapt(i - old, out.length + 1, old === 0); n += Math.floor(i / (out.length + 1)); i %= out.length + 1;
    if (n > 0x10ffff) return null;
    out.splice(i++, 0, n);
  }
  return out.map(function (c) { return String.fromCodePoint(c); }).join("");
}
function toASCII(domain) {
  var s = domain.replace(/[\u00ad\u034f\u200b\u2060\u2064\ufe00-\ufe0f\ufeff]/g, "").replace(/[\u3002\uff0e\uff61]/g, ".").replace(/[\uff01-\uff5e]/g, function (c) { return String.fromCharCode(c.charCodeAt(0) - 0xfee0); }).replace(/\u3000/g, " ").toLowerCase();
  if (/[\u0080-\u009f\ufdd0-\ufdef\ufffd-\uffff]/.test(s)) return null;
  var labels = s.split(".");
  for (var i = 0; i < labels.length; i++) {
    var l = labels[i];
    if (/[^\x00-\x7f]/.test(l)) { if (l.slice(0, 4) === "xn--") return null; labels[i] = "xn--" + punyEncode(l); }
    else if (l.slice(0, 4) === "xn--") { var u = punyDecode(l.slice(4)); if (u === null || !/[^\x00-\x7f]/.test(u) || /[\u0080-\u009f\ufdd0-\ufdef\ufffd-\uffff]/.test(u)) return null; }
  }
  return labels.join(".");
}
function ipv4Number(s) {
  if (s === "") return null;
  var radix = 10;
  if (/^0x/i.test(s)) { s = s.slice(2); radix = 16; } else if (s.length > 1 && s[0] === "0") { s = s.slice(1); radix = 8; }
  if (s === "") return 0;
  return (radix === 16 ? /^[0-9a-f]+$/i : radix === 8 ? /^[0-7]+$/ : /^[0-9]+$/).test(s) ? parseInt(s, radix) : null;
}
function parseIPv6(s) {
  var a = [0, 0, 0, 0, 0, 0, 0, 0], piece = 0, compress = null, p = 0, c = s;
  if (c[0] === ":") { if (c[1] !== ":") return null; p = 2; piece = 1; compress = 1; }
  while (p < c.length) {
    if (piece === 8) return null;
    if (c[p] === ":") { if (compress !== null) return null; p++; compress = ++piece; continue; }
    var value = 0, len = 0;
    while (len < 4 && /^[0-9a-fA-F]$/.test(c[p] || "")) { value = value * 16 + parseInt(c[p], 16); p++; len++; }
    if (c[p] === ".") {
      if (!len || piece > 6) return null;
      var v4 = c.slice(p - len).split(".");
      if (v4.length !== 4 || !v4.every(function (n) { return /^(0|[1-9][0-9]{0,2})$/.test(n) && +n < 256; })) return null;
      a[piece++] = v4[0] * 256 + +v4[1]; a[piece++] = v4[2] * 256 + +v4[3];
      break;
    }
    if (c[p] === ":") { p++; if (p >= c.length) return null; } else if (p < c.length) return null;
    a[piece++] = value;
  }
  if (compress !== null) { var swaps = piece - compress; piece = 7; while (piece !== 0 && swaps > 0) { var t = a[compress + swaps - 1]; a[compress + swaps - 1] = a[piece]; a[piece] = t; piece--; swaps--; } }
  else if (piece !== 8) return null;
  var best = -1, bestLen = 1;
  for (var i = 0; i < 8;) { if (a[i]) { i++; continue; } var j = i; while (j < 8 && !a[j]) j++; if (j - i > bestLen) { best = i; bestLen = j - i; } i = j; }
  var out = "";
  for (var k = 0; k < 8; k++) {
    if (k === best) { out += k ? ":" : "::"; k += bestLen - 1; continue; }
    out += a[k].toString(16) + (k < 7 ? ":" : "");
  }
  return "[" + out + "]";
}
function parseHost(input, opaque) {
  if (input[0] === "[") return input[input.length - 1] === "]" ? parseIPv6(input.slice(1, -1)) : null;
  if (opaque) return /[\0\t\n\r #\/:<>?@\[\\\]^|]/.test(input) ? null : encodeAll(input, C0SET).replace(/ /g, "%20");
  var a = toASCII(pctDecode(input));
  if (a === null || a === "" || /[\x00-\x20#\/:<>?@\[\\\]^|%\x7f]/.test(a)) return null;
  var parts = a.split("."); if (parts.length > 1 && parts[parts.length - 1] === "") parts.pop();
  var last = parts[parts.length - 1];
  if (!/^[0-9]+$/.test(last) && !/^0x[0-9a-f]*$/i.test(last)) return a;
  if (parts.length > 4) return null;
  var nums = parts.map(ipv4Number), ip = 0;
  for (var i = 0; i < nums.length; i++) if (nums[i] === null || (i < nums.length - 1 && nums[i] > 255)) return null;
  var tail = nums.pop(); if (tail >= Math.pow(256, 4 - nums.length)) return null;
  for (var k = 0; k < nums.length; k++) ip += nums[k] * Math.pow(256, 3 - k);
  ip += tail;
  return [ip >>> 24, ip >>> 16 & 255, ip >>> 8 & 255, ip & 255].join(".");
}
function isDrive(s, normalized) { return s.length === 2 && /^[a-z]$/i.test(s[0]) && (s[1] === ":" || (!normalized && s[1] === "|")); }
function startsDrive(c, p) { return isDrive((c[p] || "") + (c[p + 1] || "")) && (c.length - p === 2 || "/\\?#".indexOf(c[p + 2]) >= 0); }
function shorten(u) { if (u.scheme === "file" && u.path.length === 1 && isDrive(u.path[0], true)) return; u.path.pop(); }
function isDot(s) { return s === "." || s.toLowerCase() === "%2e"; }
function isDotDot(s) { s = s.toLowerCase(); return s === ".." || s === ".%2e" || s === "%2e." || s === "%2e%2e"; }
function basicURL(input, base, url, state) {
  var s = String(input), over = state;
  if (!url) { url = { scheme: "", username: "", password: "", host: null, port: null, path: [], opaque: false, query: null, fragment: null }; s = s.replace(/^[\x00-\x20]+|[\x00-\x20]+$/g, ""); }
  var c = codes(s.replace(/[\t\n\r]/g, "")), buf = "", at = false, inside = false, seenPw = false;
  state = state || "schemeStart";
  for (var p = 0; p <= c.length; p++) {
    var ch = c[p], end = p === c.length;
    switch (state) {
    case "schemeStart":
      if (!end && /^[a-z]$/i.test(ch)) { buf += ch.toLowerCase(); state = "scheme"; }
      else if (!over) { state = "noScheme"; p--; } else return null;
      break;
    case "scheme":
      if (!end && /^[a-z0-9+\-.]$/i.test(ch)) buf += ch.toLowerCase();
      else if (ch === ":") {
        if (over) {
          if (special(url.scheme) !== special(buf)) return url;
          if ((url.username || url.password || url.port !== null) && buf === "file") return url;
          if (url.scheme === "file" && url.host === "") return url;
        }
        url.scheme = buf;
        if (over) { if (url.port === SPECIAL[buf]) url.port = null; return url; }
        buf = "";
        if (url.scheme === "file") state = "file";
        else if (special(url.scheme) && base && base.scheme === url.scheme) state = "specialRelativeOrAuthority";
        else if (special(url.scheme)) state = "specialSlashes";
        else if (c[p + 1] === "/") { state = "pathOrAuthority"; p++; }
        else { url.path = ""; url.opaque = true; state = "opaquePath"; }
      } else if (!over) { buf = ""; state = "noScheme"; p = -1; } else return null;
      break;
    case "noScheme":
      if (!base || (base.opaque && ch !== "#")) return null;
      if (base.opaque) { url.scheme = base.scheme; url.path = base.path; url.opaque = true; url.query = base.query; url.fragment = ""; state = "fragment"; }
      else { state = base.scheme === "file" ? "file" : "relative"; p--; }
      break;
    case "specialRelativeOrAuthority":
      if (ch === "/" && c[p + 1] === "/") { state = "specialIgnoreSlashes"; p++; } else { state = "relative"; p--; }
      break;
    case "pathOrAuthority":
      if (ch === "/") state = "authority"; else { state = "path"; p--; }
      break;
    case "relative":
      url.scheme = base.scheme;
      if (ch === "/") state = "relativeSlash";
      else if (special(url.scheme) && ch === "\\") state = "relativeSlash";
      else {
        url.username = base.username; url.password = base.password; url.host = base.host; url.port = base.port; url.path = base.path.slice(); url.query = base.query;
        if (ch === "?") { url.query = ""; state = "query"; }
        else if (ch === "#") { url.fragment = ""; state = "fragment"; }
        else if (!end) { url.query = null; shorten(url); state = "path"; p--; }
      }
      break;
    case "relativeSlash":
      if (special(url.scheme) && (ch === "/" || ch === "\\")) state = "specialIgnoreSlashes";
      else if (ch === "/") state = "authority";
      else { url.username = base.username; url.password = base.password; url.host = base.host; url.port = base.port; state = "path"; p--; }
      break;
    case "specialSlashes":
      state = "specialIgnoreSlashes";
      if (ch === "/" && c[p + 1] === "/") p++; else p--;
      break;
    case "specialIgnoreSlashes":
      if (ch !== "/" && ch !== "\\") { state = "authority"; p--; }
      break;
    case "authority":
      if (ch === "@") {
        if (at) buf = "%40" + buf;
        at = true;
        var cc = codes(buf);
        for (var i = 0; i < cc.length; i++) {
          if (cc[i] === ":" && !seenPw) { seenPw = true; continue; }
          if (seenPw) url.password += pct(cc[i], USERSET); else url.username += pct(cc[i], USERSET);
        }
        buf = "";
      } else if (end || ch === "/" || ch === "?" || ch === "#" || (special(url.scheme) && ch === "\\")) {
        if (at && buf === "") return null;
        p -= codes(buf).length + 1; buf = ""; state = "host";
      } else buf += ch;
      break;
    case "host": case "hostname":
      if (over && url.scheme === "file") { p--; state = "fileHost"; }
      else if (ch === ":" && !inside) {
        if (buf === "" || over === "hostname") return null;
        var h = parseHost(buf, !special(url.scheme)); if (h === null) return null;
        url.host = h; buf = ""; state = "port";
      } else if (end || ch === "/" || ch === "?" || ch === "#" || (special(url.scheme) && ch === "\\")) {
        p--;
        if (special(url.scheme) && buf === "") return null;
        if (over && buf === "" && (url.username || url.password || url.port !== null)) return null;
        var h2 = parseHost(buf, !special(url.scheme)); if (h2 === null) return null;
        url.host = h2; buf = ""; state = "pathStart";
        if (over) return url;
      } else { if (ch === "[") inside = true; if (ch === "]") inside = false; buf += ch; }
      break;
    case "port":
      if (!end && /^[0-9]$/.test(ch)) buf += ch;
      else if (end || ch === "/" || ch === "?" || ch === "#" || (special(url.scheme) && ch === "\\") || over) {
        if (buf !== "") {
          var port = parseInt(buf, 10); if (port > 65535) return null;
          url.port = port === SPECIAL[url.scheme] ? null : port; buf = "";
          if (over) return url;
        }
        if (over) return null;
        state = "pathStart"; p--;
      } else return null;
      break;
    case "file":
      url.scheme = "file"; url.host = "";
      if (ch === "/" || ch === "\\") state = "fileSlash";
      else if (base && base.scheme === "file") {
        url.host = base.host; url.path = base.path.slice(); url.query = base.query;
        if (ch === "?") { url.query = ""; state = "query"; }
        else if (ch === "#") { url.fragment = ""; state = "fragment"; }
        else if (!end) { url.query = null; if (!startsDrive(c, p)) shorten(url); else url.path = []; state = "path"; p--; }
      } else { state = "path"; p--; }
      break;
    case "fileSlash":
      if (ch === "/" || ch === "\\") state = "fileHost";
      else {
        if (base && base.scheme === "file") { url.host = base.host; if (!startsDrive(c, p) && base.path.length && isDrive(base.path[0], true)) url.path.push(base.path[0]); }
        state = "path"; p--;
      }
      break;
    case "fileHost":
      if (end || ch === "/" || ch === "\\" || ch === "?" || ch === "#") {
        p--;
        if (!over && isDrive(buf)) state = "path";
        else if (buf === "") { url.host = ""; if (over) return url; state = "pathStart"; }
        else {
          var fh = parseHost(buf, false); if (fh === null) return null;
          url.host = fh === "localhost" ? "" : fh; if (over) return url; buf = ""; state = "pathStart";
        }
      } else buf += ch;
      break;
    case "pathStart":
      if (special(url.scheme)) { state = "path"; if (ch !== "/" && ch !== "\\") p--; }
      else if (!over && ch === "?") { url.query = ""; state = "query"; }
      else if (!over && ch === "#") { url.fragment = ""; state = "fragment"; }
      else if (!end) { state = "path"; if (ch !== "/") p--; }
      else if (over && url.host === null) url.path.push("");
      break;
    case "path":
      var slash = ch === "/" || (special(url.scheme) && ch === "\\");
      if (end || slash || (!over && (ch === "?" || ch === "#"))) {
        if (isDotDot(buf)) { shorten(url); if (!slash) url.path.push(""); }
        else if (isDot(buf)) { if (!slash) url.path.push(""); }
        else { if (url.scheme === "file" && !url.path.length && isDrive(buf)) buf = buf[0] + ":"; url.path.push(buf); }
        buf = "";
        if (ch === "?") { url.query = ""; state = "query"; }
        if (ch === "#") { url.fragment = ""; state = "fragment"; }
      } else buf += pct(ch, PATHSET);
      break;
    case "opaquePath":
      if (ch === "?") { url.query = ""; state = "query"; }
      else if (ch === "#") { url.fragment = ""; state = "fragment"; }
      else if (ch === " ") url.path += c[p + 1] === "?" || c[p + 1] === "#" ? "%20" : " ";
      else if (!end) url.path += pct(ch, C0SET);
      break;
    case "query":
      if ((!over && ch === "#") || end) {
        url.query += encodeAll(buf, special(url.scheme) ? SQUERYSET : QUERYSET); buf = "";
        if (ch === "#") { url.fragment = ""; state = "fragment"; }
      } else buf += ch;
      break;
    case "fragment":
      if (!end) url.fragment += pct(ch, FRAGSET);
      break;
    }
  }
  return url;
}
function hostText(r) { return r.host === null ? "" : r.port === null ? r.host : r.host + ":" + r.port; }
function pathText(r) { return r.opaque ? r.path : r.path.map(function (s) { return "/" + s; }).join(""); }
function hrefText(r) {
  var s = r.scheme + ":";
  if (r.host !== null) { s += "//"; if (r.username || r.password) s += r.username + (r.password ? ":" + r.password : "") + "@"; s += hostText(r); }
  else if (!r.opaque && r.path.length > 1 && r.path[0] === "") s += "/.";
  return s + pathText(r) + (r.query === null ? "" : "?" + r.query) + (r.fragment === null ? "" : "#" + r.fragment);
}
function originText(r) {
  if (r.scheme === "blob") { var u = basicURL(pathText(r)); return u && /^(https?|file)$/.test(u.scheme) ? originText(u) : "null"; }
  return /^(https?|wss?|ftp)$/.test(r.scheme) ? r.scheme + "://" + hostText(r) : "null";
}
function formEncode(s) { var r = "", c = codes(s); for (var i = 0; i < c.length; i++) r += c[i] === " " ? "+" : pct(c[i], FORMSET); return r; }
function formDecode(s) { return pctDecode(s.replace(/\+/g, " ")); }
function usv(s) { return codes(String(s)).join(""); }
class URLSearchParams {
  constructor(init) {
    this._l = []; this._url = null;
    if (init === undefined || init === null) return;
    if (typeof init === "object" || typeof init === "function") {
      if (typeof init[Symbol.iterator] === "function") for (var p of init) { var q = Array.from(p); if (q.length !== 2) throw new TypeError("Failed to construct 'URLSearchParams': not a pair"); this._l.push([usv(q[0]), usv(q[1])]); }
      else for (var k of Object.keys(init)) { var name = usv(k), at = this._l.findIndex(function (e) { return e[0] === name; }); if (at < 0) this._l.push([name, usv(init[k])]); else this._l[at][1] = usv(init[k]); }
    } else { var s = String(init); this._parse(s[0] === "?" ? s.slice(1) : s); }
  }
  _parse(s) { this._l = []; for (var p of s.split("&")) { if (!p) continue; var i = p.indexOf("="); this._l.push(i < 0 ? [formDecode(p), ""] : [formDecode(p.slice(0, i)), formDecode(p.slice(i + 1))]); } }
  _changed() { if (this._url) { var s = this.toString(); this._url._r.query = s || null; } }
  append(k, v) { this._l.push([usv(k), usv(v)]); this._changed(); }
  delete(k, v) { k = usv(k); var any = v === undefined; if (!any) v = usv(v); this._l = this._l.filter(p => p[0] !== k || (!any && p[1] !== v)); this._changed(); }
  get(k) { k = usv(k); var p = this._l.find(p => p[0] === k); return p ? p[1] : null; }
  getAll(k) { k = usv(k); return this._l.filter(p => p[0] === k).map(p => p[1]); }
  has(k, v) { k = usv(k); var any = v === undefined; if (!any) v = usv(v); return this._l.some(p => p[0] === k && (any || p[1] === v)); }
  set(k, v) { k = usv(k); v = usv(v); var done = false; this._l = this._l.filter(p => { if (p[0] !== k) return true; if (done) return false; p[1] = v; return done = true; }); if (!done) this._l.push([k, v]); this._changed(); }
  sort() { this._l.sort((a, b) => a[0] < b[0] ? -1 : a[0] > b[0] ? 1 : 0); this._changed(); }
  forEach(f, t) { for (var i = 0; i < this._l.length; i++) f.call(t, this._l[i][1], this._l[i][0], this); }
  *entries() { for (var i = 0; i < this._l.length; i++) yield [this._l[i][0], this._l[i][1]]; }
  *keys() { for (var i = 0; i < this._l.length; i++) yield this._l[i][0]; }
  *values() { for (var i = 0; i < this._l.length; i++) yield this._l[i][1]; }
  [Symbol.iterator]() { return this.entries(); }
  get size() { return this._l.length; }
  toString() { return this._l.map(p => formEncode(p[0]) + "=" + formEncode(p[1])).join("&"); }
}
function invalidURL() { return new TypeError("Failed to construct 'URL': Invalid URL"); }
function parseFull(input, base) {
  var b = null;
  if (base !== undefined) { b = basicURL(String(base), null); if (!b) throw invalidURL(); }
  var r = basicURL(String(input), b); if (!r) throw invalidURL(); return r;
}
function setPart(u, v, state, prep) { var r = u._r, copy = Object.assign({}, r); if (!copy.opaque) copy.path = copy.path.slice(); if (prep) prep(copy); basicURL(v, null, copy, state); u._r = copy; }
function noCredentials(r) { return r.host === null || r.host === "" || r.scheme === "file"; }
class URL {
  constructor(input, base) { this._r = parseFull(input, base); this._params = null; }
  get href() { return hrefText(this._r); }
  set href(v) { var r = basicURL(String(v), null); if (!r) throw invalidURL(); this._r = r; if (this._params) this._params._parse(r.query || ""); }
  get origin() { return originText(this._r); }
  get protocol() { return this._r.scheme + ":"; }
  set protocol(v) { setPart(this, String(v) + ":", "schemeStart"); }
  get username() { return this._r.username; }
  set username(v) { if (!noCredentials(this._r)) this._r.username = encodeAll(String(v), USERSET); }
  get password() { return this._r.password; }
  set password(v) { if (!noCredentials(this._r)) this._r.password = encodeAll(String(v), USERSET); }
  get host() { return hostText(this._r); }
  set host(v) { if (!this._r.opaque) setPart(this, String(v), "host"); }
  get hostname() { return this._r.host === null ? "" : this._r.host; }
  set hostname(v) { if (!this._r.opaque) setPart(this, String(v), "hostname"); }
  get port() { return this._r.port === null ? "" : String(this._r.port); }
  set port(v) { if (noCredentials(this._r)) return; v = String(v); if (v === "") this._r.port = null; else setPart(this, v, "port"); }
  get pathname() { return pathText(this._r); }
  set pathname(v) { if (!this._r.opaque) setPart(this, String(v), "pathStart", function (r) { r.path = []; }); }
  get search() { return this._r.query ? "?" + this._r.query : ""; }
  set search(v) {
    v = String(v); if (v === "") this._r.query = null; else { if (v[0] === "?") v = v.slice(1); setPart(this, v, "query", function (r) { r.query = ""; }); }
    if (this._params) this._params._parse(this._r.query || "");
  }
  get searchParams() { if (!this._params) { this._params = new URLSearchParams(); this._params._parse(this._r.query || ""); this._params._url = this; } return this._params; }
  get hash() { return this._r.fragment ? "#" + this._r.fragment : ""; }
  set hash(v) { v = String(v); if (v === "") { this._r.fragment = null; return; } if (v[0] === "#") v = v.slice(1); setPart(this, v, "fragment", function (r) { r.fragment = ""; }); }
  toString() { return this.href; }
  toJSON() { return this.href; }
}
var blobs = new Map(), blobN = 0;
URL.createObjectURL = function (b) { var u = "blob:" + location.origin + "/" + (++blobN); blobs.set(u, b); return u; };
URL.revokeObjectURL = function (u) { blobs.delete(u); };
URL.canParse = function (u, b) { try { new URL(u, b); return true; } catch (e) { return false; } };
URL.parse = function (u, b) { try { return new URL(u, b); } catch (e) { return null; } };
global({ URL: URL, webkitURL: URL, URLSearchParams: URLSearchParams });

class Blob {
  constructor(parts, o) { var b = [], add = function (a) { for (var i = 0; i < a.length; i++) b.push(a[i]); }; for (var p of parts || []) { if (p instanceof Blob) add(p._b); else if (typeof p === "string") add(utf8(p)); else if (p && p.buffer) add(new Uint8Array(p.buffer, p.byteOffset, p.byteLength)); else if (p instanceof ArrayBuffer) add(new Uint8Array(p)); else add(utf8(String(p))); } this._b = b; this.type = o && o.type ? String(o.type).toLowerCase() : ""; }
  get size() { return this._b.length; }
  slice(a, z, t) { var r = new Blob([], { type: t }); r._b = this._b.slice(a, z); return r; }
  text() { return Promise.resolve(fromUtf8(this._b)); }
  arrayBuffer() { return Promise.resolve(new Uint8Array(this._b).buffer); }
}
class File extends Blob { constructor(p, n, o) { super(p, o); this.name = String(n); this.lastModified = (o && o.lastModified) || Date.now(); } }
class FileReader extends EventTarget {
  constructor() { super(); this.readyState = 0; this.result = null; this.error = null; }
  _done(v) { later(() => { this.result = v(); this.readyState = 2; this.dispatchEvent(new Event("load")); this.dispatchEvent(new Event("loadend")); }); this.readyState = 1; }
  readAsText(b) { this._done(() => fromUtf8(b._b)); }
  readAsArrayBuffer(b) { this._done(() => new Uint8Array(b._b).buffer); }
  readAsDataURL(b) { this._done(() => "data:" + b.type + ";base64," + btoa(String.fromCharCode(...b._b))); }
  readAsBinaryString(b) { this._done(() => String.fromCharCode(...b._b)); }
  abort() {}
}
class FormData {
  constructor(form) {
    this._l = [];
    if (form && form.elements) for (var i = 0; i < form.elements.length; i++) { var e = form.elements[i], n = e.name, t = (e.type || "").toLowerCase(); if (!n || e.disabled || t === "submit" || t === "button" || t === "reset" || t === "image" || t === "file") continue; if ((t === "checkbox" || t === "radio") && !e.checked) continue; if (t === "select-multiple") { for (var o of e.options) if (o.selected) this._l.push([n, o.value]); } else this._l.push([n, e.value]); }
  }
  append(k, v) { this._l.push([String(k), v instanceof Blob ? v : String(v)]); }
  delete(k) { this._l = this._l.filter(p => p[0] !== k); }
  get(k) { var p = this._l.find(p => p[0] === k); return p ? p[1] : null; }
  getAll(k) { return this._l.filter(p => p[0] === k).map(p => p[1]); }
  has(k) { return this._l.some(p => p[0] === k); }
  set(k, v) { this.delete(k); this.append(k, v); }
  forEach(f, t) { for (var p of this._l) f.call(t, p[1], p[0], this); }
  *entries() { yield* this._l.map(p => p.slice()); }
  *keys() { for (var p of this._l) yield p[0]; }
  *values() { for (var p of this._l) yield p[1]; }
  [Symbol.iterator]() { return this.entries(); }
}
global({ Blob: Blob, File: File, FileReader: FileReader, FormData: FormData });

function svgPath(p, d) {
  var t = String(d).match(/[a-zA-Z]|[-+]?(?:\d*\.\d+|\d+\.?)(?:[eE][-+]?\d+)?/g) || [], i = 0, c = "", x = 0, y = 0, sx = 0, sy = 0, px = 0, py = 0, last = "";
  var n = () => +t[i++];
  while (i < t.length) {
    if (/^[a-zA-Z]$/.test(t[i])) c = t[i++]; else if (!c) return;
    var u = c.toUpperCase(), r = c !== u, ox = r ? x : 0, oy = r ? y : 0;
    if (u === "Z") { p.closePath(); x = sx; y = sy; c = ""; }
    else if (u === "M") { x = ox + n(); y = oy + n(); p.moveTo(x, y); sx = x; sy = y; c = r ? "l" : "L"; }
    else if (u === "L") { x = ox + n(); y = oy + n(); p.lineTo(x, y); }
    else if (u === "H") { x = ox + n(); p.lineTo(x, y); }
    else if (u === "V") { y = oy + n(); p.lineTo(x, y); }
    else if (u === "C" || u === "S") { var x1, y1; if (u === "C") { x1 = ox + n(); y1 = oy + n(); } else { x1 = /[CS]/.test(last) ? 2 * x - px : x; y1 = /[CS]/.test(last) ? 2 * y - py : y; }
      px = ox + n(); py = oy + n(); var ex = ox + n(), ey = oy + n(); p.bezierCurveTo(x1, y1, px, py, ex, ey); x = ex; y = ey; }
    else if (u === "Q" || u === "T") { if (u === "Q") { px = ox + n(); py = oy + n(); } else { px = /[QT]/.test(last) ? 2 * x - px : x; py = /[QT]/.test(last) ? 2 * y - py : y; }
      var qx = ox + n(), qy = oy + n(); p.quadraticCurveTo(px, py, qx, qy); x = qx; y = qy; }
    else if (u === "A") { var rx = Math.abs(n()), ry = Math.abs(n()), ph = n() * Math.PI / 180, large = n(), sweep = n(), ax = ox + n(), ay = oy + n();
      if (rx && ry) { var cs = Math.cos(ph), sn = Math.sin(ph), dx = (x - ax) / 2, dy = (y - ay) / 2, a = cs * dx + sn * dy, b = -sn * dx + cs * dy, l = a * a / (rx * rx) + b * b / (ry * ry);
        if (l > 1) { rx *= Math.sqrt(l); ry *= Math.sqrt(l); }
        var num = rx * rx * ry * ry - rx * rx * b * b - ry * ry * a * a, k = (large === sweep ? -1 : 1) * Math.sqrt(Math.max(0, num / (rx * rx * b * b + ry * ry * a * a) || 0));
        var cxp = k * rx * b / ry, cyp = -k * ry * a / rx, cx = cs * cxp - sn * cyp + (x + ax) / 2, cy = sn * cxp + cs * cyp + (y + ay) / 2;
        var a0 = Math.atan2((b - cyp) / ry, (a - cxp) / rx), a1 = Math.atan2((-b - cyp) / ry, (-a - cxp) / rx);
        p.ellipse(cx, cy, rx, ry, ph, a0, a1, !sweep); } else p.lineTo(ax, ay);
      x = ax; y = ay; }
    else return;
    last = u;
  }
}
class Path2D {
  constructor(src) { this._ops = []; if (src instanceof Path2D) this._ops = src._ops.slice(); else if (src !== undefined) svgPath(this, src); }
  _play(ctx) { for (var o of this._ops) o[0] === "path" ? this._sub(ctx, o[1], o[2]) : ctx[o[0]](...o[1]); }
  _sub(ctx, path, m) { ctx.save(); if (m) ctx.transform(m.a ?? 1, m.b || 0, m.c || 0, m.d ?? 1, m.e || 0, m.f || 0); path._play(ctx); ctx.restore(); }
  addPath(path, m) { this._ops.push(["path", path, m]); }
}
for (let k of ["moveTo", "lineTo", "quadraticCurveTo", "bezierCurveTo", "arc", "arcTo", "ellipse", "rect", "roundRect", "closePath"]) Path2D.prototype[k] = function (...a) { this._ops.push([k, a]); };
function newCanvas(w, h) { var c = document.createElement("canvas"); c.width = w; c.height = h; return c; }
class OffscreenCanvas {
  constructor(w, h) { this._canvas = newCanvas(w, h); }
  get width() { return this._canvas.width; } set width(v) { this._canvas.width = v; }
  get height() { return this._canvas.height; } set height(v) { this._canvas.height = v; }
  getContext(t, o) { return this._canvas.getContext(t, o); }
  convertToBlob() { return new Promise((res, rej) => { try { res(dataBlob(this._canvas.toDataURL())); } catch (e) { rej(e); } }); }
  transferToImageBitmap() { return bitmap(this._canvas, 0, 0, this.width, this.height); }
}
function dataBlob(u) { var i = u.indexOf(","); var s = atob(u.slice(i + 1)); var b = new Blob([], { type: u.slice(5, u.indexOf(";")) }); b._b = []; for (var k = 0; k < s.length; k++) b._b.push(s.charCodeAt(k)); return b; }
function bitmap(src, x, y, w, h) { var c = newCanvas(w, h), g = c.getContext("2d"); g.drawImage(src, x, y, w, h, 0, 0, w, h); return { _canvas: c, width: w, height: h, close() { c.width = c.height = 0; } }; }
function createImageBitmap(src, x, y, w, h) {
  return new Promise((res, rej) => {
    try {
      if (src && src.data && src.width) { var c = newCanvas(src.width, src.height); c.getContext("2d").putImageData(src, 0, 0); src = c; }
      var go = img => { var sw = img.naturalWidth || img.width, sh = img.naturalHeight || img.height; res(bitmap(img, x || 0, y || 0, w || sw, h || sh)); };
      if (src instanceof Blob) { var im = document.createElement("img"), s = ""; for (var v of src._b) s += String.fromCharCode(v); im.onload = () => go(im); im.onerror = () => rej(new Error("decode failed")); im.src = "data:" + (src.type || "image/png") + ";base64," + btoa(s); }
      else go(src);
    } catch (e) { rej(e); }
  });
}
if (typeof HTMLElement === "function") Object.defineProperty(HTMLElement.prototype, "toBlob", { configurable: true, writable: true, value: function (cb, type, q) { if (!this.getContext) throw new TypeError("toBlob is only available on canvas"); var u = this.toDataURL(type, q); setTimeout(() => cb(u.length > 6 ? dataBlob(u) : null), 0); } });
global({ Path2D: Path2D, OffscreenCanvas: OffscreenCanvas, createImageBitmap: createImageBitmap });

function abortError() { var e = new Error("The operation was aborted."); e.name = "AbortError"; return e; }
class AbortSignal extends EventTarget {
  constructor() { super(); this.aborted = false; this.reason = undefined; this.onabort = null; }
  throwIfAborted() { if (this.aborted) throw this.reason; }
  _abort(r) { if (this.aborted) return; this.aborted = true; this.reason = r === undefined ? abortError() : r; this.dispatchEvent(new Event("abort")); }
  static abort(r) { var s = new AbortSignal(); s._abort(r); return s; }
  static timeout(ms) { var s = new AbortSignal(); setTimeout(() => { s._abort(new DOMException("signal timed out", "TimeoutError")); }, ms); return s; }
  static any(l) { var s = new AbortSignal(); for (var x of l) { if (x.aborted) { s._abort(x.reason); break; } x.addEventListener("abort", function () { s._abort(this.reason); }); } return s; }
}
class AbortController { constructor() { this.signal = new AbortSignal(); } abort(r) { this.signal._abort(r); } }
var TOKEN = /^[!#$%&'*+\-.^_`|~0-9A-Za-z]+$/;
var FORBIDDEN = /^(accept-charset|accept-encoding|access-control-request-headers|access-control-request-method|connection|content-length|cookie|cookie2|date|dnt|expect|host|keep-alive|origin|referer|set-cookie|te|trailer|transfer-encoding|upgrade|via|proxy-.*|sec-.*)$/i;
function forbiddenHeader(name, value) {
  if (FORBIDDEN.test(name)) return true;
  return /^x-(http-method|http-method-override|method-override)$/i.test(name) && value.split(",").some(function (m) { return /^\s*(connect|trace|track)\s*$/i.test(m); });
}
function byteString(s) { s = String(s); if (/[^\x00-\xff]/.test(s)) throw new TypeError("Invalid character in header"); return s; }
function headerName(n) { n = byteString(n); if (!TOKEN.test(n)) throw new TypeError("Invalid header name"); return n.toLowerCase(); }
function headerValue(v) { v = byteString(v).replace(/^[\t\n\r ]+|[\t\n\r ]+$/g, ""); if (/[\0\r\n]/.test(v)) throw new TypeError("Invalid header value"); return v; }
function noCorsSafe(name, value) {
  if (name === "content-type") return /^\s*(application\/x-www-form-urlencoded|multipart\/form-data|text\/plain)\s*(;|$)/i.test(value) && value.length <= 128;
  return (name === "accept" || name === "accept-language" || name === "content-language") && value.length <= 128 && !(name === "accept" ? /[\x00-\x08\x10-\x1f"():<>?@\[\\\]{}\x7f]/ : /[^0-9A-Za-z *,\-.;=]/).test(value);
}
class Headers {
  constructor(init) {
    this._l = []; this._guard = "none";
    if (init !== undefined) this._fill(init);
  }
  _fill(init) {
    if (init === null || typeof init !== "object" && typeof init !== "function") throw new TypeError("Failed to construct 'Headers'");
    if (typeof init[Symbol.iterator] === "function") {
      for (var p of init) { if (p === null || typeof p !== "object" && typeof p !== "function") throw new TypeError("not a header pair"); var q = Array.from(p); if (q.length !== 2) throw new TypeError("not a header pair"); this.append(q[0], q[1]); }
    } else {
      var keys = Reflect.ownKeys(init);
      for (var i = 0; i < keys.length; i++) { var dsc = Object.getOwnPropertyDescriptor(init, keys[i]); if (!dsc || !dsc.enumerable) continue; var k = byteString(keys[i]); this.append(k, byteString(init[keys[i]])); }
    }
  }
  _allowed(name, value) {
    if (this._guard === "immutable") throw new TypeError("Headers are immutable");
    if (this._guard === "request" || this._guard === "request-no-cors") { if (forbiddenHeader(name, value)) return false; }
    if (this._guard === "response" && (name === "set-cookie" || name === "set-cookie2")) return false;
    return true;
  }
  _find(name) { return this._l.filter(function (e) { return e[0] === name; }).map(function (e) { return e[1]; }); }
  append(k, v) {
    if (arguments.length < 2) throw new TypeError("2 arguments required");
    k = headerName(k); v = headerValue(v); if (!this._allowed(k, v)) return;
    if (this._guard === "request-no-cors") { var all = this._find(k); all.push(v); if (!noCorsSafe(k, all.join(", "))) return; }
    this._l.push([k, v]);
  }
  set(k, v) {
    if (arguments.length < 2) throw new TypeError("2 arguments required");
    k = headerName(k); v = headerValue(v); if (!this._allowed(k, v) || this._guard === "request-no-cors" && !noCorsSafe(k, v)) return;
    var i = this._l.findIndex(function (e) { return e[0] === k; });
    if (i < 0) this._l.push([k, v]); else { this._l[i][1] = v; this._l = this._l.filter(function (e, j) { return j <= i || e[0] !== k; }); }
  }
  delete(k) {
    k = headerName(k); if (!this._allowed(k, "")) return;
    if (this._guard === "request-no-cors" && !/^(accept|accept-language|content-language|content-type|range)$/.test(k)) return;
    this._l = this._l.filter(function (e) { return e[0] !== k; });
  }
  get(k) { var all = this._find(headerName(k)); return all.length ? all.join(", ") : null; }
  has(k) { return this._find(headerName(k)).length > 0; }
  getSetCookie() { return this._find("set-cookie"); }
  _sorted() {
    var names = Array.from(new Set(this._l.map(function (e) { return e[0]; }))).sort(), r = [];
    for (var n of names) { if (n === "set-cookie") for (var v of this._find(n)) r.push([n, v]); else r.push([n, this._find(n).join(", ")]); }
    return r;
  }
  forEach(f, t) { if (typeof f !== "function") throw new TypeError("not a function"); for (var i = 0; ; i++) { var l = this._sorted(); if (i >= l.length) return; f.call(t, l[i][1], l[i][0], this); } }
  *entries() { for (var i = 0; ; i++) { var l = this._sorted(); if (i >= l.length) return; yield l[i]; } }
  *keys() { for (var e of this.entries()) yield e[0]; }
  *values() { for (var e of this.entries()) yield e[1]; }
}
Headers.prototype[Symbol.iterator] = Headers.prototype.entries;
function guarded(init, guard) { var h = new Headers(); h._guard = guard === "immutable" ? "none" : guard; if (init !== undefined) h._fill(init); h._guard = guard; return h; }

function multipart(form) {
  var b = "----parallax" + Math.floor(Math.random() * 1e12).toString(36), out = [];
  var esc = function (s) { return s.replace(/\r/g, "%0D").replace(/\n/g, "%0A").replace(/"/g, "%22"); }, lines = function (s) { return s.replace(/\r\n|\r|\n/g, "\r\n"); };
  var add = function (s) { var u = utf8(s); for (var i = 0; i < u.length; i++) out.push(u[i]); };
  for (var p of form) {
    add("--" + b + "\r\nContent-Disposition: form-data; name=\"" + esc(lines(p[0])) + "\"");
    if (p[1] instanceof Blob) { add("; filename=\"" + esc(p[1].name === undefined ? "blob" : p[1].name) + "\"\r\nContent-Type: " + (p[1].type || "application/octet-stream") + "\r\n\r\n"); for (var i = 0; i < p[1]._b.length; i++) out.push(p[1]._b[i]); add("\r\n"); }
    else add("\r\n\r\n" + lines(p[1]) + "\r\n");
  }
  add("--" + b + "--\r\n");
  return { bytes: new Uint8Array(out), boundary: b };
}
function parseForm(bytes, type) {
  var f = new FormData();
  if (/^\s*application\/x-www-form-urlencoded\s*(;|$)/i.test(type)) { for (var p of new URLSearchParams(fromUtf8(bytes))) f.append(p[0], p[1]); return f; }
  var m = /^\s*multipart\/form-data\s*;.*?boundary=(?:"([^"]*)"|([^;]*))/i.exec(type); if (!m) throw new TypeError("Failed to parse the body as FormData");
  var mark = "--" + (m[1] !== undefined ? m[1] : m[2].trim());
  var text = ""; for (var i = 0; i < bytes.length; i += 4096) text += String.fromCharCode.apply(null, bytes.subarray(i, i + 4096));
  var parts = text.split(mark); if (parts.length < 2) throw new TypeError("Failed to parse the body as FormData");
  var decode = function (s) { var u = new Uint8Array(s.length); for (var i = 0; i < s.length; i++) u[i] = s.charCodeAt(i); return fromUtf8(u); };
  for (var k = 1; k < parts.length; k++) {
    var part = parts[k]; if (part.slice(0, 2) === "--") return f;
    var end = part.indexOf("\r\n\r\n"); if (part.slice(0, 2) !== "\r\n" || end < 0 || part.slice(-2) !== "\r\n") break;
    var head = decode(part.slice(2, end)), value = part.slice(end + 4, -2), name = /content-disposition:[^\r\n]*?;\s*name="([^"]*)"/i.exec(head); if (!name) break;
    var file = /content-disposition:[^\r\n]*?;\s*filename="([^"]*)"/i.exec(head), ct = /content-type:\s*([^\r\n]*)/i.exec(head);
    var back = function (s) { return s.replace(/%0D/gi, "\r").replace(/%0A/gi, "\n").replace(/%22/g, "\""); };
    if (file) { var u = new Uint8Array(value.length); for (var j = 0; j < value.length; j++) u[j] = value.charCodeAt(j); f.append(back(name[1]), new File([u], back(file[1]), { type: ct ? ct[1] : "text/plain" })); }
    else f.append(back(name[1]), decode(value));
  }
  throw new TypeError("Failed to parse the body as FormData");
}
class Body {
  _init(body, headers) {
    this._used = false; this._stream = null; this._bytes = null; this._body = null;
    var type = null;
    if (body === undefined || body === null) return;
    if (typeof body === "string") { this._body = body; type = "text/plain;charset=UTF-8"; }
    else if (body instanceof URLSearchParams) { this._body = body.toString(); type = "application/x-www-form-urlencoded;charset=UTF-8"; }
    else if (body instanceof FormData) { var m = multipart(body); this._bytes = m.bytes; type = "multipart/form-data; boundary=" + m.boundary; }
    else if (body instanceof Blob) { this._bytes = new Uint8Array(body._b); type = body.type || null; }
    else if (body instanceof ArrayBuffer) this._bytes = new Uint8Array(body.slice(0));
    else if (ArrayBuffer.isView(body)) this._bytes = new Uint8Array(body.buffer.slice(body.byteOffset, body.byteOffset + body.byteLength));
    else if (g.ReadableStream && body instanceof g.ReadableStream) { if (body.locked || body._disturbed) throw new TypeError("The stream is already in use"); this._stream = body; }
    else { this._body = String(body); type = "text/plain;charset=UTF-8"; }
    if (type !== null && !headers.has("content-type")) headers.append("content-type", type);
  }
  _isNull() { return this._body === null && this._bytes === null && this._stream === null; }
  get bodyUsed() { return this._used || !!(this._stream && this._stream._disturbed); }
  _unusable() { return this.bodyUsed || !!(this._stream && this._stream.locked); }
  _raw() { return this._bytes ? this._bytes.slice() : new Uint8Array(utf8(this._body === null ? "" : this._body)); }
  _consume() {
    if (this._unusable()) return Promise.reject(new TypeError("Body has already been used"));
    if (this._isNull()) return Promise.resolve(new Uint8Array(0));
    this._used = true;
    if (!this._stream) return Promise.resolve(this._raw());
    var reader = this._stream.getReader(), got = [];
    var step = function () { return reader.read().then(function (r) {
      if (r.done) { var n = 0, i = 0; got.forEach(function (c) { n += c.length; }); var all = new Uint8Array(n); got.forEach(function (c) { all.set(c, i); i += c.length; }); return all; }
      if (!(r.value instanceof Uint8Array)) throw new TypeError("The stream did not give a Uint8Array");
      got.push(r.value); return step();
    }); };
    return step();
  }
  text() { return this._consume().then(fromUtf8); }
  json() { return this._consume().then(function (b) { return JSON.parse(fromUtf8(b)); }); }
  arrayBuffer() { return this._consume().then(function (b) { return b.buffer; }); }
  bytes() { return this._consume(); }
  blob() { var type = this.headers.get("content-type") || ""; return this._consume().then(function (b) { return new Blob([b], { type: type }); }); }
  formData() { var type = this.headers.get("content-type") || ""; return this._consume().then(function (b) { return parseForm(b, type); }); }
  get body() {
    if (this._isNull()) return null;
    if (!this._stream) {
      var bytes = this._raw(), used = this._used;
      this._stream = new g.ReadableStream({ start: function (c) { if (bytes.length) c.enqueue(bytes); c.close(); } });
      if (used) { this._stream._disturbed = true; }
    } else if (this._used) this._stream._disturbed = true;
    return this._stream;
  }
  _copy(from) {
    this._used = false; this._body = from._body; this._bytes = from._bytes; this._stream = null;
    if (from._stream) { var two = from._stream.tee(); from._stream = two[0]; this._stream = two[1]; }
  }
}
var METHOD = /^(DELETE|GET|HEAD|OPTIONS|POST|PUT)$/i;
function choice(v, list, name) { v = String(v); if (list.indexOf(v) < 0) throw new TypeError("Invalid " + name); return v; }
function getters(C, names) { names.forEach(function (n) { Object.defineProperty(C.prototype, n, { configurable: true, enumerable: true, get: function () { return this["_" + n]; } }); }); }
class Request extends Body {
  constructor(input, o) {
    super();
    if (!arguments.length) throw new TypeError("1 argument required");
    o = o === undefined || o === null ? {} : o;
    var from = input instanceof Request ? input : null;
    if (from) this._url = from.url;
    else { var u = new URL(String(input), d.baseURI || location.href); if (u.username || u.password) throw new TypeError("The URL holds credentials"); this._url = u.href; }
    if (o.window !== undefined && o.window !== null) throw new TypeError("window can only be null");
    var method = from ? from.method : "GET";
    if (o.method !== undefined) { method = String(o.method); if (!TOKEN.test(method) || /^(connect|trace|track)$/i.test(method)) throw new TypeError("'" + method + "' is not an allowed method"); if (METHOD.test(method)) method = method.toUpperCase(); }
    this._method = method;
    this._mode = o.mode !== undefined ? choice(o.mode, ["same-origin", "no-cors", "cors"], "mode") : from ? from.mode : "cors";
    this._credentials = o.credentials !== undefined ? choice(o.credentials, ["omit", "same-origin", "include"], "credentials") : from ? from.credentials : "same-origin";
    this._cache = o.cache !== undefined ? choice(o.cache, ["default", "no-store", "reload", "no-cache", "force-cache", "only-if-cached"], "cache") : from ? from.cache : "default";
    if (this._cache === "only-if-cached" && this._mode !== "same-origin") throw new TypeError("only-if-cached needs same-origin");
    this._redirect = o.redirect !== undefined ? choice(o.redirect, ["follow", "error", "manual"], "redirect") : from ? from.redirect : "follow";
    this._referrer = from ? from.referrer : "about:client";
    if (o.referrer !== undefined) { if (o.referrer === "") this._referrer = ""; else { var r = new URL(String(o.referrer), d.baseURI || location.href); this._referrer = r.href === "about:client" || r.origin !== new URL(location.href).origin ? "about:client" : r.href; } }
    this._referrerPolicy = o.referrerPolicy !== undefined ? choice(o.referrerPolicy, ["", "no-referrer", "no-referrer-when-downgrade", "same-origin", "origin", "strict-origin", "origin-when-cross-origin", "strict-origin-when-cross-origin", "unsafe-url"], "referrerPolicy") : from ? from.referrerPolicy : "";
    this._integrity = o.integrity !== undefined ? String(o.integrity) : from ? from.integrity : "";
    this._keepalive = o.keepalive !== undefined ? !!o.keepalive : !!(from && from.keepalive);
    var signal = o.signal !== undefined ? o.signal : from ? from.signal : null;
    if (signal !== null && signal !== undefined && !(signal instanceof AbortSignal)) throw new TypeError("signal is not an AbortSignal");
    this._signal = new AbortSignal();
    if (signal) { var own = this._signal; var follow = function () { own._abort(signal.reason); }; if (signal.aborted) follow(); else signal.addEventListener("abort", follow); }
    if (this._mode === "no-cors" && !/^(GET|HEAD|POST)$/.test(method)) throw new TypeError("method not allowed in no-cors mode");
    var guard = this._mode === "no-cors" ? "request-no-cors" : "request";
    var headers = o.headers !== undefined ? o.headers : from ? from.headers : undefined;
    this._headers = guarded(headers, guard);
    var body = o.body !== undefined ? o.body : null;
    if ((body !== null || from && !from._isNull()) && (method === "GET" || method === "HEAD")) throw new TypeError("a GET or HEAD request cannot have a body");
    if (body === null && from && !from._isNull()) {
      if (from._unusable()) throw new TypeError("The body of the request has already been used");
      this._used = false; this._body = from._body; this._bytes = from._bytes; this._stream = from._stream; from._used = true;
    } else this._init(body, this._headers);
    this._duplex = "half";
  }
  get isReloadNavigation() { return false; }
  get isHistoryNavigation() { return false; }
  get destination() { return ""; }
  clone() { if (this._unusable()) throw new TypeError("Body has already been used"); var r = new Request(this.url); Object.keys(this).forEach(function (k) { r[k] = this[k]; }, this); r._headers = guarded(this.headers, this.headers._guard); r._copy(this); return r; }
}
getters(Request, ["url", "method", "headers", "mode", "credentials", "cache", "redirect", "referrer", "referrerPolicy", "integrity", "keepalive", "signal", "duplex"]);
var NULL_BODY = [101, 103, 204, 205, 304];
class Response extends Body {
  constructor(body, o) {
    super(); o = o === undefined || o === null ? {} : o;
    var status = o.status === undefined ? 200 : Number(o.status) & 0xffff, text = o.statusText === undefined ? "" : String(o.statusText);
    if (status < 200 || status > 599) throw new RangeError("Invalid status code");
    if (/[^\t\x20-\x7e\x80-\xff]/.test(text)) throw new TypeError("Invalid statusText");
    this._status = status; this._statusText = text; this._url = ""; this._type = "default"; this._redirected = false; this._headers = guarded(o.headers, "response");
    if (body !== undefined && body !== null && NULL_BODY.indexOf(status) >= 0) throw new TypeError("A response with this status cannot have a body");
    this._init(body, this._headers);
  }
  get ok() { return this.status >= 200 && this.status < 300; }
  clone() {
    if (this._unusable()) throw new TypeError("Body has already been used");
    var r = new Response(); r._status = this._status; r._statusText = this._statusText; r._url = this._url; r._type = this._type; r._redirected = this._redirected; r._headers = guarded(this.headers, this.headers._guard); r._copy(this); return r;
  }
  static json(v, o) {
    var s = JSON.stringify(v); if (s === undefined) throw new TypeError("The value cannot be made into JSON");
    var given = new Headers(o && o.headers !== undefined ? o.headers : []), r = new Response(s, o); if (!given.has("content-type")) r.headers.set("content-type", "application/json"); return r;
  }
  static error() { var r = new Response(); r._status = 0; r._type = "error"; r._headers._guard = "immutable"; return r; }
  static redirect(u, s) {
    var url = new URL(String(u), d.baseURI || location.href).href; s = s === undefined ? 302 : Number(s);
    if ([301, 302, 303, 307, 308].indexOf(s) < 0) throw new RangeError("Invalid redirect status");
    var r = new Response(null, { status: s, headers: { location: url } }); r._headers._guard = "immutable"; return r;
  }
}
getters(Response, ["status", "statusText", "url", "type", "redirected", "headers"]);
function fetch(input, o) {
  return new Promise(function (resolve, reject) {
    var req = new Request(input, o), x;
    if (req.signal.aborted) return reject(req.signal.reason);
    if (req.url.slice(0, 5) === "blob:") {
      var bl = blobs.get(req.url); if (!bl || req.method !== "GET") return reject(new TypeError("Failed to fetch"));
      var rb = new Response(new Uint8Array(bl._b), { headers: { "content-type": bl.type } }); rb._url = req.url; rb._type = "basic"; return resolve(rb);
    }
    var send = function (body) {
      x = new XMLHttpRequest();
      x.open(req.method, req.url, true);
      if (req.credentials === "include") x.withCredentials = true;
      x.responseType = "arraybuffer";
      for (var h of req.headers) try { x.setRequestHeader(h[0], h[1]); } catch (e) {}
      x.onreadystatechange = function () {
        if (x.readyState !== 4) return;
        if (!x.status) return reject(req.signal.aborted ? req.signal.reason : new TypeError("Failed to fetch"));
        var hs = new Headers();
        for (var line of String(x.getAllResponseHeaders() || "").split("\r\n")) { var i = line.indexOf(":"); if (i > 0) try { hs.append(line.slice(0, i), line.slice(i + 1)); } catch (e) {} }
        var status = x.status, nobody = req.method === "HEAD" || NULL_BODY.indexOf(status) >= 0;
        var r = new Response(); r._init(nobody ? null : new Uint8Array(x.response || 0), hs); r._status = status; r._statusText = x.statusText; r._headers = hs; hs._guard = "immutable";
        r._url = (x.responseURL || req.url).split("#")[0]; r._type = "basic"; r._redirected = r._url !== req.url.split("#")[0];
        resolve(r);
      };
      req.signal.addEventListener("abort", function () { x.abort(); reject(req.signal.reason); });
      try { x.send(body); } catch (e) { reject(new TypeError("Failed to fetch")); }
    };
    if (req._stream) req._consume().then(send, reject); else send(req._bytes || req._body);
  });
}
(function () {
  var XP = g.XMLHttpRequest && g.XMLHttpRequest.prototype; if (!XP || !XP.open) return;
  var open = XP.open, header = XP.setRequestHeader, opened = new WeakSet();
  var syntax = function (m) { return new DOMException(m, "SyntaxError"); };
  var checked = {
    open: function (method, url, async) {
      if (arguments.length < 2) throw new TypeError("2 arguments required");
      method = String(method); if (!TOKEN.test(method)) throw syntax("Invalid method");
      if (/^(connect|trace|track)$/i.test(method)) throw new DOMException("Method not allowed", "SecurityError");
      if (METHOD.test(method)) method = method.toUpperCase();
      try { new URL(String(url), d.baseURI || location.href); } catch (e) { throw syntax("Invalid URL"); }
      var r = arguments.length < 3 ? open.call(this, method, url) : open.call(this, method, url, async); opened.add(this); return r;
    },
    setRequestHeader: function (name, value) {
      if (arguments.length < 2) throw new TypeError("2 arguments required");
      if (this.readyState !== 1 || !opened.has(this)) throw new DOMException("Request is not open", "InvalidStateError");
      name = byteString(name); value = byteString(value).replace(/^[\t\n\r ]+|[\t\n\r ]+$/g, "");
      if (!TOKEN.test(name) || /[\0\r\n]/.test(value)) throw syntax("Invalid header");
      if (forbiddenHeader(name, value)) return;
      return header.call(this, name, value);
    }
  };
  Object.keys(checked).forEach(function (k) { Object.defineProperty(XP, k, { value: checked[k], writable: true, configurable: true }); });
})();
global({ AbortController: AbortController, AbortSignal: AbortSignal, Headers: Headers, Request: Request, Response: Response, fetch: fetch });

class MessagePort extends EventTarget {
  postMessage(data) { var o = this._other; if (!o || o._closed) return; later(() => { var e = new MessageEvent("message", { data: data, ports: [] }); o.dispatchEvent(e); }); }
  start() {} close() { this._closed = true; }
}
class MessageChannel { constructor() { this.port1 = new MessagePort(); this.port2 = new MessagePort(); this.port1._other = this.port2; this.port2._other = this.port1; } }
class BroadcastChannel extends EventTarget { constructor(n) { super(); this.name = n; } postMessage() {} close() {} }
class WebSocket extends EventTarget {
  constructor(url) { super(); this.url = String(url); this.readyState = 0; this.bufferedAmount = 0; later(() => { this.readyState = 3; this.dispatchEvent(new Event("error")); this.dispatchEvent(new CloseEvent("close", { code: 1006, reason: "", wasClean: false })); }); }
  send() {} close() { this.readyState = 3; }
}
WebSocket.CONNECTING = 0; WebSocket.OPEN = 1; WebSocket.CLOSING = 2; WebSocket.CLOSED = 3;
class Worker extends EventTarget {
  constructor(url, o) {
    super(); var w = this, scope = new EventTarget(), dead = false, src = String(url);
    var fail = function (m) { later(function () { var e = new Event("error"); e.message = String(m); w.dispatchEvent(e); }); };
    var load = function (u) {
      u = String(u);
      if (u.slice(0, 5) === "blob:") { var bl = blobs.get(u); if (!bl) throw new Error("Failed to load worker script"); return new TextDecoder().decode(new Uint8Array(bl._b)); }
      if (!sameOrigin(u)) throw new DOMException("Script at '" + u + "' cannot be accessed from origin '" + g.location.origin + "'.", "SecurityError");
      var x = new XMLHttpRequest(); x.open("GET", u, false); x.send(); if (x.status < 200 || x.status >= 300) throw new Error("Failed to load worker script"); return x.responseText;
    };
    var run = function (code) { new Function("self", "importScripts", "close", "postMessage", "addEventListener", "removeEventListener", "var onmessage; var onerror;\n" + code + "\n;self.__om = function () { return typeof onmessage === \"function\" ? onmessage : null; };").call(scope, scope, scope.importScripts, scope.close, scope.postMessage, function (t, f, op) { scope.addEventListener(t, f, op); }, function (t, f) { scope.removeEventListener(t, f); }); };
    scope.self = scope; scope.close = function () { dead = true; }; scope.name = o && o.name ? String(o.name) : "";
    scope.postMessage = function (m, t) { if (dead) return; var d = Array.isArray(t) && t.length || t && t.transfer ? m : structuredClone(m); later(function () { if (dead) return; var e = new MessageEvent("message", { data: d }); w.dispatchEvent(e); }); };
    scope.importScripts = function () { for (var i = 0; i < arguments.length; i++) run(load(arguments[i])); };
    this._post = function (m, t) { if (dead) return; var d = Array.isArray(t) && t.length || t && t.transfer ? m : structuredClone(m); later(function () { if (dead) return; var h = scope.__om && scope.__om(); if (h && !scope.onmessage) scope.onmessage = h; scope.dispatchEvent(new MessageEvent("message", { data: d })); }); };
    this._kill = function () { dead = true; };
    try { run(load(src)); } catch (e) { fail(e && e.message || e); }
  }
  postMessage(m, t) { this._post(m, t); }
  terminate() { this._kill(); }
}
class Notification extends EventTarget { static requestPermission() { return Promise.resolve("denied"); } }
Notification.permission = "denied";
global({ MessageChannel: MessageChannel, MessagePort: MessagePort, BroadcastChannel: BroadcastChannel, WebSocket: WebSocket, Worker: Worker, Notification: Notification });

function kind(name, test) { if (name in g) return; var F = function () { throw new TypeError("Illegal constructor"); }; Object.defineProperty(F, Symbol.hasInstance, { value: v => typeof v === "object" && v !== null && test(v) }); var o = {}; o[name] = F; global(o); }
kind("Text", v => v.nodeType === 3); kind("Comment", v => v.nodeType === 8); kind("DocumentFragment", v => v.nodeType === 11); kind("ShadowRoot", v => false);
kind("NodeList", v => typeof v.item === "function" && !v.nodeType); kind("HTMLCollection", v => typeof v.namedItem === "function");
kind("DOMTokenList", v => typeof v.toggle === "function" && typeof v.contains === "function" && !v.nodeType);
kind("SVGElement", v => v.namespaceURI === "http://www.w3.org/2000/svg"); kind("SVGSVGElement", v => v.localName === "svg");
kind("CSSStyleDeclaration", v => typeof v.setProperty === "function");
kind("HTMLTemplateElement", v => v.localName === "template"); kind("HTMLMediaElement", v => v.localName === "video" || v.localName === "audio");
kind("HTMLVideoElement", v => v.localName === "video"); kind("HTMLAudioElement", v => v.localName === "audio"); kind("HTMLCanvasElement", v => v.localName === "canvas");
kind("HTMLSlotElement", v => v.localName === "slot");
[["Dialog", "dialog"], ["Head", "head"], ["Html", "html"], ["Link", "link"], ["Meta", "meta"], ["Style", "style"], ["Title", "title"], ["UList", "ul"], ["OList", "ol"], ["LI", "li"], ["Label", "label"], ["Pre", "pre"], ["Source", "source"], ["BR", "br"], ["Embed", "embed"], ["FieldSet", "fieldset"], ["Legend", "legend"], ["Area", "area"], ["Map", "map"], ["Meter", "meter"], ["Progress", "progress"], ["Output", "output"], ["DataList", "datalist"], ["Details", "details"], ["Data", "data"], ["Time", "time"], ["Picture", "picture"], ["Track", "track"], ["TableSection", "tbody"], ["TableCol", "col"], ["TableCaption", "caption"], ["Quote", "blockquote"], ["Mod", "ins"], ["Base", "base"], ["HR", "hr"], ["DList", "dl"], ["Menu", "menu"], ["OptGroup", "optgroup"]].forEach(p => kind("HTML" + p[0] + "Element", v => v.localName === p[1]));
kind("HTMLHeadingElement", v => /^h[1-6]$/.test(v.localName));
kind("ProcessingInstruction", v => v.nodeType === 7); kind("CDATASection", v => v.nodeType === 4); kind("Attr", v => v.nodeType === 2);
var ruleKind = (n, t) => kind(n, v => typeof v.cssText === "string" && "parentStyleSheet" in v && (t === undefined || (typeof t === "function" ? t(v) : v.type === t)));
ruleKind("CSSRule"); ruleKind("CSSStyleRule", 1); ruleKind("CSSImportRule", 3); ruleKind("CSSMediaRule", 4); ruleKind("CSSFontFaceRule", 5); ruleKind("CSSPageRule", 6); ruleKind("CSSKeyframesRule", 7);
ruleKind("CSSNamespaceRule", 10); ruleKind("CSSSupportsRule", 12); ruleKind("CSSLayerBlockRule", v => /^@layer\s*[^;]*\{/i.test(v.cssText)); ruleKind("CSSContainerRule", v => /^@container/i.test(v.cssText));
ruleKind("CSSPropertyRule", v => /^@property/i.test(v.cssText)); ruleKind("CSSGroupingRule", v => v.type === 4 || v.type === 12 || /^@(layer|container|scope|starting-style)/i.test(v.cssText) && v.cssText.indexOf("{") >= 0);
kind("MediaQueryList", v => typeof v.matches === "boolean" && typeof v.media === "string" && typeof v.addListener === "function");
if (!g.MediaQueryListEvent) eventClass("MediaQueryListEvent", g.Event, { media: "", matches: false });
if (g.screen && !("orientation" in g.screen)) { var so = { type: "landscape-primary", angle: 0, onchange: null, addEventListener() {}, removeEventListener() {}, dispatchEvent() { return true; }, lock() { return Promise.reject(new DOMException("Not supported", "NotSupportedError")); }, unlock() {} }; Object.defineProperty(g.screen, "orientation", { value: so, writable: true, configurable: true, enumerable: true }); }
["StyleSheet", "DOMImplementation", "Performance", "CustomElementRegistry", "History", "Location", "Navigator", "Screen", "Storage", "Crypto", "SubtleCrypto"].forEach(n => kind(n, () => false));
[["Image", "HTMLImageElement"], ["Option", "HTMLOptionElement"], ["Audio", "HTMLAudioElement"]].forEach(p => { if (g[p[0]] && g[p[1]] && !g[p[0]].prototype) g[p[0]].prototype = g[p[1]].prototype; });
if (!("CharacterData" in g)) { kind("CharacterData", v => v.nodeType === 3 || v.nodeType === 8 || v.nodeType === 7); g.CharacterData.prototype = Object.create(protoOf("Node")); } kind("HTMLUnknownElement", v => false); kind("Range", v => typeof v.setStart === "function"); kind("Selection", v => typeof v.addRange === "function");
class DOMRect { constructor(x, y, w, h) { this.x = x || 0; this.y = y || 0; this.width = w || 0; this.height = h || 0; } get top() { return Math.min(this.y, this.y + this.height); } get left() { return Math.min(this.x, this.x + this.width); } get right() { return Math.max(this.x, this.x + this.width); } get bottom() { return Math.max(this.y, this.y + this.height); } static fromRect(r) { return new DOMRect(r.x, r.y, r.width, r.height); } }
if (g.Event) def(g.Event.prototype, {
  composedPath: function () { var r = [], n = this.target; if (!n) return r; while (n) { r.push(n); n = n.parentNode || (n.nodeType === 11 ? n.host : null); } if (r[r.length - 1] === d) r.push(g); return r; }
});
if (g.Event) { accessor(g.Event.prototype, "isTrusted", () => false); accessor(g.Event.prototype, "composed", () => false); }

if (EP) {
  def(EP, {
    showPopover: function (o) { popShow(this, o && o.source, true); }, hidePopover: function () { popHide(this, true, true, true); },
    togglePopover: function (o) {
      var force, src; if (o !== undefined && o !== null && typeof o === "object") { force = o.force; src = o.source; } else force = o;
      var open = this.hasAttribute("popover-open");
      if (open && (force === undefined || !force)) popHide(this, true, true, true);
      else if (!open && (force === undefined || force)) popShow(this, src, true);
      else popValid(this, open, true);
      return this.hasAttribute("popover-open");
    },
    checkVisibility: function () { for (var n = this; n && n.nodeType === 1; n = n.parentNode) if (g.getComputedStyle(n).display === "none") return false; return this.isConnected; },
    getAttributeNS: function (ns, n) { return this.getAttribute(ns === "http://www.w3.org/1999/xlink" ? "xlink:" + n : n); },
    setAttributeNS: function (ns, n, v) { this.setAttribute(n, v); }, removeAttributeNS: function (ns, n) { this.removeAttribute(n); }, hasAttributeNS: function (ns, n) { return this.getAttributeNS(ns, n) !== null; },
    getElementsByTagNameNS: function (ns, n) { return this.getElementsByTagName(n); },
    setPointerCapture: function () {}, releasePointerCapture: function () {}, hasPointerCapture: function () { return false; }
  });
  var strAttr = (p, a) => accessor(EP, p, function () { return this.getAttribute(a) || ""; }, function (v) { this.setAttribute(a, v); });
  var boolAttr = (p, a) => accessor(EP, p, function () { return this.hasAttribute(a); }, function (v) { if (v) this.setAttribute(a, ""); else this.removeAttribute(a); });
  accessor(EP, "popover", function () { var v = this.getAttribute("popover"); return v === null ? null : popType(this); }, function (v) { if (v === null || v === undefined) this.removeAttribute("popover"); else this.setAttribute("popover", String(v)); });
  strAttr("slot", "slot"); strAttr("part", "part"); strAttr("nonce", "nonce"); strAttr("contentEditable", "contenteditable"); strAttr("enterKeyHint", "enterkeyhint"); strAttr("inputMode", "inputmode");
  boolAttr("inert", "inert"); boolAttr("draggable", "draggable"); boolAttr("autofocus", "autofocus"); boolAttr("translate", "translate"); boolAttr("spellcheck", "spellcheck");
  accessor(EP, "isContentEditable", function () { for (var n = this; n && n.nodeType === 1; n = n.parentNode) { var v = n.getAttribute("contenteditable"); if (v !== null) return v !== "false"; } return false; });
  accessor(EP, "assignedSlot", () => null);

}

var popStack = [], popTask = new WeakMap(), popInvoker = new WeakMap();
function popType(el) { var v = el.getAttribute("popover"); if (v === null) return null; v = v.toLowerCase(); return v === "" || v === "auto" ? "auto" : v === "hint" ? "hint" : "manual"; }
function popErr(msg, name) { return new DOMException(msg, name); }
function popValid(el, expectOpen, thr) {
  if (popType(el) === null) { if (thr) throw popErr("Not a popover element", "NotSupportedError"); return false; }
  if (el.hasAttribute("popover-open") !== expectOpen) return false;
  if (!el.isConnected) { if (thr) throw popErr("The element is not connected", "InvalidStateError"); return false; }
  if (el.localName === "dialog" && el.hasAttribute("open")) { if (thr) throw popErr("The element is an open dialog", "InvalidStateError"); return false; }
  return true;
}
function popEvent(type, el, oldS, newS, cancelable, src) {
  var e = new ToggleEvent(type, { cancelable: cancelable, oldState: oldS, newState: newS, source: src || null }); return el.dispatchEvent(e);
}
function popQueue(el, oldS, newS) {
  var t = popTask.get(el); if (t) { oldS = t.oldState; t.cancel = true; }
  var rec = { oldState: oldS, cancel: false }; popTask.set(el, rec);
  later(() => { if (rec.cancel) return; popTask.delete(el); popEvent("toggle", el, rec.oldState, newS, false); });
}
function popAncestor(el, src) {
  var best = null, bi = -1;
  var inv = src || popInvoker.get(el);
  for (var n = inv || el.parentNode; n; n = n.parentNode || (n.nodeType === 11 ? n.host : null)) {
    var k = popStack.indexOf(n); if (k > bi && n !== el) { bi = k; best = n; }
    var oi = popInvoker.get(n); if (oi && n !== el && popStack.indexOf(n) < 0) { /* not open */ }
  }
  return best;
}
function popHideUntil(anc, focus, events, incl) {
  while (popStack.length) { var top = popStack[popStack.length - 1]; if (top === anc && !incl) break; popHide(top, focus, events, false); if (top === anc) break; }
}
function popShow(el, src, thr) {
  if (!popValid(el, false, thr)) return;
  var type = popType(el);
  if (src !== undefined && src !== null && !(src instanceof Element)) throw new TypeError("source is not an element");
  if (!popEvent("beforetoggle", el, "closed", "open", true, src)) return;
  if (!popValid(el, false, thr)) return;
  if (type === "auto" || type === "hint") {
    var keep = popAncestor(el, src);
    for (var i = popStack.length - 1; i >= 0; i--) { var o = popStack[i]; if (o === keep) break; if (type === "hint" && popType(o) !== "hint") break; popHide(o, false, true, false); }
  }
  el.setAttribute("popover-open", ""); if (type !== "manual") popStack.push(el); popInvoker.set(el, src || null);
  popQueue(el, "closed", "open");
}
function popHide(el, focus, events, thr) {
  if (!popValid(el, true, thr)) return;
  var i = popStack.indexOf(el);
  if (i >= 0) { var above = popStack.slice(i + 1); for (var k = above.length - 1; k >= 0; k--) popHide(above[k], false, events, false); }
  if (events) popEvent("beforetoggle", el, "open", "closed", false);
  if (!el.hasAttribute("popover-open")) return;
  i = popStack.indexOf(el); if (i >= 0) popStack.splice(i, 1);
  el.removeAttribute("popover-open"); popInvoker.delete(el);
  if (events) popQueue(el, "open", "closed");
}
if (typeof g.ToggleEvent === "undefined") {
  g.ToggleEvent = class ToggleEvent extends Event {
    constructor(type, init) { super(type, init); init = init || {}; Object.defineProperty(this, "oldState", { value: init.oldState === undefined ? "" : String(init.oldState), enumerable: true }); Object.defineProperty(this, "newState", { value: init.newState === undefined ? "" : String(init.newState), enumerable: true }); Object.defineProperty(this, "source", { value: init.source || null, enumerable: true }); }
  };
}
function popInvokerOk(el) {
  var t = el.localName; if (t === "button") return !el.disabled && !(el.form && (el.type === "submit")); if (t !== "input") return false;
  var ty = (el.getAttribute("type") || "").toLowerCase(); return (ty === "button" || ty === "reset" || ty === "submit" || ty === "image") && !el.disabled && !(el.form && (ty === "submit" || ty === "image"));
}
var popExplicit = new WeakMap();
function popTarget(el) {
  if (el.disabled) return null;
  var id = el.getAttribute("popovertarget"); if (id === null) return null;
  var ex = popExplicit.get(el), root = el.getRootNode();
  if (ex) { if (el.getAttribute("popovertarget") === "") return ex.getRootNode() === root ? ex : null; popExplicit.delete(el); }
  if (!root || !root.getElementById) return null;
  var t = root.getElementById(id); return t || null;
}
["HTMLButtonElement", "HTMLInputElement"].forEach(function (cn) {
  var P = g[cn] && g[cn].prototype; if (!P) return;
  Object.defineProperty(P, "popoverTargetElement", { configurable: true, get: function () { var t = popTarget(this); return t && popType(t) !== null ? t : null; }, set: function (v) {
    if (v !== null && v !== undefined && !(v instanceof Element)) throw new TypeError("The value is not an element");
    if (v === null || v === undefined) { this.removeAttribute("popovertarget"); popExplicit.delete(this); return; }
    this.setAttribute("popovertarget", ""); popExplicit.set(this, v); } });
  Object.defineProperty(P, "popoverTargetAction", { configurable: true, get: function () { var a = (this.getAttribute("popovertargetaction") || "").toLowerCase(); return a === "show" || a === "hide" ? a : "toggle"; }, set: function (v) { this.setAttribute("popovertargetaction", String(v)); } });
});
function popInvTarget(n) {
  if (n.nodeType !== 1 || (n.localName !== "button" && n.localName !== "input")) return null;
  var t = popTarget(n); if (t && popType(t) !== null) return t;
  var cf = n.getAttribute("commandfor"); if (cf !== null && n.getRootNode().getElementById) { var c = n.getRootNode().getElementById(cf); if (c && popType(c) !== null) return c; }
  return null;
}
function popClicked(target) {
  var best = null, bi = -1;
  for (var m = target; m; m = m.parentNode || (m.nodeType === 11 ? m.host : null)) {
    var k = m.nodeType === 1 ? popStack.indexOf(m) : -1; if (k > bi) { bi = k; best = m; }
    var it = m.nodeType === 1 ? popInvTarget(m) : null; var ik = it ? popStack.indexOf(it) : -1; if (ik > bi) { bi = ik; best = it; }
  }
  return best;
}
var popDown = null;
if (d.addEventListener) {
  var popDownH = function (e) { if (e.isTrusted) popDown = popClicked(e.target) || 1; };
  var popUpH = function (e) {
    if (!e.isTrusted || popDown === null) return;
    var keep = popClicked(e.target) || 1, was = popDown; popDown = null;
    if (keep !== was) return;
    for (var i = popStack.length - 1; i >= 0; i--) { if (keep !== 1 && popStack[i] === keep) break; popHide(popStack[i], false, true, false); }
  };
  d.addEventListener("pointerdown", popDownH, true); d.addEventListener("mousedown", popDownH, true);
  d.addEventListener("pointerup", popUpH, true); d.addEventListener("mouseup", popUpH, true);
  d.addEventListener("click", function (e) {
    var inv = null;
    for (var n = e.target; n && n.nodeType === 1; n = n.parentNode) if ((n.localName === "button" || n.localName === "input") && n.hasAttribute("popovertarget")) { inv = n; break; }
    if (inv && !e.defaultPrevented && popInvokerOk(inv)) {
      var t = popTarget(inv);
      if (t && popType(t) !== null) {
        var a = inv.popoverTargetAction, open = t.hasAttribute("popover-open");
        if (open && (a === "toggle" || a === "hide")) popHide(t, true, true, false);
        else if (!open && (a === "toggle" || a === "show")) popShow(t, inv, false);
      }
    }
  });
  d.addEventListener("keydown", function (e) {
    if (e.key !== "Escape" || e.defaultPrevented) return;
    for (var i = popStack.length - 1; i >= 0; i--) if (popType(popStack[i]) !== "manual") { popHide(popStack[i], true, true, false); return; }
  });
}

if (EP) {
  var isTag = (el, t) => el.localName === t;
  var flag = (p, a) => Object.defineProperty(g.HTMLElement.prototype, p, { configurable: true, get: function () { return this.hasAttribute(a); }, set: function (v) { var was = this.hasAttribute(a); if (v) this.setAttribute(a, ""); else this.removeAttribute(a); if (p === "open" && isTag(this, "details") && was !== !!v) later(() => this.dispatchEvent(new Event("toggle"))); } });
  flag("open", "open"); flag("reversed", "reversed"); flag("required", "required");
  accessor(EP, "wrap", function () { return this.getAttribute("wrap") || ""; }, function (v) { this.setAttribute("wrap", v); });
  accessor(EP, "minLength", function () { var v = this.getAttribute("minlength"); return v === null ? -1 : Number(v); }, function (v) { this.setAttribute("minlength", v); });
  accessor(EP, "download", function () { return this.getAttribute("download") || ""; }, function (v) { this.setAttribute("download", v); });
  accessor(EP, "ping", function () { return this.getAttribute("ping") || ""; }, function (v) { this.setAttribute("ping", v); });
  accessor(EP, "relList", function () { var el = this, get = () => (el.getAttribute("rel") || "").split(/\s+/).filter(Boolean); return { get length() { return get().length; }, contains: t => get().indexOf(t) >= 0, add: t => { var l = get(); if (l.indexOf(t) < 0) el.setAttribute("rel", l.concat(t).join(" ")); }, remove: t => el.setAttribute("rel", get().filter(x => x !== t).join(" ")), item: i => get()[i] || null, supports: t => /^(stylesheet|icon)$/.test(t) }; });
  d.addEventListener("click", function (e) {
    for (var n = e.target; n && n.nodeType === 1; n = n.parentNode) {
      if (/^(a|button|input|select|textarea|label)$/.test(n.localName)) return;
      var p = n.parentNode;
      if (isTag(n, "summary") && p && isTag(p, "details") && Array.prototype.find.call(p.children, c => isTag(c, "summary")) === n) { if (!e.defaultPrevented) p.open = !p.open; return; }
    }
  });
  var closeDialog = function (dl, v) { if (!dl.hasAttribute("open")) return; dl.removeAttribute("open"); dl.removeAttribute("data-modal"); if (v !== undefined) dl.returnValue = String(v); later(() => dl.dispatchEvent(new Event("close"))); };
  def(EP, {
    show: function () { this.setAttribute("open", ""); },
    showModal: function () { if (this.hasAttribute("open") && !this.hasAttribute("data-modal")) throw new DOMException("already open", "InvalidStateError"); this.setAttribute("data-modal", ""); this.setAttribute("open", ""); },
    requestClose: function (v) { if (this.dispatchEvent(new Event("cancel", { cancelable: true }))) closeDialog(this, v); },
    requestSubmit: function (btn) { var ev = new Event("submit", { bubbles: true, cancelable: true }); ev.submitter = btn || null; if (this.noValidate || !this.checkValidity || this.checkValidity()) { if (btn) btn.click(); else if (this.dispatchEvent(ev)) this.submit(); } }
  });
  Object.defineProperty(EP, "close", { value: function (v) { if (isTag(this, "dialog")) closeDialog(this, v); }, writable: true, configurable: true });
  d.addEventListener("submit", function (e) { var f = e.target; if (!f || !f.getAttribute) return; var sb = e.submitter || pressed, fm = sb && sb.getAttribute ? sb.getAttribute("formmethod") : null; if ((fm !== null ? fm : f.getAttribute("method") || "").toLowerCase() !== "dialog") return; e.preventDefault(); for (var n = f.parentNode; n && n.nodeType === 1; n = n.parentNode) if (isTag(n, "dialog")) { var b = e.submitter || pressed; return closeDialog(n, b && b.localName === "input" && (b.getAttribute("type") || "").toLowerCase() === "image" ? pressedXY : b && b.getAttribute("value") !== null ? b.getAttribute("value") : undefined); } });
  var formP = g.HTMLFormElement && g.HTMLFormElement.prototype, nativeSubmit = formP && formP.submit;
  if (nativeSubmit) Object.defineProperty(formP, "submit", { value: function () {
    if ((this.getAttribute("method") || "").toLowerCase() === "dialog") { for (var n = this.parentNode; n && n.nodeType === 1; n = n.parentNode) if (isTag(n, "dialog")) { if (n.hasAttribute("open")) closeDialog(n, undefined); break; } return; }
    return nativeSubmit.call(this);
  }, writable: true, configurable: true });
  var pressed = null, pressedXY = "";
  d.addEventListener("click", function (e) { pressed = e.target && e.target.closest ? e.target.closest("button,input") : null; pressedXY = e.offsetX + "," + e.offsetY; }, true);
  d.addEventListener("keydown", function (e) { if (e.key !== "Escape") return; var m = d.querySelector("dialog[data-modal]"); if (m) m.requestClose(); });
  accessor(EP, "elements", function () { if (!isTag(this, "fieldset") && !isTag(this, "form")) return undefined; var r = Array.prototype.slice.call(this.querySelectorAll("button,fieldset,input,object,output,select,textarea")); r.item = i => r[i] || null; r.namedItem = n => r.find(x => x.id === n || x.name === n) || null; return r; });
  accessor(EP, "control", function () { if (!isTag(this, "label")) return undefined; var id = this.getAttribute("for"); return id !== null ? d.getElementById(id) : this.querySelector("button,input,meter,output,progress,select,textarea"); });
  accessor(EP, "form", function () { var id = this.getAttribute("form"); if (id) return d.getElementById(id); for (var n = isTag(this, "label") ? this.control && this.control.parentNode : this.parentNode; n && n.nodeType === 1; n = n.parentNode) if (isTag(n, "form")) return n; return null; });
  accessor(EP, "files", function () {
    if (!isTag(this, "input") || (this.getAttribute("type") || "").toLowerCase() !== "file") return null;
    var r = new FileList(), v = this.value; if (v) r.push(new File([], v.slice(v.lastIndexOf("\\") + 1))); return r;
  });
}
class FileList extends Array { item(i) { return this[i] || null; } }
g.FileList = g.FileList || FileList;

class DataTransfer {
  constructor() { this._d = new Map(); this.dropEffect = "none"; this.effectAllowed = "all"; this.files = new g.FileList(); }
  setData(t, v) { this._d.set(t === "text" ? "text/plain" : String(t).toLowerCase(), String(v)); }
  getData(t) { return this._d.get(t === "text" ? "text/plain" : String(t).toLowerCase()) || ""; }
  clearData(t) { if (t === undefined) this._d.clear(); else this._d.delete(t); }
  setDragImage() {}
  get types() { return Array.from(this._d.keys()); }
}
class DragEvent extends MouseEvent { constructor(t, o) { super(t, o); this.dataTransfer = (o && o.dataTransfer) || null; } }
g.DataTransfer = DataTransfer; g.DragEvent = DragEvent;
if (d.addEventListener) (function () {
  var src = null, dt = null, over = null, sx = 0, sy = 0, live = false, ok = false;
  var fire = (el, t, e, cancel) => { var ev = new DragEvent(t, { bubbles: true, cancelable: cancel, clientX: e.clientX, clientY: e.clientY, dataTransfer: dt }); if (typeof el["on" + t] !== "function" && el.getAttribute && el.getAttribute("on" + t) !== null) try { el["on" + t] = new Function("event", el.getAttribute("on" + t)); } catch (x) {} return el.dispatchEvent(ev); };
  d.addEventListener("mousedown", function (e) { src = null; for (var n = e.target; n && n.nodeType === 1; n = n.parentNode) if (n.getAttribute("draggable") === "true") { src = n; sx = e.clientX; sy = e.clientY; live = false; e.preventDefault(); return; } });
  d.addEventListener("mousemove", function (e) {
    if (!src) return;
    if (!live) { if (Math.abs(e.clientX - sx) + Math.abs(e.clientY - sy) < 5) return; dt = new DataTransfer(); if (!fire(src, "dragstart", e, true)) { src = null; return; } live = true; over = null; ok = false; }
    fire(src, "drag", e, true);
    if (e.target !== over) { if (over) fire(over, "dragleave", e, false); over = e.target; if (over) fire(over, "dragenter", e, true); }
    if (over) ok = !fire(over, "dragover", e, true);
  });
  d.addEventListener("mouseup", function (e) { if (!src) return; if (live) { if (ok && over) { dt.dropEffect = "move"; fire(over, "drop", e, true); } fire(src, "dragend", e, false); } src = null; });
})();

if (g.XMLHttpRequest) (function () {
  var P = g.XMLHttpRequest.prototype;
  if (!("responseType" in P)) P.responseType = "";
  accessor(P, "upload", function () {
    if (!this._upload) { var l = {}; Object.defineProperty(this, "_upload", { value: { addEventListener: (t, f) => (l[t] = l[t] || []).push(f), removeEventListener: (t, f) => { l[t] = (l[t] || []).filter(x => x !== f); }, dispatchEvent: e => { (l[e.type] || []).forEach(f => f.call(this._upload, e)); if (this._upload["on" + e.type]) this._upload["on" + e.type](e); return true; } } }); }
    return this._upload;
  });
  var nsend = P.send;
  Object.defineProperty(P, "send", { value: function (b) { return nsend.call(this, b instanceof Blob ? new Uint8Array(b._b) : b); }, writable: true, configurable: true });
  Object.defineProperty(g, "__xhrResponse", { value: function (x) {
    var s = x.responseText, t = x.responseType;
    if (t === "json") { try { x.response = JSON.parse(s); } catch (e) { x.response = null; } }
    else if (t === "document") x.response = new g.DOMParser().parseFromString(s, /xml/.test(x.getResponseHeader("content-type") || "") ? "application/xml" : "text/html");
    else if (t === "arraybuffer" || t === "blob") {
      var b = x._bin;
      if (!b) { b = new Uint8Array(s.length); for (var i = 0; i < s.length; i++) b[i] = s.charCodeAt(i); }
      x.response = t === "blob" ? new Blob([b], { type: x.getResponseHeader("content-type") || "" }) : b.buffer;
    }
  } });
})();

if (g.crypto) def(g.crypto, { subtle: {
  digest: function (alg, data) {
    var name = String(typeof alg === "string" ? alg : alg.name).toUpperCase(), b = ArrayBuffer.isView(data) ? new Uint8Array(data.buffer, data.byteOffset, data.byteLength) : new Uint8Array(data);
    if (name !== "SHA-1" && name !== "SHA-256") return Promise.reject(new DOMException("unsupported algorithm", "NotSupportedError"));
    var n = ((b.length + 8 >> 6) + 1) * 16, w = new Int32Array(n), i, j;
    for (i = 0; i < b.length; i++) w[i >> 2] |= b[i] << (24 - (i & 3) * 8);
    w[b.length >> 2] |= 0x80 << (24 - (b.length & 3) * 8); w[n - 2] = Math.floor(b.length / 0x20000000); w[n - 1] = b.length << 3;
    var one = name === "SHA-1", h = one ? [0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476, 0xc3d2e1f0] : [0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19];
    var K = []; if (!one) for (var p = 2; K.length < 64; p++) { for (i = 2; i * i <= p && p % i; i++); if (i * i > p) K.push((Math.cbrt(p) % 1) * 4294967296 | 0); }
    var x = new Int32Array(80), rot = (v, c) => (v >>> c) | (v << (32 - c));
    for (j = 0; j < n; j += 16) {
      for (i = 0; i < (one ? 80 : 64); i++) x[i] = i < 16 ? w[j + i] : one ? rot(x[i - 3] ^ x[i - 8] ^ x[i - 14] ^ x[i - 16], 31) : (x[i - 16] + (rot(x[i - 15], 7) ^ rot(x[i - 15], 18) ^ (x[i - 15] >>> 3)) + x[i - 7] + (rot(x[i - 2], 17) ^ rot(x[i - 2], 19) ^ (x[i - 2] >>> 10))) | 0;
      var v = h.slice();
      for (i = 0; i < (one ? 80 : 64); i++) {
        if (one) { var f = i < 20 ? (v[1] & v[2]) | (~v[1] & v[3]) : i < 40 || i >= 60 ? v[1] ^ v[2] ^ v[3] : (v[1] & v[2]) | (v[1] & v[3]) | (v[2] & v[3]);
          var t = (rot(v[0], 27) + f + v[4] + x[i] + [0x5a827999, 0x6ed9eba1, 0x8f1bbcdc, 0xca62c1d6][i / 20 | 0]) | 0; v = [t, v[0], rot(v[1], 2), v[2], v[3]]; }
        else { var t1 = (v[7] + (rot(v[4], 6) ^ rot(v[4], 11) ^ rot(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + K[i] + x[i]) | 0, t2 = ((rot(v[0], 2) ^ rot(v[0], 13) ^ rot(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]))) | 0;
          v = [(t1 + t2) | 0, v[0], v[1], v[2], (v[3] + t1) | 0, v[4], v[5], v[6]]; }
      }
      for (i = 0; i < h.length; i++) h[i] = (h[i] + v[i]) | 0;
    }
    var out = new Uint8Array(h.length * 4); for (i = 0; i < out.length; i++) out[i] = h[i >> 2] >>> (24 - (i & 3) * 8);
    return Promise.resolve(out.buffer);
  }
} });

(function () {
  if (g.indexedDB) return;
  var dbs = new Map();
  var req = (run) => { var r = { readyState: "pending", result: undefined, error: null, onsuccess: null, onerror: null, _l: {}, addEventListener(t, f) { (this._l[t] = this._l[t] || []).push(f); }, removeEventListener() {} }; later(() => run(r)); return r; };
  var emit = (o, t, ev) => { ev = ev || { type: t, target: o, currentTarget: o, preventDefault() {}, stopPropagation() {} }; ev.target = ev.target || o; if (typeof o["on" + t] === "function") o["on" + t](ev); (o._l && o._l[t] || []).forEach(f => f.call(o, ev)); };
  var done = (r, v) => { r.result = v; r.readyState = "done"; emit(r, "success"); };
  var fail = (r, m, n) => { r.error = new DOMException(m, n); r.readyState = "done"; emit(r, "error"); };
  var rank = k => typeof k === "number" ? 1 : k instanceof Date ? 2 : typeof k === "string" ? 3 : 4;
  var cmp = (a, b) => { var x = rank(a), y = rank(b); if (x !== y) return x - y; if (x === 4) { for (var i = 0; i < a.length && i < b.length; i++) { var c = cmp(a[i], b[i]); if (c) return c; } return a.length - b.length; } return a < b ? -1 : a > b ? 1 : 0; };
  class IDBKeyRange {
    constructor(l, u, lo, uo) { this.lower = l; this.upper = u; this.lowerOpen = !!lo; this.upperOpen = !!uo; }
    includes(k) { var a = this.lower === undefined ? 1 : cmp(k, this.lower), b = this.upper === undefined ? -1 : cmp(k, this.upper); return (this.lowerOpen ? a > 0 : a >= 0) && (this.upperOpen ? b < 0 : b <= 0); }
    static only(k) { return new IDBKeyRange(k, k); } static lowerBound(k, o) { return new IDBKeyRange(k, undefined, o); } static upperBound(k, o) { return new IDBKeyRange(undefined, k, false, o); } static bound(a, b, c, e) { return new IDBKeyRange(a, b, c, e); }
  }
  var at = (v, path) => Array.isArray(path) ? path.map(p => at(v, p)) : String(path).split(".").reduce((o, p) => o == null ? o : o[p], v);
  var inRange = (k, q) => q === undefined || q === null || (q instanceof IDBKeyRange ? q.includes(k) : cmp(k, q) === 0);
  function source(st, path) {
    var rows = () => path === null ? st.rows.map(r => [r[0], r[0], r[1]]) : st.rows.map(r => [at(r[1], path), r[0], r[1]]).filter(r => r[0] !== undefined).sort((a, b) => cmp(a[0], b[0]) || cmp(a[1], b[1]));
    var pick = q => rows().filter(r => inRange(r[0], q));
    var cursor = (q, dir, values) => req(function (r) {
      var list = pick(q), i = 0; if (/prev/.test(dir || "")) list.reverse();
      var step = () => { if (i >= list.length) return done(r, null); var row = list[i];
        var c = { key: row[0], primaryKey: row[1], value: values ? structuredClone(row[2]) : undefined, direction: dir || "next", continue() { i++; later(step); }, advance(n) { i += n; later(step); },
          delete: () => st.api.delete(row[1]), update: v => st.api.put(v, st.keyPath === null ? row[1] : undefined) }; done(r, c); };
      step();
    });
    return { get: q => req(r => done(r, structuredClone((pick(q)[0] || [])[2]))), getKey: q => req(r => done(r, (pick(q)[0] || [])[1])), getAll: (q, n) => req(r => done(r, pick(q).slice(0, n || undefined).map(x => structuredClone(x[2])))),
      getAllKeys: (q, n) => req(r => done(r, pick(q).slice(0, n || undefined).map(x => x[1]))), count: q => req(r => done(r, pick(q).length)), openCursor: (q, dir) => cursor(q, dir, true), openKeyCursor: (q, dir) => cursor(q, dir, false) };
  }
  function storeApi(st) {
    var write = (v, key, add) => req(function (r) {
      v = structuredClone(v); if (st.keyPath !== null) key = at(v, st.keyPath);
      if (key === undefined) { if (!st.auto) return fail(r, "no key", "DataError"); key = ++st.next; if (st.keyPath !== null) v[st.keyPath] = key; } else if (typeof key === "number" && key > st.next) st.next = Math.floor(key);
      var i = st.rows.findIndex(x => cmp(x[0], key) === 0); if (i >= 0) { if (add) return fail(r, "key exists", "ConstraintError"); st.rows[i] = [key, v]; } else { st.rows.push([key, v]); st.rows.sort((a, b) => cmp(a[0], b[0])); } done(r, key);
    });
    var names = () => { var n = Array.from(st.idx.keys()); n.contains = x => n.indexOf(x) >= 0; return n; };
    return Object.assign(source(st, null), { name: st.name, keyPath: st.keyPath, autoIncrement: st.auto, get indexNames() { return names(); },
      add: (v, k) => write(v, k, true), put: (v, k) => write(v, k, false), delete: q => req(r => { st.rows = st.rows.filter(x => !inRange(x[0], q)); done(r); }), clear: () => req(r => { st.rows = []; done(r); }),
      createIndex: (n, p) => { st.idx.set(n, p); return source(st, p); }, deleteIndex: n => { st.idx.delete(n); }, index: n => { if (!st.idx.has(n)) throw new DOMException("no such index", "NotFoundError"); return Object.assign(source(st, st.idx.get(n)), { name: n, keyPath: st.idx.get(n) }); } });
  }
  function connect(db) {
    var names = () => { var n = Array.from(db.stores.keys()).sort(); n.contains = x => n.indexOf(x) >= 0; return n; };
    var tx = () => { var t = { error: null, _l: {}, addEventListener(e, f) { (this._l[e] = this._l[e] || []).push(f); }, abort() { this._over = true; later(() => emit(this, "abort")); }, commit() {},
      objectStore: n => { var s = db.stores.get(n); if (!s) throw new DOMException("no such store", "NotFoundError"); return s.api; } };
      setTimeout(() => setTimeout(() => setTimeout(() => { if (!t._over) emit(t, "complete"); }, 0), 0), 0); return t; };
    return { name: db.name, get version() { return db.version; }, get objectStoreNames() { return names(); }, close() {}, addEventListener() {}, transaction: tx,
      createObjectStore: (n, o) => { var s = { name: n, keyPath: o && o.keyPath !== undefined ? o.keyPath : null, auto: !!(o && o.autoIncrement), rows: [], idx: new Map(), next: 0 }; s.api = storeApi(s); db.stores.set(n, s); return s.api; },
      deleteObjectStore: n => { db.stores.delete(n); } };
  }
  g.IDBKeyRange = IDBKeyRange;
  g.indexedDB = {
    cmp: cmp,
    open: (name, version) => req(function (r) {
      var db = dbs.get(name); if (!db) { db = { name: name, version: 0, stores: new Map() }; dbs.set(name, db); }
      var v = version === undefined ? db.version || 1 : version; if (v < db.version) return fail(r, "older version", "VersionError");
      var c = connect(db), old = db.version; r.result = c;
      if (v > old) { db.version = v; r.transaction = c.transaction(); emit(r, "upgradeneeded", { type: "upgradeneeded", target: r, oldVersion: old, newVersion: v }); r.transaction = null; }
      done(r, c);
    }),
    deleteDatabase: name => req(r => { dbs.delete(name); done(r); }),
    databases: () => Promise.resolve(Array.from(dbs.values(), x => ({ name: x.name, version: x.version })))
  };
})();

class TimeRanges {
  constructor(a) { this._a = a || []; }
  get length() { return this._a.length / 2; }
  start(i) { if (!(i >= 0 && i < this.length)) throw new DOMException("index out of range", "IndexSizeError"); return this._a[2 * i]; }
  end(i) { if (!(i >= 0 && i < this.length)) throw new DOMException("index out of range", "IndexSizeError"); return this._a[2 * i + 1]; }
}
g.TimeRanges = TimeRanges;
var canPlay = t => d.createElement("video").canPlayType(t);
if (d.createElement && canPlay('video/mp4; codecs="avc1.42E01E"')) (function () {
  var sources = new Map(), fire = (o, t) => later(() => o.dispatchEvent(new Event(t)));
  var bad = (m, n) => { throw new DOMException(m, n); };
  class SourceBufferList extends EventTarget {
    constructor() { super(); this._l = []; }
    get length() { return this._l.length; }
    _add(b) { this[this._l.length] = b; this._l.push(b); fire(this, "addsourcebuffer"); }
    [Symbol.iterator]() { return this._l[Symbol.iterator](); }
  }
  class SourceBuffer extends EventTarget {
    constructor(ms, index, type) { super(); this._ms = ms; this._i = index; this._type = type; this.updating = false; this.mode = "segments"; this.timestampOffset = 0; this.appendWindowStart = 0; this.appendWindowEnd = Infinity; }
    get buffered() { return new TimeRanges(N.mse(5, this._ms._id, this._i)); }
    _busy() { if (this.updating || this._ms.readyState === "closed") bad("the buffer is busy", "InvalidStateError"); if (this._ms.readyState === "ended") { this._ms.readyState = "open"; N.mse(6, this._ms._id, 0); fire(this._ms, "sourceopen"); } }
    _run(f) {
      this.updating = true; fire(this, "updatestart");
      setTimeout(() => { if (!this.updating) return; var ok = f(); this.updating = false; if (ok) { this.dispatchEvent(new Event("update")); } else this.dispatchEvent(new Event("error")); this.dispatchEvent(new Event("updateend")); }, 0);
    }
    appendBuffer(data) {
      this._busy();
      var copy = new Uint8Array(ArrayBuffer.isView(data) ? data.buffer.slice(data.byteOffset, data.byteOffset + data.byteLength) : data.slice(0));
      if (this._full) { this._full = false; bad("the buffer is full", "QuotaExceededError"); }
      this._run(() => { var r = N.mse(2, this._ms._id, this._i, copy); if (r === -2) this._full = true; if (r === -1) this._ms.endOfStream("decode"); return r === 0; });
    }
    abort() { if (this.updating) { this.updating = false; fire(this, "abort"); fire(this, "updateend"); } N.mse(3, this._ms._id, this._i); }
    remove(start, end) { this._busy(); if (!(start >= 0) || !(end > start)) throw new TypeError("bad range"); this._run(() => { N.mse(4, this._ms._id, this._i, start, end); return true; }); }
    changeType(t) { this._busy(); if (!MediaSource.isTypeSupported(t)) bad("type not supported", "NotSupportedError"); this._type = t; }
  }
  class MediaSource extends EventTarget {
    constructor() { super(); this._id = N.mse(0, 0); this.readyState = "closed"; this.sourceBuffers = new SourceBufferList(); this.activeSourceBuffers = this.sourceBuffers; this._live = null; }
    static isTypeSupported(t) { return /;\s*codecs\s*=/.test(String(t)) && !!N.mse(8, String(t)); }
    addSourceBuffer(type) {
      if (this.readyState !== "open") bad("not open", "InvalidStateError");
      var i = N.mse(1, this._id, String(type)); if (i < 0) bad("type not supported", "NotSupportedError");
      var b = new SourceBuffer(this, i, type); this.sourceBuffers._add(b); return b;
    }
    removeSourceBuffer() {}
    get duration() { if (this.readyState === "closed") return NaN; var d = N.mse(7, this._id); return d > 0 ? d : NaN; }
    set duration(v) { if (this.readyState !== "open") bad("not open", "InvalidStateError"); N.mse(7, this._id, v); }
    endOfStream() { if (this.readyState !== "open") bad("not open", "InvalidStateError"); this.readyState = "ended"; N.mse(6, this._id, 1); fire(this, "sourceended"); }
    setLiveSeekableRange(a, b) { this._live = [a, b]; } clearLiveSeekableRange() { this._live = null; }
  }
  g.MediaSource = MediaSource; g.SourceBuffer = SourceBuffer; g.SourceBufferList = SourceBufferList;
  var make = URL.createObjectURL;
  URL.createObjectURL = function (o) {
    if (!(o instanceof MediaSource)) return make.call(URL, o);
    var u = "blob:mse/" + o._id; sources.set(u, o);
    later(() => { if (o.readyState === "closed" && o._id) { o.readyState = "open"; fire(o, "sourceopen"); } });
    return u;
  };
  var of = el => sources.get(el.getAttribute("src") || "");
  var VP = g.HTMLElement.prototype;
  Object.defineProperty(VP, "buffered", { configurable: true, get: function () { var s = of(this); if (s) return new TimeRanges(N.mse(5, s._id, -1)); return new TimeRanges(this.readyState === 4 ? [0, this.duration] : []); } });
  Object.defineProperty(VP, "seekable", { configurable: true, get: function () { var d = this.duration; return new TimeRanges(d > 0 && d < Infinity ? [0, d] : []); } });
})();

if (EP) def(EP, {
  getContext: function (type) {
    if (this.localName !== "canvas" || type !== "2d") return null;
    if (this._ctx) return this._ctx;
    var c = { canvas: this, fillStyle: "#000000", strokeStyle: "#000000", lineWidth: 1, font: "10px sans-serif", globalAlpha: 1, textAlign: "start", textBaseline: "alphabetic", globalCompositeOperation: "source-over" };
    "save restore scale rotate translate transform setTransform resetTransform clearRect fillRect strokeRect beginPath closePath moveTo lineTo bezierCurveTo quadraticCurveTo arc arcTo ellipse rect roundRect fill stroke clip fillText strokeText drawImage putImageData setLineDash".split(" ").forEach(n => c[n] = function () {});
    c.measureText = function (t) { var px = parseFloat((/([\d.]+)px/.exec(this.font) || [0, 10])[1]); return { width: String(t).length * px * 0.5, actualBoundingBoxAscent: px * 0.8, actualBoundingBoxDescent: px * 0.2 }; };
    var img = (w, h) => ({ width: w, height: h, data: new Uint8ClampedArray(Math.max(0, w * h * 4)) });
    c.getImageData = (x, y, w, h) => img(w | 0, h | 0); c.createImageData = (w, h) => img(w | 0, h | 0);
    c.createLinearGradient = c.createRadialGradient = c.createConicGradient = () => ({ addColorStop() {} });
    c.createPattern = () => null; c.getLineDash = () => []; c.isPointInPath = () => false;
    Object.defineProperty(this, "_ctx", { value: c }); return c;
  },
  toDataURL: function () { return "data:,"; }, toBlob: function (cb) { later(() => cb(null)); }
});
class XMLSerializer { serializeToString(n) { return n.nodeType === 9 ? n.documentElement.outerHTML : n.nodeType === 3 ? n.data : n.outerHTML || ""; } }
class DOMMatrix {
  constructor(init) { var m = [1, 0, 0, 1, 0, 0]; if (typeof init === "string") { var r = /matrix\(([^)]*)\)/.exec(init); if (r) m = r[1].split(",").map(Number); } else if (init && init.length === 6) m = Array.prototype.slice.call(init); this.a = m[0]; this.b = m[1]; this.c = m[2]; this.d = m[3]; this.e = m[4]; this.f = m[5]; }
  get m11() { return this.a; } get m12() { return this.b; } get m21() { return this.c; } get m22() { return this.d; } get m41() { return this.e; } get m42() { return this.f; } get is2D() { return true; }
  multiply(o) { return new DOMMatrix([this.a * o.a + this.c * o.b, this.b * o.a + this.d * o.b, this.a * o.c + this.c * o.d, this.b * o.c + this.d * o.d, this.a * o.e + this.c * o.f + this.e, this.b * o.e + this.d * o.f + this.f]); }
  translate(x, y) { return this.multiply(new DOMMatrix([1, 0, 0, 1, x || 0, y || 0])); } scale(x, y) { return this.multiply(new DOMMatrix([x === undefined ? 1 : x, 0, 0, y === undefined ? x === undefined ? 1 : x : y, 0, 0])); }
}
class DOMPoint { constructor(x, y, z, w) { this.x = x || 0; this.y = y || 0; this.z = z || 0; this.w = w === undefined ? 1 : w; } }
global({ XMLSerializer: XMLSerializer, DOMMatrix: DOMMatrix, DOMMatrixReadOnly: DOMMatrix, WebKitCSSMatrix: DOMMatrix, DOMPoint: DOMPoint });

if (!("ReadableStream" in g)) {
  class ReadableStreamReader {
    constructor(s) { this._s = s; s.locked = true; this.closed = new Promise((ok, no) => { s._closed.push([ok, no]); s._settle(); }); }
    read() { var s = this._s; s._disturbed = true; return new Promise((ok, no) => { s._reads.push([ok, no]); s._pull(); s._flush(); }); }
    releaseLock() { this._s.locked = false; }
    cancel(r) { return this._s.cancel(r); }
  }
  class ReadableStream {
    constructor(src) {
      this._src = src || {}; this._q = []; this._reads = []; this._closed = []; this._state = 0; this._err = undefined; this.locked = false;
      var s = this;
      this._ctl = { enqueue: v => { if (s._state) return; s._q.push(v); s._flush(); }, close: () => { if (!s._state) { s._state = 1; s._flush(); } }, error: e => { s._state = 2; s._err = e; s._q = []; s._flush(); }, get desiredSize() { return 1 - s._q.length; } };
      try { var r = this._src.start && this._src.start(this._ctl); this._start = Promise.resolve(r).catch(e => this._ctl.error(e)); } catch (e) { this._ctl.error(e); this._start = Promise.resolve(); }
    }
    _pull() { if (this._state || this._q.length || !this._src.pull || this._pulling) return; this._pulling = true; this._start.then(() => this._src.pull(this._ctl)).then(() => { this._pulling = false; if (this._reads.length) this._pull(); }, e => this._ctl.error(e)); }
    _flush() {
      while (this._reads.length) {
        if (this._q.length) this._reads.shift()[0]({ value: this._q.shift(), done: false });
        else if (this._state === 1) this._reads.shift()[0]({ value: undefined, done: true });
        else if (this._state === 2) this._reads.shift()[1](this._err);
        else break;
      }
      this._settle();
    }
    _settle() { if (!this._state || (this._state === 1 && this._q.length)) return; var st = this._state, err = this._err; this._closed.splice(0).forEach(p => st === 1 ? p[0]() : p[1](err)); }
    getReader() { if (this.locked) throw new TypeError("ReadableStream is locked"); return new ReadableStreamReader(this); }
    cancel(reason) { this._disturbed = true; this._q = []; this._state = 1; this._flush(); return Promise.resolve(this._src.cancel && this._src.cancel(reason)); }
    pipeTo(dest) { var r = this.getReader(), w = dest.getWriter(); var step = () => r.read().then(x => x.done ? w.close() : Promise.resolve(w.write(x.value)).then(step)); return step(); }
    pipeThrough(t) { this.pipeTo(t.writable); return t.readable; }
    tee() { var r = this.getReader(), a, b, c1, c2; a = new ReadableStream({ start: c => { c1 = c; } }); b = new ReadableStream({ start: c => { c2 = c; } }); var step = () => r.read().then(x => { if (x.done) { c1.close(); c2.close(); return; } c1.enqueue(x.value); c2.enqueue(x.value); return step(); }, e => { c1.error(e); c2.error(e); }); step(); return [a, b]; }
  }
  class WritableStream {
    constructor(sink) { this._sink = sink || {}; this.locked = false; this._p = Promise.resolve(this._sink.start && this._sink.start({ error() {} })); }
    getWriter() { this.locked = true; var s = this; var chain = f => (s._p = s._p.then(f)); return { write: v => chain(() => s._sink.write && s._sink.write(v, { error() {} })), close: () => chain(() => s._sink.close && s._sink.close()), abort: r => Promise.resolve(s._sink.abort && s._sink.abort(r)), releaseLock: () => { s.locked = false; }, get ready() { return Promise.resolve(); }, get closed() { return s._p; }, desiredSize: 1 }; }
  }
  class TransformStream {
    constructor(t) { t = t || {}; var out; this.readable = new ReadableStream({ start: c => { out = c; } }); var ctl = { enqueue: v => out.enqueue(v), error: e => out.error(e), terminate: () => out.close() }; var started = Promise.resolve(t.start && t.start(ctl));
      this.writable = new WritableStream({ write: v => started.then(() => t.transform ? t.transform(v, ctl) : ctl.enqueue(v)), close: () => Promise.resolve(t.flush && t.flush(ctl)).then(() => out.close()) }); }
  }
  global({ ReadableStream: ReadableStream, WritableStream: WritableStream, TransformStream: TransformStream });
}

global({ DOMException: DOMException, DOMRect: DOMRect, DOMRectReadOnly: DOMRect,
  CSS: { supports: function (p, v) { if (v === undefined) { var m = /^\s*\(?\s*([-\w]+)\s*:\s*([^()]+?)\s*\)?\s*$/.exec(p); return m ? this.supports(m[1], m[2]) : !/container/.test(p); } if (N.cssKnown(p) !== 1 && p.slice(0, 2) !== "--") return false; var e = d.createElement("div"); e.style.setProperty(p, v); return e.style.getPropertyValue(p) !== ""; }, escape: function (s) { return String(s).replace(/[^a-zA-Z0-9_\-\u0080-\uFFFF]/g, "\\$&").replace(/^(\d)/, "\\3$1 "); }, registerProperty() {} } });

var MONTHS = ["January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"], DAYS = ["Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"];
function group(n, min, max) { var s = Math.abs(n).toFixed(max); if (max > min) { s = s.replace(/0+$/, ""); var dot = s.indexOf("."); var have = dot < 0 ? 0 : s.length - dot - 1; if (have < min) s = (dot < 0 ? s + "." : s) + "0".repeat(min - have); else if (s[s.length - 1] === ".") s = s.slice(0, -1); } var p = s.split("."); p[0] = p[0].replace(/\B(?=(\d{3})+$)/g, ","); return (n < 0 && +s !== 0 ? "-" : "") + p.join("."); }
class NumberFormat {
  constructor(l, o) { this.o = o || {}; }
  format(n) {
    var o = this.o; n = Number(n); if (isNaN(n)) return "NaN"; if (!isFinite(n)) return n < 0 ? "-\u221e" : "\u221e";
    var suffix = "", prefix = "";
    if (o.style === "percent") { n *= 100; suffix = "%"; }
    if (o.notation === "compact") { var u = [[1e12, "T"], [1e9, "B"], [1e6, "M"], [1e3, "K"]].find(x => Math.abs(n) >= x[0]); if (u) { n = n / u[0]; suffix = u[1]; } return group(n, 0, Math.abs(n) < 10 && u ? 1 : 0) + suffix; }
    var cur = o.style === "currency", min = o.minimumFractionDigits !== undefined ? o.minimumFractionDigits : cur ? 2 : 0, max = o.maximumFractionDigits !== undefined ? o.maximumFractionDigits : cur ? 2 : o.style === "percent" ? 0 : 3;
    if (cur) prefix = { USD: "$", EUR: "\u20ac", GBP: "\u00a3", JPY: "\u00a5" }[o.currency] || o.currency + "\u00a0";
    var s = group(n, min, Math.max(min, max)); return s[0] === "-" ? "-" + prefix + s.slice(1) + suffix : prefix + s + suffix;
  }
  formatToParts(n) { return [{ type: "integer", value: this.format(n) }]; }
  resolvedOptions() { return Object.assign({ locale: "en-US", numberingSystem: "latn" }, this.o); }
}
class DateTimeFormat {
  constructor(l, o) { this.o = o || {}; this.format = this.format.bind(this); }
  format(v) {
    var t = v === undefined ? new Date() : new Date(v), o = this.o, out = [];
    var hasDate = o.year || o.month || o.day || o.weekday || o.dateStyle, hasTime = o.hour || o.minute || o.second || o.timeStyle;
    if (hasDate || !hasTime) {
      var mo = o.month || (o.dateStyle === "long" || o.dateStyle === "full" ? "long" : o.dateStyle === "medium" ? "short" : "numeric"), y = o.year || !hasDate || o.dateStyle;
      var part = mo === "long" ? MONTHS[t.getMonth()] : mo === "short" ? MONTHS[t.getMonth()].slice(0, 3) : String(t.getMonth() + 1);
      var day = o.day || !o.month || o.dateStyle;
      var ds = mo === "long" || mo === "short" ? part + (day ? " " + t.getDate() : "") + (y ? (day ? ", " : " ") + t.getFullYear() : "") : part + (day ? "/" + t.getDate() : "") + (y ? "/" + t.getFullYear() : "");
      if (o.weekday || o.dateStyle === "full") ds = (o.weekday === "short" ? DAYS[t.getDay()].slice(0, 3) : DAYS[t.getDay()]) + ", " + ds;
      out.push(ds);
    }
    if (hasTime) { var h = t.getHours(), m = t.getMinutes(), h12 = !(o.hour12 === false || o.hourCycle === "h23"), s = (h12 ? (h % 12 || 12) : (h < 10 ? "0" : "") + h) + ":" + (m < 10 ? "0" : "") + m; if (o.second) { var sec = t.getSeconds(); s += ":" + (sec < 10 ? "0" : "") + sec; } if (h12) s += h < 12 ? " AM" : " PM"; out.push(s); }
    return out.join(", ");
  }
  formatToParts(v) { return [{ type: "literal", value: this.format(v) }]; }
  resolvedOptions() { return Object.assign({ locale: "en-US", calendar: "gregory", timeZone: "UTC", numberingSystem: "latn" }, this.o); }
}
class PluralRules { constructor(l, o) { this.o = o || {}; } select(n) { if (this.o.type === "ordinal") { var a = n % 10, b = n % 100; return a === 1 && b !== 11 ? "one" : a === 2 && b !== 12 ? "two" : a === 3 && b !== 13 ? "few" : "other"; } return n === 1 ? "one" : "other"; } resolvedOptions() { return { locale: "en-US", pluralCategories: ["one", "other"] }; } }
class Collator { constructor(l, o) { this.o = o || {}; this.compare = this.compare.bind(this); } compare(a, b) { a = String(a); b = String(b); if (this.o.numeric) { var x = parseFloat(a), y = parseFloat(b); if (!isNaN(x) && !isNaN(y) && x !== y) return x < y ? -1 : 1; } var la = a.toLowerCase(), lb = b.toLowerCase(); return la < lb ? -1 : la > lb ? 1 : a === b ? 0 : a > b ? -1 : 1; } resolvedOptions() { return { locale: "en-US" }; } }
class RelativeTimeFormat { constructor(l, o) { this.o = o || {}; } format(n, u) { u = String(u).replace(/s$/, ""); if (this.o.numeric === "auto" && n === 0) return u === "day" ? "today" : "this " + u; if (this.o.numeric === "auto" && Math.abs(n) === 1) return u === "day" ? (n < 0 ? "yesterday" : "tomorrow") : (n < 0 ? "last " : "next ") + u; var t = group(Math.abs(n), 0, 3) + " " + u + (Math.abs(n) === 1 ? "" : "s"); return n < 0 || Object.is(n, -0) ? t + " ago" : "in " + t; } formatToParts(n, u) { return [{ type: "literal", value: this.format(n, u) }]; } resolvedOptions() { return { locale: "en-US" }; } }
class ListFormat { constructor(l, o) { this.o = o || {}; } format(l) { var a = [...l], w = this.o.type === "disjunction" ? "or" : "and"; return a.length < 3 ? a.join(" " + w + " ") : a.slice(0, -1).join(", ") + ", " + w + " " + a[a.length - 1]; } }
class Locale { constructor(t) { var p = String(t).split(/[-_]/); this.language = p[0]; this.region = p.find(x => x.length === 2 && x !== p[0]); this.baseName = String(t); } toString() { return this.baseName; } }
var Intl = { NumberFormat: NumberFormat, DateTimeFormat: DateTimeFormat, PluralRules: PluralRules, Collator: Collator, RelativeTimeFormat: RelativeTimeFormat, ListFormat: ListFormat, Locale: Locale, getCanonicalLocales: l => [].concat(l || []) };
for (var C of [NumberFormat, DateTimeFormat, PluralRules, Collator, RelativeTimeFormat, ListFormat]) C.supportedLocalesOf = l => [].concat(l || []);
global({ Intl: Intl });
Object.defineProperty(Number.prototype, "toLocaleString", { value: function (l, o) { return new NumberFormat(l, o).format(this.valueOf()); }, writable: true, configurable: true });
(function () {
  var W = g, IP = W.HTMLInputElement && W.HTMLInputElement.prototype; if (!IP) return;
  function protos(names) { var r = []; for (var n of names) { var c = W["HTML" + n + "Element"]; if (c && r.indexOf(c.prototype) < 0) r.push(c.prototype); } return r; }
  function prop(P, k, get, set) { Object.defineProperty(P, k, { get: get, set: set, configurable: true, enumerable: true }); }
  function str(P, k, a) { if (k in P) return; a = a || k.toLowerCase(); prop(P, k, function () { return this.getAttribute(a) || ""; }, function (v) { this.setAttribute(a, v); }); }
  function bool(P, k, a) { if (k in P) return; a = a || k.toLowerCase(); prop(P, k, function () { return this.hasAttribute(a); }, function (v) { if (v) this.setAttribute(a, ""); else this.removeAttribute(a); }); }
  var TYPES = "hidden text search tel url email password date month week time datetime-local number range color checkbox radio file submit image reset button".split(" ");
  function typeOf(el) { var t = (el.getAttribute("type") || "").toLowerCase(); return TYPES.indexOf(t) < 0 ? "text" : t; }
  var DAY = 86400000;
  function pad(n, w) { n = String(n); while (n.length < (w || 2)) n = "0" + n; return n; }
  function utc(y, m, day) { var t = new Date(0); t.setUTCFullYear(y, m, day); return t.getTime(); }
  function monday1(y) { var j4 = utc(y, 0, 4); return j4 - ((new Date(j4).getUTCDay() + 6) % 7) * DAY; }
  function parseTime(s) { var m = /^(\d\d):(\d\d)(?::(\d\d)(?:\.(\d{1,3}))?)?$/.exec(s); if (!m || m[1] > 23 || m[2] > 59 || (m[3] || 0) > 59) return NaN; return m[1] * 3600000 + m[2] * 60000 + (m[3] || 0) * 1000 + Number(((m[4] || "") + "00").slice(0, 3)); }
  function toNum(t, s) {
    var m;
    if (t === "number" || t === "range") return /^-?(\d+|\d*\.\d+)([eE][-+]?\d+)?$/.test(s) && isFinite(+s) ? +s : NaN;
    if (t === "date") { m = /^(\d{4,})-(\d\d)-(\d\d)$/.exec(s); if (!m || +m[1] < 1) return NaN; var u = utc(+m[1], m[2] - 1, +m[3]), c = new Date(u); return c.getUTCMonth() === m[2] - 1 && c.getUTCDate() === +m[3] ? u : NaN; }
    if (t === "month") { m = /^(\d{4,})-(\d\d)$/.exec(s); return m && +m[1] > 0 && m[2] > 0 && m[2] < 13 ? (m[1] - 1970) * 12 + (m[2] - 1) : NaN; }
    if (t === "week") { m = /^(\d{4,})-W(\d\d)$/.exec(s); if (!m || +m[1] < 1 || m[2] < 1) return NaN; var v = monday1(+m[1]) + (m[2] - 1) * 7 * DAY; return v < monday1(+m[1] + 1) ? v : NaN; }
    if (t === "time") return parseTime(s);
    if (t === "datetime-local") { m = /^([^T ]+)[T ](.+)$/.exec(s); return m ? toNum("date", m[1]) + parseTime(m[2]) : NaN; }
    return NaN;
  }
  function timeStr(n) { var h = Math.floor(n / 3600000), mi = Math.floor(n / 60000) % 60, s = Math.floor(n / 1000) % 60, ms = n % 1000; return pad(h) + ":" + pad(mi) + (s || ms ? ":" + pad(s) + (ms ? "." + pad(ms, 3) : "") : ""); }
  function fromNum(t, n) {
    if (!isFinite(n)) return "";
    if (t === "number" || t === "range") return String(n);
    if (t === "time") return timeStr(((n % DAY) + DAY) % DAY);
    if (t === "month") return pad(1970 + Math.floor(n / 12), 4) + "-" + pad(((n % 12) + 12) % 12 + 1);
    var c = new Date(n); if (isNaN(c.getTime())) return "";
    var date = pad(c.getUTCFullYear(), 4) + "-" + pad(c.getUTCMonth() + 1) + "-" + pad(c.getUTCDate());
    if (t === "date") return date;
    if (t === "datetime-local") return date + "T" + timeStr(((n % DAY) + DAY) % DAY);
    var y = c.getUTCFullYear(); if (n >= monday1(y + 1)) y++; else if (n < monday1(y)) y--;
    return pad(y, 4) + "-W" + pad(Math.floor((n - monday1(y)) / (7 * DAY)) + 1);
  }
  var SCALE = { date: DAY, month: 1, week: 7 * DAY, time: 1000, "datetime-local": 1000, number: 1, range: 1 };
  var DEFSTEP = { date: 1, month: 1, week: 1, time: 60, "datetime-local": 60, number: 1, range: 1 };
  function limit(el, t, a) { var n = toNum(t, el.getAttribute(a) || ""); if (isNaN(n) && t === "range") n = a === "min" ? 0 : 100; return n; }
  function stepOf(el, t) { var s = (el.getAttribute("step") || "").toLowerCase(); if (s === "any") return 0; var n = parseFloat(s); return (n > 0 ? n : DEFSTEP[t]) * SCALE[t]; }
  function stepBase(el, t) { var n = toNum(t, el.getAttribute("min") || ""); if (isNaN(n)) n = toNum(t, el.getAttribute("value") || ""); return isNaN(n) ? (t === "week" ? -3 * DAY : 0) : n; }
  function offStep(el, t, n) { var s = stepOf(el, t); if (!s) return false; var q = (n - stepBase(el, t)) / s; return Math.abs(q - Math.round(q)) > 1e-7; }
  function sanitize(el, v) {
    var t = typeOf(el);
    if (t === "email") return el.hasAttribute("multiple") ? v.split(",").map(function (x) { return x.trim(); }).join(",") : v.replace(/[\r\n]/g, "").trim();
    if (t === "url") return v.replace(/[\r\n]/g, "").trim();
    if (t === "color") return /^#[0-9a-fA-F]{6}$/.test(v) ? v.toLowerCase() : "#000000";
    if (t === "range") {
      var lo = limit(el, t, "min"), hi = limit(el, t, "max"), n = toNum(t, v); if (hi < lo) hi = lo;
      if (isNaN(n)) n = (lo + hi) / 2; n = Math.min(Math.max(n, lo), hi);
      if (offStep(el, t, n)) { var s = stepOf(el, t), b = stepBase(el, t); n = b + Math.round((n - b) / s) * s; if (n > hi) n -= s; }
      return String(+n.toPrecision(15));
    }
    if (SCALE[t]) return isNaN(toNum(t, v)) ? "" : v;
    return v;
  }
  prop(IP, "value", function () {
    var t = typeOf(this), v = N.value(this);
    if (t === "color" || t === "range" || t === "email" || t === "url" || SCALE[t]) return sanitize(this, v);
    return v;
  }, function (v) { var t = typeOf(this); v = v === null ? "" : String(v); N.value(this, t === "file" ? v : sanitize(this, v)); });
  for (var k of ["min", "max", "step", "pattern", "placeholder", "autocomplete", "accept", "alt", "formTarget", "dirName"]) str(IP, k);
  for (var k of ["required", "multiple", "readOnly", "formNoValidate", "autofocus"]) bool(IP, k);
  prop(IP, "indeterminate", function () { return !!this.__indet; }, function (v) { Object.defineProperty(this, "__indet", { value: !!v, writable: true, configurable: true }); });
  prop(IP, "list", function () { var id = this.getAttribute("list"), e = id && d.getElementById(id); return e && e.tagName === "DATALIST" ? e : null; });
  prop(IP, "valueAsNumber", function () { var t = typeOf(this); return SCALE[t] ? toNum(t, this.value) : NaN; }, function (n) { var t = typeOf(this); if (!SCALE[t]) throw new DOMException("valueAsNumber does not apply", "InvalidStateError"); this.value = fromNum(t, n); });
  prop(IP, "valueAsDate", function () {
    var t = typeOf(this); if (t !== "date" && t !== "month" && t !== "week" && t !== "time") return null;
    var n = toNum(t, this.value); if (isNaN(n)) return null; return new Date(t === "month" ? utc(1970 + Math.floor(n / 12), ((n % 12) + 12) % 12, 1) : n);
  }, function (v) {
    var t = typeOf(this); if (t !== "date" && t !== "month" && t !== "week" && t !== "time") throw new DOMException("valueAsDate does not apply", "InvalidStateError");
    if (v === null) { this.value = ""; return; } var n = v.getTime(); this.value = fromNum(t, t === "month" ? (v.getUTCFullYear() - 1970) * 12 + v.getUTCMonth() : n);
  });
  function stepBy(el, k) {
    var t = typeOf(el); if (!SCALE[t] || !stepOf(el, t)) throw new DOMException("stepping does not apply", "InvalidStateError");
    var s = stepOf(el, t), lo = limit(el, t, "min"), hi = limit(el, t, "max"), n = toNum(t, el.value); if (isNaN(n)) n = 0;
    if (offStep(el, t, n)) { var b = stepBase(el, t); n = b + (k > 0 ? Math.ceil : Math.floor)((n - b) / s) * s; k += k > 0 ? -1 : 1; }
    n += k * s; if (!isNaN(lo) && n < lo) n = lo; if (!isNaN(hi) && n > hi) n = hi; el.value = fromNum(t, +n.toPrecision(15));
  }
  def(IP, { stepUp: function (n) { stepBy(this, n === undefined ? 1 : n | 0); }, stepDown: function (n) { stepBy(this, -(n === undefined ? 1 : n | 0)); } });

  var sel = new WeakMap(), textual = { text: 1, search: 1, tel: 1, url: 1, password: 1, textarea: 1 };
  for (var P of protos(["Input", "TextArea"])) (function (P) {
    function can(el) { return textual[el.tagName === "TEXTAREA" ? "textarea" : typeOf(el)]; }
    function get(el) { var s = sel.get(el), n = el.value.length; if (!s) return { a: n, b: n, dir: "none" }; return { a: Math.min(s.a, n), b: Math.min(s.b, n), dir: s.dir }; }
    function set(el, a, b, dir) { if (!can(el)) throw new DOMException("selection does not apply", "InvalidStateError"); b = Math.min(Math.max(0, b | 0), el.value.length); a = Math.min(Math.max(0, a | 0), b); sel.set(el, { a: a, b: b, dir: dir === "forward" || dir === "backward" ? dir : "none" }); }
    prop(P, "selectionStart", function () { return can(this) ? get(this).a : null; }, function (v) { var s = get(this); set(this, v, Math.max(v, s.b), s.dir); });
    prop(P, "selectionEnd", function () { return can(this) ? get(this).b : null; }, function (v) { var s = get(this); set(this, s.a, v, s.dir); });
    prop(P, "selectionDirection", function () { return can(this) ? get(this).dir : null; }, function (v) { var s = get(this); set(this, s.a, s.b, v); });
    def(P, { setSelectionRange: function (a, b, dir) { set(this, a, b, dir); }, select: function () { if (can(this)) set(this, 0, this.value.length); },
      setRangeText: function (text, a, b) { var s = get(this), v = this.value; if (a === undefined) { a = s.a; b = s.b; } this.value = v.slice(0, a) + text + v.slice(b); set(this, a, a + String(text).length); } });
  })(P);

  var custom = new WeakMap();
  function barred(el) {
    var tag = el.tagName; if (tag !== "INPUT" && tag !== "SELECT" && tag !== "TEXTAREA" && tag !== "BUTTON") return true;
    if (el.hasAttribute("disabled") || el.closest("datalist") || el.closest("fieldset[disabled]")) return true;
    if (tag === "BUTTON") return (el.getAttribute("type") || "submit").toLowerCase() !== "submit";
    if (tag === "INPUT") { var t = typeOf(el); return t === "hidden" || t === "button" || t === "reset" || el.hasAttribute("readonly"); }
    return tag === "TEXTAREA" && el.hasAttribute("readonly");
  }
  var EMAIL = /^[a-zA-Z0-9.!#$%&'*+\/=?^_`{|}~-]+@[a-zA-Z0-9]([a-zA-Z0-9-]{0,61}[a-zA-Z0-9])?(\.[a-zA-Z0-9]([a-zA-Z0-9-]{0,61}[a-zA-Z0-9])?)*$/;
  function radioGroup(el) { var n = el.getAttribute("name"); if (!n) return [el]; var root = el.form || d, r = []; for (var x of root.querySelectorAll("input")) if (typeOf(x) === "radio" && x.getAttribute("name") === n && x.form === el.form) r.push(x); return r; }
  function validity(el) {
    var s = { valueMissing: false, typeMismatch: false, patternMismatch: false, tooLong: false, tooShort: false, rangeUnderflow: false, rangeOverflow: false, stepMismatch: false, badInput: false, customError: !!custom.get(el), valid: true };
    var tag = el.tagName, t = tag === "INPUT" ? typeOf(el) : tag.toLowerCase(), v = tag === "INPUT" || tag === "TEXTAREA" || tag === "SELECT" ? el.value : "";
    if (el.hasAttribute("required")) {
      if (t === "checkbox") s.valueMissing = !el.checked;
      else if (t === "radio") s.valueMissing = !radioGroup(el).some(function (x) { return x.checked; });
      else if (t === "file") s.valueMissing = true;
      else if (tag !== "BUTTON" && t !== "range" && t !== "color") s.valueMissing = v === "";
    }
    if (v !== "") {
      if (t === "email") s.typeMismatch = !(el.hasAttribute("multiple") ? v.split(",") : [v]).every(function (x) { return EMAIL.test(x.trim()); });
      if (t === "url") s.typeMismatch = !/^[a-zA-Z][a-zA-Z0-9+.-]*:\S+$/.test(v);
      var p = el.getAttribute("pattern");
      if (p !== null && (t === "text" || t === "search" || t === "tel" || t === "url" || t === "email" || t === "password")) try { s.patternMismatch = !new RegExp("^(?:" + p + ")$").test(v); } catch (e) {}
      if (SCALE[t]) {
        var n = toNum(t, v), lo = toNum(t, el.getAttribute("min") || ""), hi = toNum(t, el.getAttribute("max") || "");
        if (n < lo) s.rangeUnderflow = true; if (n > hi) s.rangeOverflow = true; s.stepMismatch = offStep(el, t, n);
      }
    }
    for (var k in s) if (k !== "valid" && s[k]) s.valid = false;
    return s;
  }
  var MESSAGES = { valueMissing: "Please fill out this field.", typeMismatch: "Please enter a valid value.", patternMismatch: "Please match the requested format.", rangeUnderflow: "Value is too small.", rangeOverflow: "Value is too large.", stepMismatch: "Please enter an allowed value." };
  function check(el) { if (barred(el) || validity(el).valid) return true; el.dispatchEvent(new Event("invalid", { cancelable: true })); return false; }
  for (var P of protos(["Input", "Select", "TextArea", "Button", "FieldSet", "Output"])) (function (P) {
    prop(P, "willValidate", function () { return !barred(this); });
    prop(P, "validity", function () { return validity(this); });
    prop(P, "validationMessage", function () { if (barred(this)) return ""; var s = validity(this); if (s.customError) return custom.get(this); for (var k in MESSAGES) if (s[k]) return MESSAGES[k]; return ""; });
    def(P, { setCustomValidity: function (m) { custom.set(this, String(m)); }, checkValidity: function () { return check(this); }, reportValidity: function () { return check(this); } });
    prop(P, "labels", function () { var r = [], id = this.getAttribute("id"); for (var l of d.querySelectorAll("label")) if (l.getAttribute("for") === id && id ? true : !l.getAttribute("for") && l.querySelector("input,select,textarea,button") === this) r.push(l); return r; });
  })(P);
  var FP = W.HTMLFormElement.prototype;
  function checkForm(f) { var ok = true; for (var e of f.querySelectorAll("input,select,textarea,button")) if (!check(e)) ok = false; return ok; }
  def(FP, { checkValidity: function () { return checkForm(this); }, reportValidity: function () { return checkForm(this); } });
  bool(FP, "noValidate"); str(FP, "autocomplete");
  d.addEventListener("click", function (e) {
    var b = e.target && e.target.closest && e.target.closest("button,input"); if (!b || e.defaultPrevented || !b.form) return;
    var t = (b.getAttribute("type") || (b.tagName === "BUTTON" ? "submit" : "text")).toLowerCase();
    if ((t === "submit" || t === "image") && !b.form.hasAttribute("novalidate") && !b.hasAttribute("formnovalidate") && !checkForm(b.form)) e.preventDefault();
  });
  for (var P of protos(["Input", "Button"])) {
    str(P, "formMethod"); str(P, "formEnctype");
    if (!("formAction" in P)) prop(P, "formAction", function () { var a = this.getAttribute("formaction"); return a ? new URL(a, d.baseURI).href : g.location.href; }, function (v) { this.setAttribute("formaction", v); });
    bool(P, "formNoValidate"); bool(P, "autofocus");
  }

  function tokens(P, k, attr) {
    if (k in P) return;
    prop(P, k, function () {
      var el = this; function list() { return (el.getAttribute(attr) || "").split(/\s+/).filter(Boolean); } function put(l) { el.setAttribute(attr, l.join(" ")); }
      return { get length() { return list().length; }, get value() { return el.getAttribute(attr) || ""; }, item: function (i) { return list()[i] || null; }, contains: function (x) { return list().indexOf(x) >= 0; },
        add: function () { var l = list(); for (var x of arguments) if (l.indexOf(x) < 0) l.push(x); put(l); }, remove: function () { var a = Array.prototype.slice.call(arguments); put(list().filter(function (x) { return a.indexOf(x) < 0; })); },
        toggle: function (x) { if (this.contains(x)) { this.remove(x); return false; } this.add(x); return true; }, toString: function () { return this.value; }, forEach: function (f) { list().forEach(f); } };
    });
  }
  for (var P of protos(["Anchor", "Area"])) for (var k of ["protocol", "username", "password", "host", "hostname", "port", "pathname", "search", "hash", "origin"]) (function (P, k) {
    function url(el) { var h = el.getAttribute("href"); if (h === null) return null; try { return new URL(h, d.baseURI); } catch (e) { return null; } }
    Object.defineProperty(P, k, { configurable: true, enumerable: true,
      get: function () { var u = url(this); return u ? u[k] : k === "protocol" ? ":" : ""; },
      set: k === "origin" ? undefined : function (v) { var u = url(this); if (u) { u[k] = v; this.setAttribute("href", u.href); } } });
  })(P, k);
  if (!("baseURI" in Node.prototype)) Object.defineProperty(Node.prototype, "baseURI", { configurable: true, enumerable: true, get: function () {
    var b = d.querySelector("base[href]"); if (b) try { var u = new URL(b.getAttribute("href"), g.location.href); if (u.protocol !== "data:" && u.protocol !== "javascript:") return u.href; } catch (e) {} return g.location.href; } });
  for (var P of protos(["Anchor", "Area"])) { str(P, "download"); str(P, "ping"); str(P, "rel"); tokens(P, "relList", "rel"); }
  var v = W.HTMLVideoElement && W.HTMLVideoElement.prototype; if (v && !("poster" in v)) prop(v, "poster", function () { var a = this.getAttribute("poster"); return a ? new URL(a, d.baseURI).href : ""; }, function (x) { this.setAttribute("poster", x); });
  var dt = W.HTMLDetailsElement && W.HTMLDetailsElement.prototype; if (dt && dt !== HTMLElement.prototype) bool(dt, "open");
  var emptyRanges = { length: 0, start: function () { throw new DOMException("Index out of range", "IndexSizeError"); }, end: function () { throw new DOMException("Index out of range", "IndexSizeError"); } };
  for (var P of protos(["Video", "Audio", "Media"])) {
    bool(P, "autoplay"); bool(P, "controls"); bool(P, "playsInline", "playsinline"); bool(P, "disableRemotePlayback", "disableremoteplayback"); bool(P, "defaultMuted", "muted");
    str(P, "preload"); if (!("crossOrigin" in P)) prop(P, "crossOrigin", function () { return this.getAttribute("crossorigin"); }, function (v) { if (v === null) this.removeAttribute("crossorigin"); else this.setAttribute("crossorigin", v); });
    if (!("currentSrc" in P)) prop(P, "currentSrc", function () { var u = this.src || ((this.querySelector("source") || {}).src) || ""; try { return u ? new URL(u, d.baseURI).href : ""; } catch (e) { return u; } });
    def(P, { error: null, seeking: false, playbackRate: 1, defaultPlaybackRate: 1, played: emptyRanges, srcObject: null, preservesPitch: true });
    if (!("networkState" in P)) prop(P, "networkState", function () { return this.readyState ? 1 : this.currentSrc ? 2 : 0; });
    if (!("textTracks" in P)) prop(P, "textTracks", function () { var t = this._tracks; if (!t) { t = []; t.addEventListener = t.removeEventListener = function () {}; t.getTrackById = function () { return null; }; Object.defineProperty(this, "_tracks", { value: t, writable: true }); } return t; });
    def(P, { addTextTrack: function (kind, label, language) { var t = { kind: kind, label: label || "", language: language || "", mode: "hidden", cues: [], activeCues: [], addCue: function (c) { this.cues.push(c); }, removeCue: function (c) { var i = this.cues.indexOf(c); if (i >= 0) this.cues.splice(i, 1); }, addEventListener: function () {}, removeEventListener: function () {} }; this.textTracks.push(t); return t; } });
  }
  accessor(HTMLElement.prototype, "returnValue", function () { return this.localName === "dialog" ? this._returnValue || "" : undefined; }, function (v) { Object.defineProperty(this, this.localName === "dialog" ? "_returnValue" : "returnValue", { value: this.localName === "dialog" ? String(v) : v, writable: true, configurable: true }); });
  for (var P of protos(["Select"])) {
    if (!("selectedOptions" in P)) prop(P, "selectedOptions", function () { return this.localName === "select" ? Array.from(this.options).filter(function (o) { return o.selected; }) : undefined; });
    def(P, { item: function (i) { return this.options[i] || null; }, namedItem: function (n) { return Array.from(this.options).find(function (o) { return o.id === n || o.getAttribute("name") === n; }) || null; }, showPicker: function () {} });
  }
  var aria = "role ariaAtomic ariaAutoComplete ariaBusy ariaChecked ariaColCount ariaColIndex ariaColSpan ariaCurrent ariaDescription ariaDisabled ariaExpanded ariaHasPopup ariaHidden ariaInvalid ariaKeyShortcuts ariaLabel ariaLevel ariaLive ariaModal ariaMultiLine ariaMultiSelectable ariaOrientation ariaPlaceholder ariaPosInSet ariaPressed ariaReadOnly ariaRequired ariaRoleDescription ariaRowCount ariaRowIndex ariaRowSpan ariaSelected ariaSetSize ariaSort ariaValueMax ariaValueMin ariaValueNow ariaValueText".split(" ");
  aria.forEach(function (n) { var a = n === "role" ? "role" : "aria-" + n.slice(4).toLowerCase(); accessor(EP, n, function () { return this.getAttribute(a); }, function (v) { if (v === null || v === undefined) this.removeAttribute(a); else this.setAttribute(a, v); }); });
  var internals = new WeakSet();
  class ElementInternals {
    constructor(el) { this._el = el; this._flags = {}; this._message = ""; this.states = new Set(); aria.forEach(n => { this[n] = null; }); }
    get shadowRoot() { return this._el.shadowRoot; }
    get form() { return this._el.closest("form"); }
    get labels() { var id = this._el.id; return id ? Array.from(d.querySelectorAll("label")).filter(l => l.htmlFor === id) : []; }
    setFormValue(v) { this._value = v; }
    setValidity(flags, message) { this._flags = flags || {}; this._message = message || ""; }
    get validity() { var f = this._flags; return Object.assign({ valueMissing: false, typeMismatch: false, patternMismatch: false, tooLong: false, tooShort: false, rangeUnderflow: false, rangeOverflow: false, stepMismatch: false, badInput: false, customError: false }, f, { valid: !Object.keys(f).some(k => f[k]) }); }
    get validationMessage() { return this._message; }
    get willValidate() { return true; }
    checkValidity() { var ok = this.validity.valid; if (!ok) this._el.dispatchEvent(new Event("invalid", { cancelable: true })); return ok; }
    reportValidity() { return this.checkValidity(); }
  }
  global({ ElementInternals: ElementInternals });
  def(HTMLElement.prototype, { attachInternals: function () {
    if (this.localName.indexOf("-") < 0) throw new DOMException("attachInternals() is only for custom elements", "NotSupportedError");
    if (internals.has(this)) throw new DOMException("ElementInternals already attached", "NotSupportedError");
    internals.add(this); return new ElementInternals(this);
  } });
  def(DP, { exitFullscreen: function () { return Promise.resolve(); }, exitPointerLock: function () {}, exitPictureInPicture: function () { return Promise.resolve(); }, getAnimations: function () { return []; } });
  def(d, { fullscreenElement: null, webkitFullscreenElement: null, fullscreenEnabled: false, pointerLockElement: null, pictureInPictureElement: null, contentType: "text/html" });
  accessor(d, "documentURI", function () { return g.location.href; });
  def(g, { screenX: 0, screenY: 0, screenLeft: 0, screenTop: 0, frameElement: null });
  "abort afterprint beforeprint beforeunload blur canplay change click close contextmenu dblclick drag dragend dragenter dragleave dragover dragstart drop error focus hashchange input invalid keydown keypress keyup load loadeddata loadedmetadata message mousedown mouseenter mouseleave mousemove mouseout mouseover mouseup offline online pagehide pageshow paste copy cut play pause pointerdown pointermove pointerup pointercancel popstate rejectionhandled reset resize scroll select storage submit touchstart touchmove touchend transitionend animationend animationstart unhandledrejection unload visibilitychange wheel".split(" ").forEach(function (n) {
    var k = "on" + n; if (!(k in g)) Object.defineProperty(g, k, { value: null, writable: true, configurable: true, enumerable: true });
  });
  if (g.history && !("scrollRestoration" in g.history)) g.history.scrollRestoration = "auto";
  if (g.performance) def(g.performance, { toJSON: function () { return { timeOrigin: this.timeOrigin }; } });
  if (g.navigator) def(g.navigator, { userActivation: { isActive: false, hasBeenActive: false }, pdfViewerEnabled: false });
  var HPP = HTMLElement.prototype;
  if (!("accessKeyLabel" in HPP)) prop(HPP, "accessKeyLabel", function () { var k = this.getAttribute("accesskey"); return k ? "Alt+Shift+" + k.trim().charAt(0).toUpperCase() : ""; });
})();
(function () {
  var HTMLNS = "http://www.w3.org/1999/xhtml";
  function bad() { throw new DOMException("The index is not in the allowed range.", "IndexSizeError"); }
  function range(node, offset, count) { var s = node.data, o = offset >>> 0, c = count >>> 0; if (o > s.length) bad(); return [s, o, Math.min(s.length, o + c)]; }
  var CD = {
    appendData: function (x) { if (!arguments.length) throw new TypeError("1 argument required"); this.data = this.data + String(x); },
    insertData: function (o, x) { if (arguments.length < 2) throw new TypeError("2 arguments required"); var r = range(this, o, 0); this.data = r[0].slice(0, r[1]) + String(x) + r[0].slice(r[1]); },
    deleteData: function (o, c) { if (arguments.length < 2) throw new TypeError("2 arguments required"); var r = range(this, o, c); this.data = r[0].slice(0, r[1]) + r[0].slice(r[2]); },
    replaceData: function (o, c, x) { if (arguments.length < 3) throw new TypeError("3 arguments required"); var r = range(this, o, c); this.data = r[0].slice(0, r[1]) + String(x) + r[0].slice(r[2]); },
    substringData: function (o, c) { if (arguments.length < 2) throw new TypeError("2 arguments required"); var r = range(this, o, c); return r[0].slice(r[1], r[2]); }
  };
  if (g.CharacterData && g.CharacterData.prototype) def(g.CharacterData.prototype, CD);
  if (g.Text && g.Text.prototype) accessor(g.Text.prototype, "wholeText", function () {
    var n = this, r = ""; while (n.previousSibling && n.previousSibling.nodeType === 3) n = n.previousSibling;
    for (; n && n.nodeType === 3; n = n.nextSibling) r += n.data; return r;
  });

  var cache = new WeakMap();
  class Attr {
    constructor(el, name, value) { this._el = el; this._n = name; this._v = value; }
    get name() { return this._n; }
    get nodeName() { return this._n; }
    get localName() { return this._n.slice(this._n.indexOf(":") + 1); }
    get prefix() { var i = this._n.indexOf(":"); return i < 0 ? null : this._n.slice(0, i); }
    get namespaceURI() { var p = this.prefix; return p === "xml" ? "http://www.w3.org/XML/1998/namespace" : p === "xlink" ? "http://www.w3.org/1999/xlink" : p === "xmlns" || this._n === "xmlns" ? "http://www.w3.org/2000/xmlns/" : null; }
    get value() { if (this._el) { var v = this._el.getAttribute(this._n); return v === null ? "" : v; } return this._v; }
    set value(v) { if (this._el) this._el.setAttribute(this._n, String(v)); else this._v = String(v); }
    get nodeValue() { return this.value; }
    set nodeValue(v) { this.value = v === null ? "" : v; }
    get textContent() { return this.value; }
    set textContent(v) { this.value = v === null ? "" : v; }
    get ownerElement() { return this._el; }
    get ownerDocument() { return d; }
    get specified() { return true; }
    get nodeType() { return 2; }
    get baseURI() { return d.baseURI; }
    get parentNode() { return null; }
    get childNodes() { return []; }
  }
  global({ Attr: Attr });
  function node(el, name) {
    var m = cache.get(el); if (!m) cache.set(el, m = new Map());
    var a = m.get(name); if (!a || a._el !== el) m.set(name, a = new Attr(el, name, "")); return a;
  }
  function lower(el, name) { name = String(name); return el.namespaceURI === HTMLNS ? name.toLowerCase() : name; }
  var EP = g.Element.prototype;
  var names = function (el) { return el.getAttributeNames(); };
  def(EP, {
    getAttributeNode: function (name) { name = lower(this, name); return this.hasAttribute(name) ? node(this, name) : null; },
    getAttributeNodeNS: function (ns, local) { return this.getAttributeNode(local); },
    setAttributeNode: function (a) {
      if (!(a instanceof Attr)) throw new TypeError("not an Attr");
      if (a._el && a._el !== this) throw new DOMException("The attribute is in use by another element.", "InUseAttributeError");
      var old = this.getAttributeNode(a.name); if (old === a) return a;
      var value = a.value; if (old) { old._v = old.value; old._el = null; }
      this.setAttribute(a.name, value); a._el = this; var m = cache.get(this); if (!m) cache.set(this, m = new Map()); m.set(a.name, a); return old;
    },
    removeAttributeNode: function (a) {
      if (!a || a._el !== this || !this.hasAttribute(a.name)) throw new DOMException("The attribute is not here.", "NotFoundError");
      a._v = a.value; a._el = null; this.removeAttribute(a.name); cache.get(this).delete(a.name); return a;
    }
  });
  EP.setAttributeNodeNS = EP.setAttributeNode;
  function NamedNodeMap() { throw new TypeError("Illegal constructor"); }
  var P = Object.create(Array.prototype);
  def(P, {
    constructor: NamedNodeMap,
    item: function (i) { return this[i >>> 0] || null; },
    getNamedItem: function (n) { return this._el.getAttributeNode(n); }, getNamedItemNS: function (ns, n) { return this._el.getAttributeNode(n); },
    setNamedItem: function (a) { return this._el.setAttributeNode(a); }, setNamedItemNS: function (a) { return this._el.setAttributeNode(a); },
    removeNamedItem: function (n) { var a = this._el.getAttributeNode(n); if (!a) throw new DOMException("No attribute " + n, "NotFoundError"); return this._el.removeAttributeNode(a); },
    removeNamedItemNS: function (ns, n) { return this.removeNamedItem(n); }
  });
  NamedNodeMap.prototype = P;
  g.NamedNodeMap = NamedNodeMap;
  Object.defineProperty(EP, "attributes", { configurable: true, enumerable: true, get: function () {
    var el = this, list = names(el).map(function (n) { return node(el, n); });
    Object.setPrototypeOf(list, P); def(list, { _el: el });
    list.forEach(function (a) { if (!(a.name in list)) Object.defineProperty(list, a.name, { configurable: true, value: a }); });
    return list;
  } });
  def(DP, {
    createAttribute: function (name) { name = String(name); if (!name || /[\t\n\f\r \/=>\0]/.test(name)) throw new DOMException("Invalid attribute name", "InvalidCharacterError"); return new Attr(null, name.toLowerCase(), ""); },
    createAttributeNS: function (ns, name) { return new Attr(null, String(name), ""); },
    getElementsByTagNameNS: function (ns, local) { return byNS(this, ns, local); }
  });
  function byNS(root, ns, local) {
    ns = ns === null || ns === undefined ? "" : String(ns); local = String(local);
    var r = Array.prototype.filter.call(root.getElementsByTagName("*"), function (e) { return (ns === "*" || (e.namespaceURI || "") === ns) && (local === "*" || e.localName === local); });
    def(r, { item: function (i) { return r[i >>> 0] || null; }, namedItem: function (n) { return r.find(function (e) { return e.id === n || e.getAttribute("name") === n; }) || null; } });
    return r;
  }
  def(EP, { getElementsByTagNameNS: function (ns, local) { return byNS(this, ns, local); } });
  function locate(n, prefix) {
    if (prefix === "xml") return "http://www.w3.org/XML/1998/namespace";
    if (prefix === "xmlns") return "http://www.w3.org/2000/xmlns/";
    if (n.nodeType === 9) n = n.documentElement; else if (n.nodeType === 2) n = n.ownerElement; else if (n.nodeType !== 1) n = n.parentElement;
    for (; n && n.nodeType === 1; n = n.parentElement) {
      if (n.namespaceURI && (n.prefix || null) === prefix) return n.namespaceURI;
      var v = n.getAttribute(prefix === null ? "xmlns" : "xmlns:" + prefix); if (v !== null) return v || null;
    }
    return null;
  }
  def(g.Node.prototype, {
    lookupNamespaceURI: function (prefix) { return locate(this, prefix ? String(prefix) : null); },
    isDefaultNamespace: function (ns) { return (locate(this, null) || "") === (ns ? String(ns) : ""); },
    lookupPrefix: function (ns) {
      if (!ns) return null;
      for (var n = this.nodeType === 1 ? this : this.nodeType === 9 ? this.documentElement : this.parentElement; n && n.nodeType === 1; n = n.parentElement) {
        var list = n.getAttributeNames();
        for (var i = 0; i < list.length; i++) if (list[i].slice(0, 6) === "xmlns:" && n.getAttribute(list[i]) === ns) return list[i].slice(6);
      }
      return null;
    }
  });
  if (!("prefix" in EP)) accessor(EP, "prefix", function () { return null; });
  accessor(d, "inputEncoding", function () { return d.characterSet; });
})();
(function () {
  var URLENC = "application/x-www-form-urlencoded", ENC = [URLENC, "multipart/form-data", "text/plain"];
  var REFERRER = ["", "no-referrer", "no-referrer-when-downgrade", "same-origin", "origin", "strict-origin", "origin-when-cross-origin", "strict-origin-when-cross-origin", "unsafe-url"];
  var INPUT = "hidden text search tel url email password date month week time datetime-local number range color checkbox radio file submit image reset button".split(" ");
  function str(a) { return { get: function (el) { var v = el.getAttribute(a); return v === null ? "" : v; }, set: function (el, v) { el.setAttribute(a, String(v)); } }; }
  function bool(a) { return { get: function (el) { return el.hasAttribute(a); }, set: function (el, v) { if (v) el.setAttribute(a, ""); else el.removeAttribute(a); } }; }
  function url(a) { return { get: function (el) { var v = el.getAttribute(a); if (v === null) return ""; try { return new URL(v, d.baseURI).href; } catch (e) { return v; } }, set: str(a).set }; }
  function en(a, words, missing, invalid) {
    return { get: function (el) { var v = el.getAttribute(a); if (v === null) return missing; var w = v.toLowerCase(); for (var i = 0; i < words.length; i++) if (words[i] === w) return w; return invalid === undefined ? missing : invalid; }, set: str(a).set };
  }
  var cors = { get: function (el) { var v = el.getAttribute("crossorigin"); return v === null ? null : v.toLowerCase() === "use-credentials" ? "use-credentials" : "anonymous"; },
    set: function (el, v) { if (v === null || v === undefined) el.removeAttribute("crossorigin"); else el.setAttribute("crossorigin", String(v)); } };
  function int(a, dflt, min, strict) {
    return { get: function (el) { var v = el.getAttribute(a), m = v === null ? null : /^[\t\n\f\r ]*([-+]?[0-9]+)/.exec(v); if (!m) return dflt; var n = +m[1]; return n >= min && n <= 2147483647 ? n + 0 : dflt; },
      set: function (el, v) { v = Number(v); v = isFinite(v) ? Math.trunc(v) : 0; if (strict && v < min) throw new DOMException("The value is out of range", "IndexSizeError"); if (min >= 0) { v = v >>> 0; if (v > 2147483647 || v < min) v = dflt < 0 ? 0 : dflt; } el.setAttribute(a, String(v)); } };
  }
  function num(a, dflt, ok) {
    return { get: function (el) { var v = parseFloat(el.getAttribute(a)); return isFinite(v) && (!ok || ok(v)) ? v : dflt(el); },
      set: function (el, v) { v = Number(v); if (!isFinite(v)) throw new TypeError("The value is not a finite number"); if (!ok || ok(v)) el.setAttribute(a, String(v)); } };
  }
  function fixed(name) { return { get: function () { return name; }, set: function () {} }; }
  var R = {};
  function add(tags, prop, spec) { R[prop] = R[prop] || {}; tags.split(" ").forEach(function (t) { R[prop][t] = spec; }); }
  add("*", "dir", en("dir", ["ltr", "rtl", "auto"], ""));
  add("form", "method", en("method", ["get", "post", "dialog"], "get"));
  add("form", "enctype", en("enctype", ENC, URLENC)); add("form", "encoding", en("enctype", ENC, URLENC));
  add("input button", "formMethod", en("formmethod", ["get", "post", "dialog"], "", "get"));
  add("input button", "formEnctype", en("formenctype", ENC, "", URLENC));
  add("input button", "formTarget", str("formtarget"));
  add("form", "autocomplete", en("autocomplete", ["on", "off"], "on"));
  add("input select textarea", "autocomplete", str("autocomplete"));
  add("img a area iframe link script", "referrerPolicy", en("referrerpolicy", REFERRER, ""));
  add("img iframe", "loading", en("loading", ["lazy", "eager"], "eager"));
  add("img", "decoding", en("decoding", ["async", "sync", "auto"], "auto"));
  add("img audio video link script", "crossOrigin", cors);
  add("audio video", "preload", { get: function (el) { var v = el.getAttribute("preload"); if (v === null) return "metadata"; v = v.toLowerCase(); return v === "none" ? v : v === "" || v === "auto" ? "auto" : "metadata"; }, set: str("preload").set });
  add("track", "kind", en("kind", ["subtitles", "captions", "descriptions", "chapters", "metadata"], "subtitles", "metadata"));
  add("track", "srclang", str("srclang")); add("track", "default", bool("default")); add("track", "label", str("label"));
  add("img source", "srcset", str("srcset")); add("img source link", "sizes", str("sizes")); add("img", "lowsrc", url("lowsrc"));
  add("iframe", "srcdoc", str("srcdoc")); add("iframe", "allowFullscreen", bool("allowfullscreen")); add("audio video", "defaultMuted", bool("muted"));
  add("a area", "href", url("href"));
  add("object", "data", url("data")); add("object", "codeType", str("codetype")); add("object applet", "codeBase", url("codebase"));
  add("input textarea", "dirName", str("dirname")); add("input textarea", "placeholder", str("placeholder"));
  add("input textarea", "maxLength", int("maxlength", -1, 0, true)); add("input textarea", "minLength", int("minlength", -1, 0, true));
  add("input", "size", int("size", 20, 1, true)); add("select", "size", int("size", 0, 0)); add("hr font basefont", "size", str("size"));
  add("textarea", "cols", int("cols", 20, 1)); add("textarea", "rows", int("rows", 2, 1));
  add("frameset", "cols", str("cols")); add("frameset", "rows", str("rows"));
  add("img object", "hspace", int("hspace", 0, 0)); add("img object", "vspace", int("vspace", 0, 0)); add("marquee", "hspace", int("hspace", 0, 0)); add("marquee", "vspace", int("vspace", 0, 0));
  add("progress", "max", num("max", function () { return 1; }, function (v) { return v > 0; })); add("input", "max", str("max")); add("input", "min", str("min"));
  var zero = function () { return 0; }, one = function () { return 1; };
  function clamp(v, lo, hi) { return v < lo ? lo : v > hi ? hi : v; }
  var min = num("min", zero), max = num("max", one);
  function bounded(spec, dflt) { return { get: function (el) { var lo = min.get(el), hi = Math.max(lo, max.get(el)), v = parseFloat(el.getAttribute(spec)); return clamp(isFinite(v) ? v : dflt(lo, hi), lo, hi); }, set: num(spec, zero).set }; }
  add("meter", "min", min); add("meter", "max", { get: function (el) { return Math.max(min.get(el), max.get(el)); }, set: max.set });
  add("meter", "low", bounded("low", function (lo) { return lo; })); add("meter", "high", bounded("high", function (lo, hi) { return hi; })); add("meter", "optimum", bounded("optimum", function (lo, hi) { return (lo + hi) / 2; }));
  add("input", "type", en("type", INPUT, "text")); add("button", "type", en("type", ["submit", "reset", "button"], "submit"));
  add("select", "type", { get: function (el) { return el.hasAttribute("multiple") ? "select-multiple" : "select-one"; }, set: function () {} });
  add("textarea", "type", fixed("textarea")); add("fieldset", "type", fixed("fieldset")); add("output", "type", fixed("output"));
  add("a area link ol ul li script style source object embed param menu", "type", str("type"));
  var HP2 = g.HTMLElement.prototype, tagProto = {};
  function protoOfTag(t) { return tagProto[t] || (tagProto[t] = t === "*" ? HP2 : Object.getPrototypeOf(d.createElement(t))); }
  Object.keys(R).forEach(function (prop) {
    var byTag = R[prop], before = null;
    for (var o = HP2; o && !before; o = Object.getPrototypeOf(o)) before = Object.getOwnPropertyDescriptor(o, prop);
    var protos = []; Object.keys(byTag).forEach(function (t) { var p = protoOfTag(t); if (protos.indexOf(p) < 0) protos.push(p); });
    Object.keys(byTag).forEach(function (t) { N.unreflect(prop, t); });
    var acc = { configurable: true, enumerable: true,
      get: function () { var s = this.namespaceURI === "http://www.w3.org/1999/xhtml" && (byTag[this.localName] || byTag["*"]); if (s) return s.get(this); return before && before.get ? before.get.call(this) : undefined; },
      set: function (v) { var s = this.namespaceURI === "http://www.w3.org/1999/xhtml" && (byTag[this.localName] || byTag["*"]); if (s) return s.set(this, v); if (before && before.set) return before.set.call(this, v); Object.defineProperty(this, prop, { value: v, writable: true, configurable: true, enumerable: true }); } };
    protos.forEach(function (p) { Object.defineProperty(p, prop, acc); });
  });
})();
(function () {
  var node = "parentNode parentElement firstChild lastChild childNodes previousSibling nextSibling textContent nodeValue nodeName nodeType ownerDocument isConnected";
  var parent = "querySelector querySelectorAll children firstElementChild lastElementChild childElementCount append prepend replaceChildren";
  var child = "remove before after replaceWith previousElementSibling nextElementSibling";
  var element = parent + " " + child + " getAttribute setAttribute removeAttribute hasAttribute hasAttributes toggleAttribute getAttributeNames getAttributeNS setAttributeNS removeAttributeNS hasAttributeNS" +
    " getAttributeNode setAttributeNode removeAttributeNode getElementsByTagName getElementsByClassName getBoundingClientRect getClientRects scrollIntoView scroll scrollTo scrollBy closest matches" +
    " insertAdjacentHTML insertAdjacentElement insertAdjacentText attachShadow animate requestFullscreen innerHTML outerHTML id className classList slot shadowRoot assignedSlot attributes localName tagName namespaceURI prefix" +
    " scrollTop scrollLeft scrollWidth scrollHeight clientWidth clientHeight clientTop clientLeft";
  var list = {
    Node: node, Element: element, CharacterData: "data length " + child, Text: "splitText wholeText assignedSlot", DocumentFragment: parent + " getElementById",
    HTMLElement: "focus blur click innerText style dataset hidden title lang dir tabIndex offsetWidth offsetHeight offsetTop offsetLeft offsetParent children contains",
    SVGElement: "focus blur style dataset",
    Document: parent + " getElementById getElementsByTagName getElementsByClassName getElementsByName createElement createElementNS createTextNode createComment createDocumentFragment createEvent importNode adoptNode activeElement body head documentElement title"
  };
  if (g.DocumentFragment) Object.setPrototypeOf(ShadowRoot.prototype, g.DocumentFragment.prototype);
  var own = Object.prototype.hasOwnProperty;
  for (var I in list) {
    var P = g[I] && g[I].prototype; if (!P) continue;
    for (var n of list[I].split(" ")) {
      if (own.call(P, n)) continue;
      var from = P, d;
      while (from && !(d = Object.getOwnPropertyDescriptor(from, n))) from = Object.getPrototypeOf(from);
      if (!d) from = g.Node.prototype, d = Object.getOwnPropertyDescriptor(from, n) || (g.HTMLElement && Object.getOwnPropertyDescriptor(g.HTMLElement.prototype, n));
      if (d) Object.defineProperty(P, n, d); else N.reflect(P, n);
    }
  }
})();
})(window, __native);
