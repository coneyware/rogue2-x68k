"""check_screen.py -- t_game の raw の記録を読み、命令待ちのたびに端末の画面があるべき姿と同じかを調べる

  PYTHONPATH=rogue2 の test/vt:trogue の test python3 check_screen.py 記録...

地図の部分は文字だけを比べる (色と反転は test/vt で調べる)。余白は太字まで比べる。
あるべき画面は、ゲームの変数から t_game が書いたものと、端末の大きさから作る。
"""

import sys

from check_draw import BLANK, COLS, ROWS, same, want_row, want_screen
from vt100 import TermError, VT100

PLAIN = [(39, False)]
NARROW = 18             # 右の欄がこの桁数より狭ければ、短い書き方になる


def side_text(text, head, tail, width):
    """右の欄の 1 行。狭ければ、名前 (head) の後ろを漢字を割らずに切って、個数と数字 (tail) を残す"""
    if width >= NARROW:
        return text
    head, tail = head.split(b"\0")[0], tail.split(b"\0")[0]
    room = max(width - len(tail), 3)
    n = 0
    while n < len(head):
        w = 2 if (0x81 <= head[n] <= 0x9F or 0xE0 <= head[n] <= 0xFC) and n + 1 < len(head) else 1
        if n + w > room:
            break
        n += w
    return head[:n] + tail


def records(path):
    """('O', バイト列) ('R', 桁, 行) ('F', 前の命令, 階, 控えた数, 画面, カーソル, 右の欄, 下の欄)"""
    b = memoryview(open(path, "rb").read())
    at = 0

    def num():
        nonlocal at
        at += 3
        return int.from_bytes(b[at - 3:at], "little")

    def take(n):
        nonlocal at
        at += n
        return bytes(b[at - n:at])
    while at < len(b):
        k = take(1)
        if k == b"O":
            yield "O", take(num())
        elif k == b"R":
            yield "R", num(), num()
        else:
            assert k == b"F", k
            cmd, level, n = take(1)[0], num(), num()
            rows = [take(COLS) for _ in range(ROWS)]
            cur = tuple(take(2))
            side = [(take(1) != b"\0", take(100), take(72), take(28)) for _ in range(23)]
            yield "F", cmd, level, n, rows, cur, side, [take(80) for _ in range(take(1)[0])]


def check(path, half):
    """返り値は (調べた画面の数, 右の欄があった数, そのうち短い書き方の数, 下の欄があった数, 80x24 より小さくした回数, 右の欄に入りきらなかった数,
    気づく前に元の大きさに戻った回数)"""
    t = None
    frames = sides = shorts = logs = smalls = more = backs = 0
    cache = {}
    late = False                # 大きさが変わったあと、まだ描き直していない
    drawn = None                # 最後に描いたときの大きさ
    for r in records(path):
        if r[0] == "R":
            if t is None:
                t = VT100(half, r[1], r[2])
            else:
                t.resize(r[1], r[2])
                smalls += r[1] < COLS or r[2] < ROWS
                late = True
        elif r[0] == "O":
            backs += late and drawn == (t.cols, t.rows)
            late, drawn = False, (t.cols, t.rows)
            try:
                t.feed(r[1].replace(b"\a", b""))
            except TermError as e:
                sys.exit("%s: %d 画面のあと: %s" % (path, frames, e))
        else:
            _, cmd, level, n, rows, cur, side, log = r
            if late:
                sys.exit("%s: %d 画面目: 大きさが変わったのに描き直していない" % (path, frames))
            game = []
            for y in rows:
                if y not in cache:
                    cache[y] = want_row([(c, 0, 0) for c in y], PLAIN)
                game.append(cache[y])
            width = t.cols - 82
            side = [(bold, side_text(text, head, tail, width)) for bold, text, head, tail in side]
            want, small = want_screen(t.cols, t.rows, game, side, log)
            frames += 1
            on = not small and t.cols >= 96
            sides += on
            shorts += on and width < NARROW
            more += on and side[22][1].startswith("ほか".encode("cp932"))
            logs += not small and t.rows > ROWS + 1 and bool(log)
            for y, w in enumerate(want):
                for x, c in enumerate(w):
                    g = t.cell[y][x]
                    if g != c and (g[0] != c[0] if y < ROWS and x < COLS and not small else not same(c, g)):
                        sys.exit("%s: %d 画面目 (%dx%d) %d 行 %d 桁: あるべき %r / 出ている %r"
                                 % (path, frames, t.cols, t.rows, y, x, c, g))
            if not small and ((t.y, t.x) != cur or t.pending or t.lost):
                sys.exit("%s: %d 画面目: カーソルが %r でなく %r" % (path, frames, cur, (t.y, t.x)))
    return frames, sides, shorts, logs, smalls, more, backs


if __name__ == "__main__":
    total = [0] * 7
    for i, p in enumerate(sys.argv[1:]):
        total = [a + b for a, b in zip(total, check(p, ("blank", "junk")[i % 2]))]
    print("%d 画面 (右の欄 %d、うち短い形 %d、下の欄 %d、小さくした %d、入りきらない %d、気づく前に戻った %d)" % tuple(total))
