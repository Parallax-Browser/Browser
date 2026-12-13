#!/usr/bin/env python3
W, H, SS = 24, 32, 8
S = 1.25
ARROW = """
X
XX
X.X
X..X
X...X
X....X
X.....X
X......X
X.......X
X........X
X.........X
X......XXXXX
X...X..X
X..X X..X
X.X  X..X
XX    X..X
X     X..X
       X..X
       XXXX
""".strip("\n").split("\n")
HAND = """
     XX
    X..X
    X..X
    X..X
    X..X
    X..XXX
    X..X..XXX
    X..X..X..XX
    X..X..X..X.X
XXX X..X..X..X..X
X..XX........X..X
X...X...........X
 X..X...........X
  X.X...........X
  X.............X
   X............X
   X...........X
    X..........X
    X..........X
     X........X
     X........X
     XXXXXXXXXX
""".strip("\n").split("\n")

def cell(art, x, y):
    i, j = int(x), int(y)
    return art[j][i] if 0 <= j < len(art) and 0 <= i < len(art[j]) and x >= 0 and y >= 0 else " "

def render(art):
    luma, alpha = [], []
    for py in range(H):
        for px in range(W):
            a = l = s = 0.0
            for j in range(SS):
                for i in range(SS):
                    x, y = (px - 1 + (i + .5) / SS) / S, (py - 1 + (j + .5) / SS) / S
                    c = cell(art, x, y)
                    if c != " ":
                        a += 1
                        l += 0 if c == "X" else 255
                    s += sum(cell(art, x - dx, y - dy) != " " for dx, dy in ((1.4, 1.4), (2.0, 2.0), (1.0, 2.2))) / 3 * 0.28
            n = SS * SS
            fill, shadow = a / n, s / n
            out = fill + shadow * (1 - fill)
            luma.append(round(l / n / out) if out else 0)
            alpha.append(round(255 * min(1, out)))
    return luma, alpha

print("#define CURSOR_W %d\n#define CURSOR_H %d" % (W, H))
print("#define CURSOR_HOT_X 1\n#define CURSOR_HOT_Y 1\n#define HAND_HOT_X %d\n#define HAND_HOT_Y 1" % round(1 + 6 * S))
for prefix, art in (("cursor", ARROW), ("hand", HAND)):
    for name, data in zip(("luma", "alpha"), render(art)):
        print("static const unsigned char %s_%s[CURSOR_W * CURSOR_H] = {" % (prefix, name))
        for y in range(H):
            print("    " + ",".join(str(v) for v in data[y * W:(y + 1) * W]) + ",")
        print("};")
