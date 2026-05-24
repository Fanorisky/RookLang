"""Write a random Rook program that is valid and ends. The argument is the seed."""

import random, sys

R = random.Random(int(sys.argv[1]))
T = ["Int", "Float", "Float32", "Bool", "String", "P", "Node"]
A = {
    "[Int]": "Int",
    "[Float]": "Float",
    "[Float32]": "Float32",
    "[Bool]": "Bool",
    "[String]": "String",
    "[P]": "P",
    "[Node]": "Node",
}
ALL = T + list(A)
out = []


class Fn:
    def __init__(s, name, params, ret):
        s.name, s.params, s.ret = name, params, ret
        s.co = False


fns = []
uid = 0


def fresh():
    global uid
    uid += 1
    return f"v{uid}"


class G:
    def __init__(s, f):
        s.f = f
        s.scopes = [[(n, t, True) for n, t in f.params]]
        s.loop = 0
        s.calls = 0
        s.lines = []
        s.ind = 1
        s.temp = 0

    def vars(s, t, mut=False):
        return [n for sc in s.scopes for n, u, m in sc if u == t and (m or not mut)]

    def emit(s, x):
        s.lines.append("    " * s.ind + x)

    def idx(s, a, d=0):
        r = R.random()
        if r < 0.002:
            return s.e("Int", d + 2)
        return f"(({s.e('Int',d+2)}) & 255) % {a}.length"

    def call(s, t):
        c = [f for f in fns if f.ret == t]
        if not c or s.calls >= 3 or s.loop > 1:
            return None
        s.calls += 1
        f = R.choice(c)
        return f"{f.name}({', '.join(s.e(p,3) for _,p in f.params)})"

    def lit(s, t):
        if t == "Int":
            return R.choice(
                [
                    str(R.randint(-9, 9)),
                    str(R.randint(0, 300)),
                    str(R.randint(-(2**40), 2**40)),
                    "9223372036854775807",
                    "(-9223372036854775807 - 1)",
                    "1",
                    "0",
                    "2",
                    "255",
                    "4096",
                ]
            )
        if t == "Float":
            return R.choice(
                ["0.0", "-0.0", "1.5", f"{R.uniform(-100,100):.3f}", "1e300", "0.1", "1e-310", "4.0"]
            )
        if t == "Float32":
            return f"float32({R.choice(['0.0','0.1','-2.5','1e30','3.0',f'{R.uniform(-50,50):.2f}'])})"
        if t == "Bool":
            return R.choice(["true", "false"])
        if t == "String":
            return R.choice(['""', '"a"', '"bc"', '"héllo"'])

    def e(s, t, d=0):
        v = s.vars(t)
        r = R.random()
        if v and (r < 0.35 or d > 4 and t in v):
            return R.choice(v)
        if d > 3:
            if v:
                return R.choice(v)
            if t == "P":
                return "P(1, 2.5, float32(0.5))"
            if t == "Node":
                return "Node(3, 1.5)"
            if t in A:
                return (
                    "none"
                    + {
                        "[Int]": "I",
                        "[Float]": "F",
                        "[Float32]": "S",
                        "[Bool]": "B",
                        "[String]": "T",
                        "[P]": "P",
                        "[Node]": "N",
                    }[t]
                    + "()"
                )
            return s.lit(t)
        if r < 0.45:
            c = s.call(t)
            if c:
                return c
        E = lambda u: s.e(u, d + 1)
        # Element or field.
        if r < 0.6 and t not in A:
            a = s.vars(f"[{t}]")
            if a:
                a = R.choice(a)
                return f"{a}[{s.idx(a,d)}]"
        if r < 0.72:
            q = []
            if t == "Int" and s.loop < 2:
                for n in s.vars("Fn"):
                    q.append(n + "(%Int)")
            for n in s.vars("P"):
                q += {"Int": [n + ".x"], "Float": [n + ".y"], "Float32": [n + ".s"]}.get(t, [])
            for n in s.vars("Node"):
                q += {
                    "Int": [n + ".v", n + ".step(%Int)" if s.loop < 2 else n + ".v", n + ".twice()"],
                    "Float": [n + ".w", n + ".weigh(%Float)"],
                    "[Int]": [n + ".items"],
                    "P": [n + ".p"],
                    "String": [n + ".name()"],
                }.get(t, [])
            for u in A:
                if t == "Int":
                    for n in s.vars(u):
                        q.append(n + ".length")
            if q:
                q = R.choice(q)
                return (
                    q.replace("%Int", E("Int"))
                    if "%Int" in q
                    else q.replace("%Float", E("Float")) if "%Float" in q else q
                )
        k = R.random()
        if t == "Int":
            if k < 0.4:
                return f"({E('Int')} {R.choice('+ - * & | ^ + -'.split())} {E('Int')})"
            if k < 0.5:
                return f"({E('Int')} {R.choice('/%')} {R.choice([str(R.choice([1,2,3,5,7,8,10,16,-1,-3,-8,100,1000003])),'('+E('Int')+' | 1)',E('Int') if R.random()<.02 else '7'])})"
            if k < 0.6:
                return f"({E('Int')} {R.choice(['<<','>>'])} ({E('Int')} & 63))"
            if k < 0.65:
                return f"-({E('Int')})"
            if k < 0.7:
                return f"~({E('Int')})"
            if k < 0.71:
                return f"int({R.choice(['sin','cos'])}({E('Float')}) * 100.0)"
            return s.lit(t)
        if t == "Float":
            if k < 0.5:
                return (
                    f"({E('Float')} {R.choice('+-*')} {E('Float')})"
                    if R.random() < 0.8
                    else f"({E('Float')} / {E('Float') if R.random()<.01 else '(abs('+E('Float')+') + 1.0)'})"
                )
            if k < 0.56:
                return f"-({E('Float')})"
            if k < 0.62:
                return f"float({E('Int')})"
            if k < 0.68:
                return f"{R.choice(['sqrt','floor','ceil','abs'])}({E('Float')})"
            if k < 0.74:
                return f"{R.choice(['min','max'])}({E('Float')}, {E('Float')})"
            if k < 0.8:
                return f"(0.0 + {E('Float32')})"
            return s.lit(t)
        if t == "Float32":
            if k < 0.5:
                return (
                    f"({E('Float32')} {R.choice('+-*')} {E('Float32')})"
                    if R.random() < 0.9
                    else f"({E('Float32')} / float32(3.5))"
                )
            if k < 0.6:
                return f"-({E('Float32')})"
            if k < 0.75:
                return f"float32({E('Float')})"
            return s.lit(t)
        if t == "Bool":
            if k < 0.65:
                u = R.choice(["Int", "Int", "Float", "Float32"])
                return f"({E(u)} {R.choice('< <= > >= == !='.split())} {E(u)})"
            if k < 0.8:
                return f"({E('Bool')} {R.choice(['&&','||'])} {E('Bool')})"
            if k < 0.87:
                return f"!({E('Bool')})"
            if k < 0.93:
                return f"({E('String')} == {E('String')})"
            if k < 0.96 and s.vars("Node"):
                return f"({E('Node')} == {E('Node')})"
            return s.lit(t)
        if t == "String":
            if k < 0.4 and s.loop < 2:
                return f"cut({E('String')} + {E('String')})"
            if k < 0.6:
                return f"str({E(R.choice(['Int','Float','Float32','Bool']))})"
            return s.lit(t)
        if t == "P":
            return f"P({E('Int')}, {E('Float')}, {E('Float32')})"
        if t == "Node":
            return R.choice(
                [
                    f"Node({E('Int')}, {E('Float')})",
                    f"Leaf({E('Int')}, {E('Float')})",
                    f"Twig({E('Int')}, {E('Float')})",
                ]
            )
        u = A[t]
        return "[" + ", ".join(E(u) for _ in range(R.randint(1, 4))) + "]"

    def block(s, n):
        s.scopes.append([])
        s.ind += 1
        for _ in range(n):
            s.stmt()
        s.ind -= 1
        s.scopes.pop()

    def stmt(s):
        r = R.random()
        if r < 0.3:
            t = R.choice(ALL)
            n = fresh()
            e = s.e(t)
            s.emit(f"var {n}: {t} = {e}")
            s.scopes[-1].append((n, t, True))
            return
        if r < 0.5:
            t = R.choice(["Int", "Int", "Float", "Float32", "Bool", "String", "P", "Node"])
            v = s.vars(t, True)
            if v:
                n = R.choice(v)
                if t in ("Int", "Float", "Float32") and R.random() < 0.5:
                    s.emit(f"{n} {R.choice(['+=','-=','*='])} {s.e(t)}")
                else:
                    s.emit(f"{n} = {s.e(t)}")
            return
        if r < 0.68:
            a = [(n, u) for u in A for n in s.vars(u)]
            if not a:
                return
            n, u = R.choice(a)
            k = R.random()
            t = A[u]
            if k < 0.4:
                s.emit(f"{n}[{s.idx(n)}] = {s.e(t,1)}")
            elif k < 0.7:
                s.emit(f"if {n}.length < 40 {{ {n}.push({s.e(t,1)}) }}")
            elif k < 0.76:
                s.emit(f"if {n}.length > 1 {{ {n}.pop() }}")
            elif k < 0.8:
                s.emit(f"if {n}.length > 2 {{ {n}.remove(1) }}")
            elif u == "[P]":
                s.emit(
                    f"{n}[{s.idx(n)}].{R.choice(['x += '+s.e('Int',1),'y *= '+s.e('Float',1),'s -= '+s.e('Float32',1)])}"
                )
            elif u == "[Node]":
                s.emit(
                    f"{n}[{s.idx(n)}].{R.choice(['v += '+s.e('Int',1),'w = '+s.e('Float',1),'p.x = '+s.e('Int',1)])}"
                )
            return
        if r < 0.74:
            v = s.vars("P", True)
            w = s.vars("Node")
            if v and R.random() < 0.5:
                s.emit(
                    f"{R.choice(v)}.{R.choice(['x = '+s.e('Int'),'y = '+s.e('Float'),'s = '+s.e('Float32')])}"
                )
            elif w:
                s.emit(
                    f"{R.choice(w)}.{R.choice(['v = '+s.e('Int'),'w += '+s.e('Float'),'p = '+s.e('P'),'items = '+s.e('[Int]')])}"
                )
            return
        if r < 0.84:
            s.emit(f"if {s.e('Bool')} {{")
            s.block(R.randint(1, 3))
            if R.random() < 0.5:
                s.emit("} else {")
                s.block(R.randint(1, 3))
            s.emit("}")
            return
        if r < 0.95 and s.loop < 3:
            i = fresh()
            s.loop += 1
            k = R.random()
            if k < 0.6:
                a = [n for u in A for n in s.vars(u)]
                hi = f"{R.choice(a)}.length" if a and R.random() < 0.5 else str(R.randint(1, 9))
                s.emit(f"for {i} in {R.choice(['0','0','1'])}..{hi} {{")
                s.scopes.append([(i, "Int", False)])
                s.block(R.randint(1, 4))
                s.scopes.pop()
            elif k < 0.8 and s.vars("[Float]") + s.vars("[P]") + s.vars("[Int]"):
                u = R.choice([u for u in ("[Float]", "[P]", "[Int]") if s.vars(u)])
                a = R.choice(s.vars(u))
                s.emit(f"let c{i} = {a}.length")
                s.emit(f"for {i} in 0..c{i} {{")
                s.emit(f"    if {i} >= {a}.length {{ break }}")
                s.scopes.append([(i, "Int", False)])
                s.block(R.randint(1, 4))
                s.scopes.pop()
            else:
                s.emit(f"var {i} = {R.randint(2,9)}")
                s.emit(f"while {i} > 0 && {s.e('Bool')} {{")
                s.emit(f"    {i} -= {R.randint(1,2)}")
                s.scopes.append([(i, "Int", False)])
                s.block(R.randint(1, 4))
                s.scopes.pop()
            s.emit("}")
            s.loop -= 1
            return
        if r < 0.97 and s.loop:
            s.emit(f"if {s.e('Bool')} {{ {R.choice(['continue','break'])} }}")
            return
        if s.f.co and R.random() < 0.7:
            s.emit(f"yield {s.e(s.f.ret)}")
            return
        if r < 0.975:
            n, k = fresh(), fresh()
            s.emit(f"let {n} = fn({k}: Int) -> Int {{")
            l = s.loop
            s.loop = 2
            s.scopes.append([(k, "Int", False)])
            f, s.f = s.f, Fn("", [], "Int")
            s.block(R.randint(1, 2))
            s.emit(f"    return {s.e('Int',1)}")
            s.f = f
            s.scopes.pop()
            s.loop = l
            s.emit("}")
            s.scopes[-1].append((n, "Fn", False))
            return
        if r < 0.98 and s.f.co:
            s.emit(f"if {s.e('Bool')} {{ return }}")
            return
        if r < 0.98:
            s.emit(f"if {s.e('Bool')} {{ return {s.e(s.f.ret)} }}")
            return
        if r < 0.99:
            s.emit("collect()")


H = """struct P {
    var x: Int
    var y: Float
    var s: Float32
}
class Node {
    var v: Int
    var w: Float
    var p: P = P(1, 2.0, float32(3.0))
    var items: [Int] = [1, 2]
    constructor(v: Int, w: Float) {
        this.v = v
        this.w = w
    }
    fn step(k: Int) -> Int { return this.v + k }
    fn weigh(k: Float) -> Float { return this.w * k }
    fn name() -> String { return "node" }
    fn twice() -> Int { return this.step(this.v) * 2 }
}
class Leaf extends Node {
    var extra: Int
    constructor(v: Int, w: Float) {
        super(v, w)
        this.extra = v ^ 21
    }
    override fn step(k: Int) -> Int {
        this.extra += k
        return this.extra - this.v
    }
    override fn name() -> String { return "leaf ${this.extra}" }
}
class Twig extends Leaf {
    constructor(v: Int, w: Float) { super(v + 1, w) }
    override fn weigh(k: Float) -> Float { return this.w - k }
}
fn cut(s: String) -> String {
    if s.length > 40 { return "long" }
    return s
}
fn noneI() -> [Int] { return [4] }
fn noneF() -> [Float] { return [0.5] }
fn noneS() -> [Float32] { return [float32(0.5)] }
fn noneB() -> [Bool] { return [true] }
fn noneT() -> [String] { return ["x"] }
fn noneP() -> [P] { return [P(1, 2.0, float32(3.0))] }
fn noneN() -> [Node] { return [Node(1, 2.0), Leaf(5, 0.5)] }
fn showP(p: P) -> String { return "${p.x} ${p.y} ${p.s}" }
fn showNode(n: Node) -> String { return "${n.name()} ${n.v} ${n.w} ${showP(n.p)} ${n.items.length} ${n.step(3)}" }
"""


def show(t, e):
    if t == "P":
        return f"showP({e})"
    if t == "Node":
        return f"showNode({e})"
    return f"str({e})"


cos = []
for k in range(R.randint(3, 9)):
    ps = [(fresh(), R.choice(ALL)) for _ in range(R.choice([0, 1, 2, 3, 3, 4, 10]))]
    f = Fn(f"f{k}", ps, R.choice(ALL))
    g = G(f)
    f.co = R.random() < 0.3
    out.append(
        f"{'coroutine ' if f.co else ''}fn {f.name}({', '.join(n+': '+t for n,t in ps)}) -> {f.ret} {{"
    )
    # Parameters cannot be assigned in some positions, so copy them.
    g.scopes = [[(n, t, False) for n, t in ps], []]
    for _ in range(R.randint(3, 14)):
        g.stmt()
    if f.co:
        for _ in range(3):
            g.emit(f"yield {g.e(f.ret)}")
            g.stmt()
        cos.append(f)
    else:
        g.emit(f"return {g.e(f.ret)}")
        fns.append(f)
    out += g.lines + ["}"]
main = G(Fn("main", [], "Int"))
for f in fns:
    for _ in range(3):
        a = []
        for _, t in f.params:
            a.append(main.e(t, 2))
        r = fresh()
        main.emit(f"let {r} = {f.name}({', '.join(a)})")
        main.calls = 0
        if f.ret in A:
            main.emit(f'print("{f.name} ${{{r}.length}}")')
            main.emit(f"for q in {r} {{ print({show(A[f.ret],'q')}) }}")
        else:
            main.emit(f'print("{f.name} ${{{show(f.ret,r)}}}")')
for f in cos:
    for _ in range(2):
        g = fresh()
        n = fresh()
        main.emit(f"let {g} = {f.name}({', '.join(main.e(t,2) for _,t in f.params)})")
        main.calls = 0
        v = f"str({g}.value().length)" if f.ret in A else show(f.ret, g + ".value()")
        main.emit(f"var {n} = 0")
        main.emit(
            f"while {n} < 20 && {g}.resume() {{ {n} += 1 print({v}) }}".replace("+= 1 print", "+= 1; print")
        )
sys.stdout.reconfigure(encoding="utf-8", newline="\n")
print(H + "\n".join(out) + "\nfn main() {\n" + "\n".join(main.lines) + "\n}")
