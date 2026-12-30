"""check_draw.py -- t_draw の記録を読み、端末の画面があるべき姿と同じかを毎回調べる

  t_draw 種 回数 [wide] | PYTHONPATH=trogue の test python3 check_draw.py [--table]    (--table = 送ったバイト数の表も出す)
  t_draw 種 回数 local  | ... check_draw.py --local    (本体の画面。バイト列の代わりに、偽の画面のマスが来る)

あるべき画面は、手本のバイトの並びと色の組の表から、ここで別に計算する (vt_curses.c の答えは使わない)。
"""

import struct
import sys

from vt100 import BLANK, COLS, CONT, ROWS, TermError, VT100

QUIET, FULL, BEGIN = 1, 2, 4
REVERSE, BOLD = 1, 2
TEXT = 128              # t_draw.c の余白の 1 行

# curses の色の番号 → SGR。白と黒は端末の既定色
SGR = {-1: 39, 0: 39, 1: 31, 2: 32, 3: 33, 4: 94, 5: 35, 6: 36, 7: 39}


# 本体の画面。SGR の色 → _B_PUTMES の属性 (1 水色、2 黄、3 白、+4 強調、+8 反転)。計画の表のとおり
IOCS = {39: 3, 31: 6, 32: 5, 33: 2, 94: 1, 35: 7, 36: 1}
CON_COLS, CON_ROWS = 96, 32
HALF, LEAD, TRAIL = 0, 1, 2     # fake_con.h のマスの中身


class Term(VT100):
    """BEL を数える端末"""
    bells = 0

    def feed(self, data):
        parts = data.split(b"\a")
        self.bells += len(parts) - 1
        for p in parts:
            super().feed(p)


def want_row(cells, colors):
    """cells = (バイト, 組, 属性) の列"""
    row = []
    n = len(cells)
    while len(row) < n:
        x = len(row)
        ch, pair, attr = cells[x]
        color, back = colors[pair]
        look = (color, bool(attr & BOLD), back != bool(attr & REVERSE))
        if 0x81 <= ch <= 0x9F or 0xE0 <= ch <= 0xFC:
            low = cells[x + 1][0] if x + 1 < n else 0
            if 0x40 <= low <= 0xFC and low != 0x7F:
                row += [("%02x%02x" % (ch, low),) + look, (CONT,) + look]
                continue
            c = " "
        elif 0x20 <= ch <= 0x7E:
            c = chr(ch)
        elif 0xA1 <= ch <= 0xDF:
            c = chr(ch - 0xA1 + 0xFF61)
        else:
            c = "?"
        row.append((c,) + look)
    return row


def want_text(s, bold, width, cache={}):
    """余白の 1 行。s は 0 で終わるバイト列"""
    key = s, bold, width
    if key not in cache:
        if len(cache) > 20000:
            cache.clear()
        b = s.split(b"\0")[0][:width].ljust(width)
        cache[key] = want_row([(c, 0, BOLD if bold else 0) for c in b], [(39, False)])
    return cache[key]


def want_screen(cols, rows, game, side, log):
    """端末全体のあるべき画面。返り値は (行の列, 小さすぎるか)"""
    if cols < COLS or rows < ROWS:
        ask = "端末を 80x24 以上に広げてください".encode("cp932")
        w = min(cols, len(ask))
        first = want_text(ask, False, w) + [BLANK] * (cols - w)
        return [first] + [[BLANK] * cols] * (rows - 1), True
    right = min(cols - 82, 72) if cols >= 96 else 0
    out = []
    for y, r in enumerate(game):
        if right and y > 0:
            bold, s = side[y - 1]
            r = r + [BLANK] * 2 + want_text(s, bold, right)
        out.append(r + [BLANK] * (cols - len(r)))
    empty = [BLANK] * cols
    if rows > ROWS:
        out.append(empty)
    if rows > ROWS + 1:
        for s in log[-min(rows - ROWS - 1, 40):]:
            out.append(want_text(s, False, COLS) + [BLANK] * (cols - COLS))
    return out + [empty] * (rows - len(out)), False


def same(want, got):
    if want[0] == " " and not want[3]:
        return got[0] == " " and not got[3]     # 反転していない空白は、色も太字も見えない
    return want == got


def take(n):
    b = sys.stdin.buffer.read(n)
    if len(b) != n:
        sys.exit("check_draw: 記録が途中で終わった (t_draw が落ちた?)")
    return b


def take_sizes(terms):
    """端末の大きさの移り変わりを、途中の分も模擬の端末に起こす。返り値は (変わった回数, 変わって元に戻ったか)"""
    was = terms[0].cols, terms[0].rows
    n = 0
    for _ in range(struct.unpack("<H", take(2))[0]):
        size = struct.unpack("<HH", take(4))
        if size != (terms[0].cols, terms[0].rows):
            n += 1
            for t in terms:
                t.resize(*size)
    return n, n > 0 and was == (terms[0].cols, terms[0].rows)


def check_end(terms, raw):
    """endwin のあと: 端末の設定が戻り、余白には何も残らず、次の行が空いている"""
    for t in terms:
        try:
            t.feed(raw)
        except TermError as e:
            sys.exit("check_draw: 終了 (half=%s): %s\n  送ったもの %r" % (t.half, e, raw))
        small = t.cols < COLS or t.rows < ROWS
        bottom = min(1 if small else ROWS, t.rows - 1)  # 24 行目 (小さすぎるなら 1 行目) から改行した所
        state = (t.color, t.bold, t.rev, t.wrap, t.cursor_shown, t.region, t.lost, t.y, t.x)
        if state != (39, False, False, True, True, (0, t.rows - 1), False, bottom, 0):
            sys.exit("check_draw: 終わったあとの端末の状態が違う %r" % (state,))
        for y, row in enumerate(t.cell):
            rest = row if y >= min(ROWS, bottom) else row[COLS:]
            if any(not same(BLANK, c) for c in rest):
                sys.exit("check_draw: 終わったあとの %d 行目に残っている (%dx%d)" % (y, t.cols, t.rows))


def con_row(row):
    """あるべき 1 行を、偽の画面のマス (字, 種類, 属性) の列にする。属性 None = 反転でなければよい"""
    out = []
    for i, (c, color, bold, rev) in enumerate(row):
        attr = IOCS[color] | (4 if bold else 0) | (8 if rev else 0)
        if c == CONT:
            continue
        if len(c) == 4:
            lead, low = bytes.fromhex(c)
            if lead >= 0xF0:            # 本体では 1 桁の幅になる字なので、? が 2 つ出る
                out += [(0x3F, HALF, attr)] * 2
            else:
                out += [(lead, LEAD, attr), (low, TRAIL, attr)]
        elif c == " " and not rev:
            out.append((0x20, HALF, None))
        else:
            out.append((c.encode("cp932")[0], HALF, attr))
    return out


def con_same(want, got):
    if want[2] is None:
        return got[:2] == want[:2] and 1 <= got[2] < 8
    return want == got


class Console:
    """t_draw が出した、偽の本体の画面"""

    def __init__(self, raw):
        self.y, self.x, self.bells, self.puts = struct.unpack("<BBIH", raw[:8])
        w = 3 * CON_COLS
        self.rows = [raw[8 + y * w:8 + (y + 1) * w] for y in range(CON_ROWS)]


def con_check(want, con, last, fail, cache={}):
    """want は (字, 色, 太字, 反転) の行の列。last は使わない行 (32 行目) の、前の中身"""
    for y, w in enumerate(want):
        key = tuple(w), con.rows[y]
        if key in cache:
            continue
        if len(cache) > 20000:
            cache.clear()
        w, g = con_row(w), con.rows[y]
        for x in range(CON_COLS):
            if not con_same(w[x], tuple(g[3 * x:3 * x + 3])):
                fail("%d 行 %d 桁: あるべき %r / 出ている %r" % (y, x, w[x], tuple(g[3 * x:3 * x + 3])))
        cache[key] = True
    if last is not None and con.rows[len(want):] != last:
        fail("使わない行に書いた")


def junk_row(y):
    """fake_con_junk が埋めるもの"""
    out = b""
    for x in range(CON_COLS):
        wide = (y + x // 2) % 3 == 0
        out += bytes([(0xBF if x % 2 else 0x8A) if wide else 0x23, (TRAIL if x % 2 else LEAD) if wide else HALF,
                      14 if y % 2 else 3])
    return out


class Shift:
    """下の欄だけを見せる"""

    def __init__(self, con):
        self.rows = con.rows[ROWS:]


def main():
    local = "--local" in sys.argv
    con = None
    puts = 0
    terms = [Term("blank"), Term("junk")]
    frames = quiet = full = wide = bells = total = resizes = smalls = ends = backs = 0
    cache = {}
    while True:
        tag = take(4)
        if tag == b"DONE":
            break
        if tag == b"ENDW":
            ends += 1
            backs += take_sizes(terms)[1]
            if local:
                was, con = con, Console(take(struct.unpack("<I", take(4))[0]))
                fail = lambda msg: sys.exit("check_draw: 終わったあとの本体の画面: " + msg)
                con_check([[BLANK] * CON_COLS] * (lines - ROWS), Shift(con), None, fail)
                game = 3 * COLS
                if any(a[:game] != b[:game] for a, b in zip(con.rows[:ROWS], was.rows)) or con.rows[lines:] != was.rows[lines:]:
                    fail("ゲームの画面か、使わない行が変わった")
                for y, r in enumerate(con.rows[:ROWS]):
                    if any(not con_same((0x20, HALF, None), tuple(r[i:i + 3])) for i in range(game, 3 * CON_COLS, 3)):
                        fail("%d 行目の右に残っている" % y)
                if (con.y, con.x) != (ROWS, 0):
                    fail("カーソルが %d,%d" % (con.y, con.x))
                continue
            check_end(terms, take(struct.unpack("<I", take(4))[0]))
            continue
        assert tag == b"FRAM", tag
        nraw, flags, nbell, cy, cx, nl = struct.unpack("<IBBBBB", take(9))
        label = take(nl).decode()
        table = take(512)
        rows = [take(3 * COLS) for _ in range(ROWS)]
        cols, lines = struct.unpack("<HH", take(4))
        n, back = take_sizes(terms)
        resizes += n
        backs += back
        side = [(take(1) != b"\0", take(TEXT)) for _ in range(23)]
        nlog = take(1)[0]
        log = [take(TEXT) for _ in range(40)][:nlog]
        raw = take(nraw)
        frames += 1
        total += nraw
        bells += nbell
        if local:
            con = Console(raw)
            nraw = con.puts
            raw = b""
            puts += con.puts
        elif flags & BEGIN and not raw.startswith(b"\x1b[?7l"):
            sys.exit("check_draw: 最初に ESC[?7l を送っていない")

        def fail(msg, term=None):
            sys.exit("check_draw: %d 回目 (half=%s): %s\n  送ったもの %r" % (frames, term and term.half, msg, raw))

        if flags & QUIET:
            quiet += 1
            if nraw != (0 if local else nbell):
                fail("変わっていないのに送った")
        fgbg = struct.unpack("512b", table)
        colors = [(SGR[b], True) if b > 0 else (SGR[f], False) for f, b in zip(fgbg[:256], fgbg[256:])]
        want = []
        for r in rows:
            w = cache.get((r, table))
            if w is None:
                if len(cache) > 5000:
                    cache.clear()
                w = cache[r, table] = want_row([r[i:i + 3] for i in range(0, 3 * COLS, 3)], colors)
            wide += sum(c[0] == CONT for c in w)
            want.append(w)
        full += bool(flags & FULL)
        want, small = want_screen(cols, lines, want, side, log)
        smalls += small
        if local:
            # 使わない行には、始める前のごみが残っているはず
            con_check(want, con, [junk_row(y) for y in range(lines, CON_ROWS)], fail)
            if (con.y, con.x) != (cy, cx):
                fail("カーソルが %d,%d でなく %d,%d" % (cy, cx, con.y, con.x))
            if con.bells != bells:
                fail("ベルの数が違う %d / %d" % (bells, con.bells))
        for t in [] if local else terms:
            if (t.cols, t.rows) != (cols, lines):
                if not flags & BEGIN:           # 始め直すときだけ、別の端末になっている
                    fail("端末は %dx%d なのに、%dx%d のつもりで描いている" % (t.cols, t.rows, cols, lines), t)
                t.resize(cols, lines)
            if flags & FULL:
                t.garble(0, lines - 1)
            try:
                t.feed(raw)
            except TermError as e:
                fail(str(e), t)
            if t.region != (0, lines - 1):
                fail("スクロール範囲が戻っていない", t)
            if not small and (t.lost or t.pending or (t.y, t.x) != (cy, cx)):
                fail("カーソルが %d,%d でなく %d,%d (pending=%s)" % (cy, cx, t.y, t.x, t.pending), t)
            if t.bells != bells:
                fail("ベルの数が違う %d / %d" % (bells, t.bells), t)
            for y in range(lines):
                g, w = t.cell[y], want[y]
                if g != w:
                    for x in range(cols):
                        if not same(w[x], g[x]):
                            fail("%d 行 %d 桁: あるべき %r / 出ている %r" % (y, x, w[x], g[x]), t)
        if label and "--table" in sys.argv:
            print("  %-36s %5d %s" % (label, nraw, "回 (con_put)" if local else "バイト"))

    if local:
        print("t_draw: 本体の画面 %dx%d で %d 回の描画が一致 (うち何も描かない確認 %d 回、全部の描き直し %d 回、終了 %d 回、"
              "全角のべ %d 文字、平均 %.1f 個/回)" % (cols, lines, frames, quiet, full, ends, wide, puts / frames))
        return
    print("t_draw: %d 回の描画が一致 (うち何も送らない確認 %d 回、全部の描き直し %d 回、大きさの変更 %d 回、うち気づく前に戻った %d 回、"
          "小さすぎる画面 %d 回、終了 %d 回、全角のべ %d 文字、平均 %d バイト/回)"
          % (frames, quiet, full, resizes, backs, smalls, ends, wide, total // frames))


if __name__ == "__main__":
    main()
