#!/usr/bin/env python3
import math, os, random, re, subprocess, sys, tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TYPES = ["Int8Array", "Uint8Array", "Uint8ClampedArray", "Int16Array", "Uint16Array", "Int32Array", "Uint32Array",
         "Float32Array", "Float64Array"]
NUMS = ["0", "1", "2", "3", "7", "0.5", "-1", "100", "255", "256", "1e9", "4294967295", "-0.0", "0/0", "1/0", "1e20"]


class Gen:
    def __init__(self, seed, simple):
        self.r = random.Random(seed)
        self.simple = simple
        self.vars = ["a", "b", "c"]
        self.locals = []
        self.counters = []
        self.depth = 0
        self.uid = 0
        self.arrays = []

    def pick(self, seq):
        return self.r.choice(seq)

    def name(self):
        return self.pick(self.vars + self.locals)

    def read(self):
        return self.pick(self.vars + self.locals + self.counters)

    def index(self):
        k = self.r.random()
        if k < 0.4:
            return "(%s & %d)" % (self.read(), self.pick([7, 15, 31]))
        if k < 0.6:
            return self.read()
        if k < 0.7:
            return "%s + %s" % (self.read(), self.pick(["1", "2", "-1", "0.5"]))
        return str(self.r.randrange(-2, 40))

    def element(self):
        return "%s[%s]" % (self.pick(self.arrays)[0], self.index())

    def expr(self, d=0):
        k = self.r.random()
        if d > 3 or k < 0.18:
            return self.pick(NUMS) if self.r.random() < 0.4 else self.read()
        if k < 0.30:
            return self.element()
        if k < 0.55:
            op = self.pick(["+", "-", "*", "/", "%", "&", "|", "^", "<<", ">>", ">>>", "**"])
            left = self.expr(d + 1)
            if op == "**":
                left = "Math.abs(%s)" % left
                return "(%s ** %s)" % (left, self.pick(["2", "0.5", "-1", "3"]))
            return "(%s %s %s)" % (left, op, self.expr(d + 1))
        if k < 0.62:
            return "(%s(%s))" % (self.pick(["-", "+", "~"]), self.expr(d + 1))
        if k < 0.70:
            f = self.pick(["floor", "ceil", "abs", "sqrt", "round", "sin", "cos", "atan", "log", "exp"])
            return "Math.%s(%s)" % (f, self.expr(d + 1))
        if k < 0.74:
            f = self.pick(["max", "min"])
            return "Math.%s(%s)" % (f, ", ".join(self.expr(d + 1) for _ in range(self.r.randrange(1, 4))))
        if k < 0.80:
            return "(%s ? %s : %s)" % (self.cond(d + 1), self.expr(d + 1), self.expr(d + 1))
        if k < 0.83:
            return "(%s || %s)" % (self.expr(d + 1), self.expr(d + 1))
        if k < 0.87:
            return "(%s%s)" % (self.pick(["++", "--"]), self.name()) if self.r.random() < 0.5 else \
                   "(%s%s)" % (self.name(), self.pick(["++", "--"]))
        if k < 0.89:
            return "(%s%s)" % (self.element(), self.pick(["++", "--"]))
        if k < 0.91:
            return "(%s = %s)" % (self.name(), self.expr(d + 1))
        if k < 0.93:
            return self.pick(self.arrays)[0] + ".length"
        if not self.simple and k < 0.97:
            return self.pick(["o.x", "o.y", "o.get()", "f(%s)" % self.expr(d + 1), "'s' + %s" % self.expr(d + 1),
                              "(typeof %s)" % self.read(), "o['x']", "(%s ?? 3)" % self.read()])
        return "(%s, %s)" % ("%s += 1" % self.name(), self.expr(d + 1))

    def cond(self, d=0):
        k = self.r.random()
        if d > 2 or k < 0.6:
            op = self.pick(["<", ">", "<=", ">=", "==", "!=", "===", "!=="])
            return "%s %s %s" % (self.expr(d + 1), op, self.expr(d + 1))
        if k < 0.75:
            return "%s && %s" % (self.cond(d + 1), self.cond(d + 1))
        if k < 0.85:
            return "%s || %s" % (self.cond(d + 1), self.cond(d + 1))
        if k < 0.9:
            return "!(%s)" % self.cond(d + 1)
        return self.expr(d + 1)

    def block(self, n, in_loop):
        return "{ " + " ".join(self.stmt(in_loop) for _ in range(n)) + " }"

    def stmt(self, in_loop):
        self.depth += 1
        k = self.r.random()
        deep = self.depth > 3
        if k < 0.30 or deep and k < 0.7:
            s = "%s %s %s;" % (self.name(), self.pick(["=", "+=", "-=", "*=", "|=", "&=", "^=", "%=", "<<=", ">>=", ">>>="]),
                               self.expr())
        elif k < 0.45 or deep:
            s = "%s %s %s;" % (self.element(), self.pick(["=", "=", "+=", "-=", "*=", "|=", "^="]), self.expr())
        elif k < 0.55:
            s = "if (%s) %s%s" % (self.cond(), self.block(self.r.randrange(1, 3), in_loop),
                                  " else " + self.block(1, in_loop) if self.r.random() < 0.4 else "")
        elif k < 0.63:
            self.uid += 1
            i = "i%d" % self.uid
            kind = self.r.random()
            self.counters.append(i)
            n = self.r.randrange(0, 12)
            body = self.block(self.r.randrange(1, 4), True)
            self.counters.remove(i)
            if kind < 0.6:
                s = "for (%s %s = 0; %s < %d; %s++) %s" % (self.pick(["var", "let"]), i, i, n, i, body)
            elif kind < 0.8:
                s = "var %s = 0; while (%s++ < %d) %s" % (i, i, n, body)
            else:
                s = "var %s = 0; do %s while (++%s < %d);" % (i, body, i, n)
        elif k < 0.70 and in_loop:
            s = "if (%s) %s;" % (self.cond(), self.pick(["break", "continue"]))
        elif k < 0.76:
            self.uid += 1
            n = "l%d" % self.uid
            e = self.expr()
            self.locals.append(n)
            s = "{ %s %s = %s; %s }" % (self.pick(["let", "const"]), n, e, "%s += %s;" % (self.name(), n))
            self.locals.remove(n)
        elif k < 0.82:
            s = "var %s = %s;" % (self.name(), self.expr()) if self.r.random() < 0.3 else "%s = %s;" % (self.name(), self.element())
        elif not self.simple and k < 0.92:
            t = self.r.randrange(8)
            if t == 0:
                s = "switch (%s & 3) { case 0: %s case 1: %s break; case 2: { let q = 1; a += q; %s } default: %s }" % (
                    self.expr(), self.stmt(False), self.stmt(False), "break;", self.stmt(False))
            elif t == 1:
                s = "try { if (%s) throw %s; %s } catch (e) { c += e; %s }" % (self.cond(), self.expr(), self.stmt(in_loop), self.stmt(in_loop))
            elif t == 2:
                s = "try { %s } finally { %s }" % (self.stmt(in_loop), self.stmt(False))
            elif t == 3:
                s = "for (var k in o) if (typeof o[k] === 'number') %s += o[k];" % self.name()
            elif t == 4:
                s = "for (const v of [%s, %s]) %s += v;" % (self.expr(), self.expr(), self.name())
            elif t == 5:
                s = "o.%s %s %s;" % (self.pick(["x", "y"]), self.pick(["=", "+=", "-="]), self.expr())
            elif t == 6:
                self.uid += 1
                i = "j%d" % self.uid
                s = "L%d: for (let %s = 0; %s < 4; %s++) { g.push(() => %s); if (%s) continue L%d; if (%s) break L%d; }" % (
                    self.uid, i, i, i, i, self.cond(), self.uid, self.cond(), self.uid)
            else:
                s = "[a, b] = [%s, %s];" % (self.expr(), self.expr())
        else:
            s = "%s%s;" % (self.name(), self.pick(["++", "--"]))
        self.depth -= 1
        return s

    def program(self):
        self.arrays = [("T%d" % i, self.pick(TYPES + ["Array"])) for i in range(3)]
        head = []
        for n, t in self.arrays:
            size = self.pick([4, 16, 33])
            if t == "Array":
                head.append("var %s = []; for (var q = 0; q < %d; q++) %s.push(q * %s);" % (n, size, n, self.pick(["1", "3", "0.5"])))
            else:
                head.append("var %s = new %s(%d); for (var q = 0; q < %d; q++) %s[q] = q * %s;" % (
                    n, t, size, size, n, self.pick(["1", "-3", "70000", "0.25"])))
        body = []
        self.locals, self.counters = [], ["i"]
        for _ in range(self.r.randrange(1, 5)):
            body.append(self.stmt(True))
        out = "['' + a, '' + b, '' + c%s, %s].join('|')" % (
            "" if self.simple else ", o.x, o.y, g.length, g.map(h => h()).join()",
            ", ".join("%s.join()" % n for n, _ in self.arrays))
        setup = "" if self.simple else \
            "var o = { x: 1, y: 2, get: function () { return this.x; } }, g = []; function f(v) { return v + 1; }"
        return ("(function () { %s var a = %s, b = %s, c = 1; %s\n"
                "for (var i = 0; i < 150; i++) { %s }\n return %s; })()" % (
                    setup, self.pick(["0", "1.5", "-7"]), self.pick(["2", "1000"]), " ".join(head), " ".join(body), out))


def close(want, got):
    a, b = re.split("([|,])", want), re.split("([|,])", got)
    if len(a) != len(b):
        return False
    for x, y in zip(a, b):
        if x == y:
            continue
        try:
            if not math.isclose(float(x), float(y), rel_tol=1e-12):
                return False
        except ValueError:
            return False
    return True


def main():
    count = int(sys.argv[1]) if len(sys.argv) > 1 else 1000
    first = int(sys.argv[2]) if len(sys.argv) > 2 else 1
    jsrun = os.environ.get("JSRUN", os.path.join(ROOT, "build", "jsrun")).split()
    settings = [("tree", "1", "1", ""), ("bytecode", "0", "1", "always"), ("bytecode+jit", "0", "0", "always"),
                ("tree+jit", "1", "0", "")]
    failed = 0
    with tempfile.TemporaryDirectory() as tmp:
        src = os.path.join(tmp, "p.js")
        node = os.path.join(tmp, "n.js")
        for seed in range(first, first + count):
            prog = Gen(seed, seed % 2 == 0).program()
            with open(src, "w") as f:
                f.write(prog)
            with open(node, "w") as f:
                f.write("console.log(" + prog + ")")
            try:
                want = subprocess.run(["node", node], capture_output=True, text=True, timeout=20)
            except subprocess.TimeoutExpired:
                continue
            if want.returncode:
                continue
            tree = None
            for label, nobc, nojit, bc in settings:
                env = dict(os.environ, DISABLE_BYTECODE=nobc, DISABLE_JIT=nojit, BYTECODE=bc)
                try:
                    got = subprocess.run(jsrun + [src], capture_output=True, text=True, timeout=60, env=env)
                    out = got.stdout.strip() if got.returncode in (0, 1) else "crash %d %s" % (got.returncode, got.stderr[-300:])
                except subprocess.TimeoutExpired:
                    out = "timeout"
                same = close(want.stdout.strip(), out) if tree is None else out == tree
                if tree is None and not same and re.search(r"Math\.(sin|cos|atan|log|exp)|\*\*", prog):
                    same = not out.startswith(("crash", "timeout"))
                tree = out if tree is None else tree
                if not same:
                    failed += 1
                    print("seed %d [%s]\n  node: %s\n  got:  %s" % (seed, label, want.stdout.strip()[:300], out[:300]), flush=True)
                    break
            if failed >= 12:
                break
    print("jit_fuzz: %d programs, %d differ" % (seed - first + 1, failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
