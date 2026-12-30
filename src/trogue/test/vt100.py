"""vt100.py -- cp932 の端末の小さな模擬

わざと厳しくしてある。端末によって結果が変わる使い方 (右端に書いた直後の相対移動、反転のままの消去、
右端の 1 桁に全角、知らないエスケープ、スクロール範囲を変えた直後の相対移動、色や反転のまま流すことなど)
は、動いてしまわずに TermError にする。

大きさは cols, rows で決める (省けば 80x24)。

half: 全角の片側を上書きしたとき、もう片側がどうなるか
  'blank' = 空白になる / 'junk' = 何かのごみが残る
"""

COLS, ROWS = 80, 24
JUNK = "\ufffd"
CONT = ""               # 全角の後半
BLANK = (" ", 39, False, False)


class TermError(Exception):
    pass


class VT100:
    def __init__(self, half, cols=COLS, rows=ROWS):
        self.half = half
        self.cols, self.rows = cols, rows
        self.cell = [[BLANK] * cols for _ in range(rows)]
        self.y = self.x = 0
        self.lost = False           # カーソルの位置が端末しだいになっている
        self.pending = False        # 右端に書いた直後
        self.wrap = True
        self.cursor_shown = True
        self.region = (0, rows - 1)
        self.color, self.bold, self.rev = 39, False, False

    def garble(self, y0, y1):
        for y in range(y0, y1 + 1):
            self.cell[y] = [(JUNK, 31, True, True)] * self.cols

    # 窓の大きさが変わった。何がどこに残るかは端末しだいなので、全部ごみにする
    def resize(self, cols, rows):
        self.cols, self.rows = cols, rows
        self.cell = [None] * rows
        self.garble(0, rows - 1)
        self.region = (0, rows - 1)
        self.y = self.x = 0
        self.pending, self.lost = False, True

    def _need_place(self, what):
        if self.lost:
            raise TermError("カーソルの位置が端末しだいのときに " + what)

    # 全角の片側を失う桁 x の相方を壊す
    def _break(self, y, x):
        row = self.cell[y]
        ruin = BLANK if self.half == "blank" else (JUNK, 31, False, False)
        if row[x][0] == CONT and x > 0:
            row[x - 1] = ruin
            row[x] = BLANK
        elif x + 1 < self.cols and row[x + 1][0] == CONT:
            row[x + 1] = ruin

    def _put(self, ch, width):
        self._need_place("書いた")
        if self.pending:
            raise TermError("右端に書いた直後に続けて書いた")
        if self.x + width > self.cols:
            raise TermError("右端に全角")
        attr = (self.color, self.bold, self.rev)
        for i in range(width):
            self._break(self.y, self.x + i)
        self.cell[self.y][self.x] = (ch,) + attr
        if width == 2:
            self.cell[self.y][self.x + 1] = (CONT,) + attr
        self.x += width
        if self.x >= self.cols:
            if self.wrap and self.y == self.region[1]:
                raise TermError("折り返しありのまま右下に書いた")
            self.x = self.cols - 1
            self.pending = True

    def _sgr(self, params):
        for p in params or [0]:
            if p == 0:
                self.color, self.bold, self.rev = 39, False, False
            elif p == 1:
                self.bold = True
            elif p == 7:
                self.rev = True
            elif 30 <= p <= 37 or p == 39 or 90 <= p <= 97:
                self.color = p
            else:
                raise TermError("知らない SGR %d" % p)

    def _csi(self, body, final):
        if body.startswith("?"):
            if final not in "hl" or body[1:] not in ("7", "25"):
                raise TermError("知らない列 ESC[%s%s" % (body, final))
            if body[1:] == "7":
                self.wrap = final == "h"
            else:
                self.cursor_shown = final == "h"
            return
        try:
            par = [int(p) if p else 0 for p in body.split(";")] if body else []
        except ValueError:
            raise TermError("知らない列 ESC[%s%s" % (body, final))
        if final == "m":
            self._sgr(par)
            return
        if final == "H":
            y, x = (par + [0, 0])[:2]
            y, x = max(y, 1), max(x, 1)
            if y > self.rows or x > self.cols:
                raise TermError("画面の外へ移動 %d;%d" % (y, x))
            self.y, self.x, self.pending, self.lost = y - 1, x - 1, False, False
            return
        if final == "r":
            if par:
                # 1 行だけの範囲や画面の外は、無視する端末と丸める端末がある
                if len(par) != 2 or not 1 <= par[0] < par[1] <= self.rows:
                    raise TermError("おかしなスクロール範囲 ESC[%sr" % body)
                self.region = (par[0] - 1, par[1] - 1)
            else:
                self.region = (0, self.rows - 1)
            self.y = self.x = 0
            self.pending, self.lost = False, True       # 左上に動かない端末もある
            return
        clear_all = final == "J" and par == [2]
        if not clear_all:
            self._need_place("ESC[%s%s" % (body, final))
        if self.pending and not clear_all:
            raise TermError("右端に書いた直後の ESC[%s%s" % (body, final))
        n = max((par + [0])[0], 1)
        if final in "ABCD":
            y = self.y + {"A": -n, "B": n}.get(final, 0)
            x = self.x + {"C": n, "D": -n}.get(final, 0)
            if not (0 <= y < self.rows and 0 <= x < self.cols):
                raise TermError("画面の外へ移動 ESC[%s%s" % (body, final))
            self.y, self.x = y, x
        elif final in "JK":
            if self.rev:
                raise TermError("反転のまま消去")
            if final == "J":
                if par not in ([], [0], [2]):
                    raise TermError("知らない列 ESC[%sJ" % body)
                if not clear_all:
                    self._break(self.y, self.x)
                    self.cell[self.y][self.x:] = [BLANK] * (self.cols - self.x)
                top = 0 if clear_all else self.y + 1
                for y in range(top, self.rows):
                    self.cell[y] = [BLANK] * self.cols
            else:
                if par not in ([], [0]):
                    raise TermError("知らない列 ESC[%sK" % body)
                self._break(self.y, self.x)
                for x in range(self.x, self.cols):
                    self.cell[self.y][x] = BLANK
        else:
            raise TermError("知らない列 ESC[%s%s" % (body, final))

    def feed(self, data):
        i, n = 0, len(data)
        while i < n:
            c = data[i]
            i += 1
            if c == 0x1B:
                if i >= n or data[i] != 0x5B:
                    raise TermError("知らないエスケープ")
                j = i + 1
                while j < n and data[j] < 0x40:
                    j += 1
                if j >= n:
                    raise TermError("途中で切れたエスケープ")
                self._csi(data[i + 1:j].decode("ascii"), chr(data[j]))
                i = j + 1
            elif c == 8:
                self._need_place("BS")
                if self.pending or self.x == 0:
                    raise TermError("BS が端末しだいになる位置")
                self.x -= 1
            elif c == 13:
                self.x, self.pending = 0, False
            elif c == 10:
                self._need_place("LF")
                top, bottom = self.region
                if self.y == bottom:
                    if (self.color, self.bold, self.rev) != (39, False, False):
                        raise TermError("色や反転のまま流した")
                    if self.pending:
                        raise TermError("右端に書いた直後に流した")
                    self.cell[top:bottom + 1] = self.cell[top + 1:bottom + 1] + [[BLANK] * self.cols]
                elif self.y == self.rows - 1:
                    raise TermError("スクロール範囲より下の最下行で LF")
                else:
                    self.y += 1
                self.pending = False
            elif 0x20 <= c <= 0x7E:
                self._put(chr(c), 1)
            elif 0xA1 <= c <= 0xDF:
                self._put(bytes([c]).decode("cp932"), 1)
            elif 0x81 <= c <= 0x9F or 0xE0 <= c <= 0xFC:
                if i >= n:
                    raise TermError("全角の前半で終わった")
                t = data[i]
                i += 1
                if not 0x40 <= t <= 0xFC or t == 0x7F:
                    raise TermError("全角の後半でないバイト %02x %02x" % (c, t))
                self._put("%02x%02x" % (c, t), 2)
            else:
                raise TermError("端末に出せないバイト %02x" % c)
