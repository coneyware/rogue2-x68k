/*
 * vt_curses.c -- telnet の先の VT100 端末か、本体の画面に描く小さな curses (curses.h と vt.h の実装)
 *
 * telnet の端末とのやりとりは tty_io.h、本体の画面とキーボードは con_x68k.h の関数だけで行う。
 * DOS や IOCS や TST には直接触らない。どちらを使うかは initscr が決め、local に入れる。
 * 本体では VT100 の列を作らず、変わった桁を求めたところ (draw_span) から con_put に分かれる。
 * 描画の差分とキーの組み立ては、前に作った trogue (別のローグの移植) のために自分で書いたものをもとにしている。
 *
 * ゲームは画面を 1 バイトずつ読み書きするので、cells には Shift-JIS をバイトのまま置き、
 * 全角の組は送るときに行の先頭から決める (build_cells)。片側だけになったものは、そこで空白か '?' になる。
 *
 * 広い端末の余り (右の欄と下の欄) は、cells とは別に side と log_text に持つ。ゲームからは見えない。
 * 端末に出ているはずの画面 phys だけが、余りも含めた大きさになっている。
 */
#include <stdlib.h>
#include <string.h>
#include "curses.h"
#include "vt.h"
#include "tty_io.h"
#include "con_x68k.h"

#define ROWS        24          /* 画面の大きさ (固定) */
#define TCOLS       80

#define SIDE_X      82          /* 右の欄の左端の桁 (0 から) */
#define SIDE_Y      1           /* 右の欄の上端の行。メッセージの行には出さない */
#define SIDE_MAX    72          /* 右の欄の幅の上限 */
#define SIDE_COLS   96          /* 端末の幅がこれ以上なら、右の欄を出す */
#define LOG_Y       (ROWS + 1)  /* 下の欄の上端の行。1 行あける */
#define LOG_MAX     40          /* 下の欄の行数の上限で、控えておく件数 */
#define PCOLS       (SIDE_X + SIDE_MAX)         /* 使う範囲の上限。端末がこれより大きければ、外は空けておく */
#define PROWS       (LOG_Y + LOG_MAX)

#define SEQ_WAIT    30          /* ESC の続きや全角の後半を待つ時間 (1/100 秒) */
#define HANGUP_EVERY 100        /* 切断を調べる間隔 (1/100 秒) */
#define IDLE_LIMIT  (30L * 60 * 100)    /* キーが来ないまま切断とみなす時間 (1/100 秒) */
#define SEQ_MAX     256         /* 1 つの列として読むバイト数の上限 */
#define READ_MAX    1024        /* キーにならないバイトを 1 回に読む上限 */
#define KEY_ARROW   0x100       /* 本体の矢印キー。これに h j k l を足して、バイトと区別する */
#define KEY_BUF     256         /* 終わるときに捨てる、本体のキーの数の上限 */

#define ESC         0x1b
#define ATTR_MASK   (A_COLOR | A_REVERSE | A_BOLD)
#define CELL_MASK   (A_CHARTEXT | ATTR_MASK)

struct vt_window
{
  int unused;                   /* 窓は画面全体の 1 枚だけ。stdscr と curscr を見分けられればよい */
};

static struct vt_window std_win, cur_win;
WINDOW *stdscr = &std_win, *curscr = &cur_win;
int LINES = ROWS, COLS = TCOLS;

static int started;             /* initscr から endwin まで */
static int local;               /* 本体の画面に描いている。0 = telnet の端末 */
static int dead;                /* VT_HANGUP / VT_IDLE。0 でなくなったら、終わるまで戻らない */
static int muted;               /* 何も送らない */
static const char *init_error = "";

/* ---------------- 端末に送る ---------------- */

static char out_buf[1024];
static int out_len;

static void
out_send (void)
{
  if (out_len > 0 && !muted)
    tty_write (out_buf, out_len);
  out_len = 0;
}

static void
out_ch (int c)
{
  if (out_len >= (int) sizeof (out_buf))
    out_send ();
  out_buf[out_len++] = (char) c;
}

static void
out_str (const char *s)
{
  while (*s)
    out_ch (*s++);
}

static void
out_num (int n)
{
  if (n >= 10)
    out_num (n / 10);
  out_ch ('0' + n % 10);
}

/* ---------------- 色 ---------------- */
/*
 * 端末の背景は白か黒か分からないので、背景色は指定せず、どちらでも読める文字色だけを使う。
 *   - 白と黒は既定色 (39)
 *   - 青は 94 (34 は黒背景で読みにくい)
 *   - 背景に色のある組は、その色の反転 (7) にする
 */
#define COL_MASK    0x07        /* 見た目 (look) の下位 3 ビット = 色 */
#define LOOK_BOLD   0x08
#define LOOK_REV    0x10
#define LOOK_NONE   0xff        /* 端末の今の属性が分からない */

static const unsigned char col_sgr[8] = { 39, 31, 32, 33, 94, 35, 36, 39 };
static unsigned char pair_look[256];    /* 色の組 → 見た目。0 = 既定色 (init_pair していない組も) */

/* 本体の字の色は、パレットを変えない限り水色・黄・白だけ。残りは強調で区別する */
static const unsigned char col_con[8] = {
  CON_WHITE, CON_YELLOW | CON_BOLD, CON_CYAN | CON_BOLD, CON_YELLOW,
  CON_CYAN, CON_WHITE | CON_BOLD, CON_CYAN, CON_WHITE
};

/* ---------------- セルの操作 ---------------- */

static chtype cells[ROWS][TCOLS];
static unsigned char touched[ROWS];     /* 前に送ってから変わった行 */
static int at_y, at_x;
static int at_corner;           /* 右下に書いたまま動いていない (本物と同じく、直後の clrtoeol で消さない) */
static chtype cur_attr;
static int phys_valid;          /* 0 = 次は画面を消して全部送る */

static int
is_lead (int c)
{
  return (c >= 0x81 && c <= 0x9f) || (c >= 0xe0 && c <= 0xfc);
}

static int
is_trail (int c)
{
  return c >= 0x40 && c <= 0xfc && c != 0x7f;
}

static void
touch_all (void)
{
  int y;

  for (y = 0; y < ROWS; y++)
    touched[y] = 1;
}

static void
set_cell (int y, int x, chtype c)
{
  if (cells[y][x] != c)
    {
      cells[y][x] = c;
      touched[y] = 1;
    }
}

static void
blank_all (void)
{
  int y, x;

  for (y = 0; y < ROWS; y++)
    for (x = 0; x < TCOLS; x++)
      cells[y][x] = ' ';
  touch_all ();
  at_y = at_x = at_corner = 0;
}

int
start_color (void)
{
  return OK;
}

/* 端末の既定色をそのまま使うので、何もしない */
int
assume_default_colors (int fg, int bg)
{
  (void) fg;
  (void) bg;
  return OK;
}

int
init_pair (short pair, short fg, short bg)
{
  int look;

  if (pair < 1 || pair > 255 || fg < -1 || fg > COLOR_WHITE || bg < -1 || bg > COLOR_WHITE)
    return ERR;
  look = bg > COLOR_BLACK ? bg | LOOK_REV : fg > COLOR_BLACK ? fg : 0;
  if ((look & COL_MASK) == COLOR_WHITE)
    look &= ~COL_MASK;
  if (pair_look[pair] != look)
    {
      pair_look[pair] = (unsigned char) look;
      touch_all ();
    }
  return OK;
}

int
move (int y, int x)
{
  if (y < 0 || y >= ROWS || x < 0 || x >= TCOLS)
    return ERR;
  at_y = y;
  at_x = x;
  at_corner = 0;
  return OK;
}

/* 今の位置に c を置いて進む。右端の次は次の行の先頭。右下では動かずに ERR */
static int
put_cell (chtype c)
{
  set_cell (at_y, at_x, c);
  if (at_x < TCOLS - 1)
    {
      at_x++;
      return OK;
    }
  if (at_y == ROWS - 1)
    {
      at_corner = 1;
      return ERR;
    }
  at_y++;
  at_x = 0;
  return OK;
}

int
addch (chtype ch)
{
  chtype attr;
  int c, x;

  if (ch & ~CELL_MASK)
    ch &= A_CHARTEXT;           /* 符号つきの char が広がったもの */
  c = (int) (ch & A_CHARTEXT);
  attr = (cur_attr | ch) & (A_REVERSE | A_BOLD);
  attr |= (ch & A_COLOR) ? ch & A_COLOR : cur_attr & A_COLOR;

  switch (c)
    {
    case '\n':
      clrtoeol ();
      if (at_y == ROWS - 1)
        return ERR;
      return move (at_y + 1, 0);
    case '\r':
      return move (at_y, 0);
    case '\b':
      return move (at_y, at_x > 0 ? at_x - 1 : 0);
    case '\t':
      if (at_x >= TCOLS - 8 && at_y < ROWS - 1)
        {
          clrtoeol ();          /* 本物は、右端にかかるタブだけ属性なしの空白にする */
          return move (at_y + 1, 0);
        }
      for (x = 8 - at_x % 8; x > 0; x--)
        if (put_cell (attr | ' ') == ERR)
          return ERR;
      return OK;
    case 0:
      c = ' ';
      break;
    default:
      if (c < 0x20 || c == 0x7f)
        c = '?';
    }
  return put_cell (attr | (chtype) c);
}

int
mvaddch (int y, int x, chtype ch)
{
  return move (y, x) == ERR ? ERR : addch (ch);
}

/* 全角が右端で分かれるときは、右端を空白にして、組のまま次の行に送る */
int
addstr (const char *s)
{
  const unsigned char *p = (const unsigned char *) s;

  if (p == NULL)
    return ERR;
  while (*p)
    {
      if (is_lead (p[0]) && is_trail (p[1]))
        {
          if (at_x == TCOLS - 1 && addch (' ') == ERR)
            return ERR;
          addch (*p++);         /* 右端ではないので、必ず入る */
        }
      if (addch (*p++) == ERR)
        return ERR;
    }
  return OK;
}

int
mvaddstr (int y, int x, const char *s)
{
  return move (y, x) == ERR ? ERR : addstr (s);
}

/* 本物と同じく、カーソルも動く */
chtype
mvinch (int y, int x)
{
  return move (y, x) == ERR ? (chtype) ERR : cells[y][x];
}

int
vt_getyx (int which)
{
  return which == 0 ? at_y : at_x;
}

int
clear (void)
{
  blank_all ();
  phys_valid = 0;
  return OK;
}

int
clrtoeol (void)
{
  int x;

  if (at_corner)
    return ERR;
  for (x = at_x; x < TCOLS; x++)
    set_cell (at_y, x, ' ');
  return OK;
}

int
attrset (attr_t a)
{
  cur_attr = a & ATTR_MASK;
  return OK;
}

int
attron (attr_t a)
{
  if (a & A_COLOR)
    cur_attr &= ~A_COLOR;
  cur_attr |= a & ATTR_MASK;
  return OK;
}

int
attroff (attr_t a)
{
  if (a & A_COLOR)
    cur_attr &= ~A_COLOR;
  cur_attr &= ~(a & (A_REVERSE | A_BOLD));
  return OK;
}

int
standout (void)
{
  return attrset (A_STANDOUT);
}

int
standend (void)
{
  return attrset (A_NORMAL);
}

int
attr_get (attr_t *attrs, int *pair, void *opts)
{
  (void) opts;
  if (attrs)
    *attrs = cur_attr;
  if (pair)
    *pair = (int) ((cur_attr & A_COLOR) >> 8);
  return OK;
}

/* ---------------- 描画 ---------------- */

/* 端末に出ているはずの 1 桁。look は色と LOOK_*。反転していない空白は必ず look = 0 */
struct look
{
  unsigned short ch;            /* 全角は 2 バイトまとめて。0 = 全角の後半の桁 */
  unsigned char look;
};

static struct look phys_buf[PROWS][PCOLS];
static struct look *phys[PROWS];        /* 行 → phys_buf の行。下の欄を流すときは、ここだけ入れ替える */
static int cur_y = -1, cur_x = -1;      /* 端末のカーソル。-1 = 分からない */
static int cur_look = LOOK_NONE;        /* 端末の今の属性 */

static int term_cols = TCOLS, term_rows = ROWS; /* 端末の本当の大きさ */
static int use_cols = TCOLS, use_rows = ROWS;   /* そのうち使う範囲 (PCOLS x PROWS まで) */
static unsigned long size_news; /* 最後に見た、大きさの知らせの回数 (tty_size の返り値) */
static int size_known;          /* 端末の大きさが届いている。0 = 80x24 とみなしているだけ */
static int small;               /* 80x24 より小さい。ゲームの画面は出さない */
static int resized;             /* 大きさが変わってから、まだ描き直していない */
static int side_w;              /* 右の欄の幅。0 = 出さない */
static int log_h;               /* 下の欄の行数。0 = 出さない */

static int
cell_look (chtype c)
{
  int look = pair_look[(c & A_COLOR) >> 8];

  if (c & A_BOLD)
    look |= LOOK_BOLD;
  if (c & A_REVERSE)
    look ^= LOOK_REV;
  return look;
}

/*
 * n 桁ぶんの見た目を作る。先頭から全角の組を決め、色は前半のセルのものにする。
 * 後半の無い前半は空白、端末に出せないバイトは '?' にする
 * (前半だけをそのまま送ると、次の文字まで食われて画面がずれる)
 */
static void
build_cells (const chtype *c, int n, struct look *t)
{
  int x;

  for (x = 0; x < n; x++)
    {
      int ch = (int) (c[x] & A_CHARTEXT), look = cell_look (c[x]);

      if (is_lead (ch))
        {
          int lo = x + 1 < n ? (int) (c[x + 1] & A_CHARTEXT) : 0;

          if (is_trail (lo))
            {
              t[x].ch = (unsigned short) (ch << 8 | lo);
              t[x].look = (unsigned char) look;
              x++;
              t[x].ch = 0;
              t[x].look = (unsigned char) look;
              continue;
            }
          ch = ' ';
        }
      else if (ch < 0x20 || (ch > 0x7e && ch < 0xa1) || ch > 0xdf)
        ch = '?';
      if (ch == ' ' && !(look & LOOK_REV))
        look = 0;
      t[x].ch = (unsigned short) ch;
      t[x].look = (unsigned char) look;
    }
}

/* 余白の 1 行ぶん。短ければ空白で埋め、長ければ (全角の途中にならないように) 切る */
static void
build_text (const char *s, int bold, int n, struct look *t)
{
  chtype c[TCOLS];
  int x;

  for (x = 0; x < n; x++)
    c[x] = *s ? (bold ? A_BOLD : A_NORMAL) | (unsigned char) *s++ : ' ';
  build_cells (c, n, t);
}

/* 今の属性のままで c を出してよいか。反転していない空白は、色と太字が何でも同じに見える */
static int
look_fits (const struct look *c)
{
  if (cur_look == LOOK_NONE)
    return 0;
  return c->look == cur_look || (c->ch == ' ' && c->look == 0 && !(cur_look & LOOK_REV));
}

static void
set_look (int look)
{
  int from = cur_look, sep = 0;

  if (look == from)
    return;
  out_str ("\033[");
  if (look != 0)
    {
      /* 太字と反転は個別に消せない端末があるので、消すときは 0 からやり直す */
      if (from == LOOK_NONE || (from & ~look & (LOOK_BOLD | LOOK_REV)))
        {
          out_ch ('0');
          sep = 1;
          from = 0;
        }
      if (look & ~from & LOOK_BOLD)
        {
          if (sep)
            out_ch (';');
          out_ch ('1');
          sep = 1;
        }
      if (look & ~from & LOOK_REV)
        {
          if (sep)
            out_ch (';');
          out_ch ('7');
          sep = 1;
        }
      if ((look & COL_MASK) != (from & COL_MASK))
        {
          if (sep)
            out_ch (';');
          out_num (col_sgr[look & COL_MASK]);
        }
    }
  out_ch ('m');
  cur_look = look;
}

/* 1 文字 (全角なら 2 桁) を今のカーソル位置に出し、phys に書く。進んだ桁数を返す */
static int
put_look (const struct look *c)
{
  int wide = c->ch > 0xff;

  if (!look_fits (c))
    set_look (c->look);
  if (wide)
    {
      out_ch (c->ch >> 8);
      phys[cur_y][cur_x + 1] = c[1];
    }
  out_ch (c->ch & 0xff);
  phys[cur_y][cur_x] = *c;
  cur_x += 1 + wide;
  return 1 + wide;
}

static int
digits (int n)
{
  return n >= 100 ? 3 : n >= 10 ? 2 : 1;
}

/* ESC [ n 文字 の長さ。n = 1 は省く */
static int
csi_cost (int n)
{
  return n == 0 ? 0 : n == 1 ? 3 : 3 + digits (n);
}

static void
csi_move (int n, int final)
{
  if (n == 0)
    return;
  out_str ("\033[");
  if (n > 1)
    out_num (n);
  out_ch (final);
}

/* 出ている文字をもう一度出して (y, x0) から (y, x1) まで進めるか。全角の途中や属性の違いがあればだめ */
static int
can_retype (int y, int x0, int x1)
{
  const struct look *p = phys[y];

  if (p[x0].ch == 0)
    return 0;
  while (x0 < x1)
    {
      if (!look_fits (&p[x0]))
        return 0;
      x0 += p[x0].ch > 0xff ? 2 : 1;
    }
  return x0 == x1;
}

/* カーソルを動かす。行き方のうち、いちばん短いものを選ぶ。もうそこにいれば何も送らない */
static void
move_to (int y, int x)
{
  int abs_cost, rel_cost, dy, dx, retype = 0;

  if (y == cur_y && x == cur_x)
    return;
  abs_cost = x == 0 ? (y == 0 ? 3 : 3 + digits (y + 1))
                    : 4 + digits (y + 1) + digits (x + 1);
  if (cur_y >= 0)
    {
      dy = y > cur_y ? y - cur_y : cur_y - y;
      dx = x > cur_x ? x - cur_x : cur_x - x;
      rel_cost = csi_cost (dx);
      if (dx <= rel_cost && (x < cur_x || can_retype (y, cur_x, x)))
        {
          retype = 1;           /* 左は BS、右は出ている文字 */
          rel_cost = dx;
        }
      if (csi_cost (dy) + rel_cost < abs_cost)
        {
          csi_move (dy, y > cur_y ? 'B' : 'A');
          cur_y = y;
          if (!retype)
            csi_move (dx, x > cur_x ? 'C' : 'D');
          else if (x < cur_x)
            while (dx-- > 0)
              out_ch ('\b');
          else
            while (cur_x < x)
              put_look (&phys[y][cur_x]);
          cur_x = x;
          return;
        }
    }
  out_str ("\033[");
  if (y > 0 || x > 0)
    out_num (y + 1);
  if (x > 0)
    {
      out_ch (';');
      out_num (x + 1);
    }
  out_ch ('H');
  cur_y = y;
  cur_x = x;
}

/* ---- 余白 ---- */

static char side[VT_SIDE_LINES][SIDE_MAX + 1];
static unsigned char side_bold[VT_SIDE_LINES];
static unsigned char side_touched[ROWS];        /* 前に送ってから変わった行 (画面の行で数える) */
static unsigned char side_out[ROWS];    /* 端末のその行の余白に、いま文字が出ている */

static char log_text[LOG_MAX][TCOLS + 1];       /* 輪。log_next が次に書く所 */
static int log_next, log_count;
static int log_new;             /* log_text のうち、まだ端末に出していない件数 */
static int log_out;             /* 端末の下の欄に出ている行数 */

int
vt_side_lines (void)
{
  int i;

  if (side_w > 0)
    return VT_SIDE_LINES;
  for (i = 0; i < VT_SIDE_LINES; i++)
    side[i][0] = 0;
  return 0;
}

int
vt_side_cols (void)
{
  return side_w;
}

void
vt_side (int line, const char *s, int bold)
{
  char *p;

  if (line < 0 || line >= VT_SIDE_LINES)
    return;
  p = side[line];
  bold = bold != 0;
  if (side_bold[line] == bold && strncmp (p, s, SIDE_MAX) == 0)
    return;
  strncpy (p, s, SIDE_MAX);     /* 最後の 1 バイトは、いつも 0 のまま */
  side_bold[line] = (unsigned char) bold;
  side_touched[SIDE_Y + line] = 1;
}

void
vt_log (const char *s)
{
  strncpy (log_text[log_next], s, TCOLS);
  if (++log_next == LOG_MAX)
    log_next = 0;
  if (log_count < LOG_MAX)
    log_count++;
  if (log_new < LOG_MAX)
    log_new++;
}

/*
 * 端末の大きさを受け取る。0 (届いていない) は「変化なし」。描き直すのは、あとの refresh。
 * 同じ大きさでも、知らせの回数 news が増えていれば、見ていない間に変わって戻ったので描き直す
 * (端末の画面は崩れている)。始めの知らせが遅れて届いただけなら、変わってはいない
 */
static void
set_size (int cols, int rows, unsigned long news)
{
  int moved;

  if (cols <= 0 || rows <= 0)
    return;
  moved = news - size_news > (size_known ? 0UL : 1UL);
  size_news = news;
  size_known = 1;
  if (!moved && cols == term_cols && rows == term_rows)
    return;
  term_cols = cols;
  term_rows = rows;
  use_cols = cols < PCOLS ? cols : PCOLS;
  use_rows = rows < PROWS ? rows : PROWS;
  small = cols < TCOLS || rows < ROWS;
  side_w = !small && cols >= SIDE_COLS ? use_cols - SIDE_X : 0;
  log_h = !small && rows > LOG_Y ? use_rows - LOG_Y : 0;
  phys_valid = 0;
  resized = 1;
}

static void
blank_phys (int y)
{
  static const struct look space = { ' ', 0 };
  struct look *p = phys[y];
  int n;

  for (n = use_cols; n > 0; n--)
    *p++ = space;
}

/* ---- 本体の画面 ---- */

static int
con_attr (int look)
{
  int attr = col_con[look & COL_MASK];

  if (look & LOOK_BOLD)
    attr |= CON_BOLD;
  if (look & LOOK_REV)
    attr |= CON_REV;
  return attr;
}

/* y0 行目から下を、使う範囲の端まで空白にする */
static void
con_blank (int y0)
{
  for (; y0 < use_rows; y0++)
    con_put (y0, 0, use_cols, "", con_attr (0));
}

/* 画面を消す。何が出ていたかは問わない */
static void
clear_screen (void)
{
  int y;

  if (local)
    con_blank (0);
  else
    out_str ("\033[m\033[H\033[2J");
  cur_look = 0;
  cur_y = 0;
  cur_x = 0;
  for (y = 0; y < use_rows; y++)
    blank_phys (y);
  phys_valid = 1;
  resized = 0;
  touch_all ();
  for (y = 0; y < ROWS; y++)
    {
      side_out[y] = 0;
      side_touched[y] = 1;
    }
  log_out = 0;
  log_new = log_count;
}

/* draw_span の本体版。変わった桁の続くところを、同じ見た目ごとに 1 回で描く */
static void
con_span (int y, int x0, int n_cols, const struct look *t)
{
  struct look *p = phys[y] + x0;
  char s[TCOLS + 1];
  int x = 0, from = 0, n = 0, look = 0, wide, ch;

  for (;;)
    {
      wide = x < n_cols && t[x].ch > 0xff;
      /* 全角は、どちらの桁が変わっても 2 桁とも描く。前にあった全角の片割れは、必ず違う値になるので残らない */
      if (x < n_cols && (t[x].ch != p[x].ch || t[x].look != p[x].look
                         || (wide && (p[x + 1].ch != 0 || t[x + 1].look != p[x + 1].look))))
        {
          /* 反転していない空白は、反転でなければ何色で描いても同じ */
          if (n > 0 && t[x].look != look && (t[x].ch != ' ' || t[x].look != 0 || (look & LOOK_REV)))
            {
              s[n] = 0;
              con_put (y, x0 + from, n, s, con_attr (look));
              n = 0;
            }
          if (n == 0)
            {
              from = x;
              look = t[x].look;
            }
          ch = t[x].ch;
          if (ch >= 0xf000)
            ch = '?' << 8 | '?';        /* 本体では 1 桁の字になり、後ろがずれる */
          if (wide)
            {
              s[n++] = (char) (ch >> 8);
              p[x + 1] = t[x + 1];
            }
          s[n++] = (char) (ch & 0xff);
          p[x] = t[x];
        }
      else if (n > 0)
        {
          s[n] = 0;
          con_put (y, x0 + from, n, s, con_attr (look));
          n = 0;
        }
      if (x >= n_cols)
        break;
      x += 1 + wide;
    }
}

/*
 * (y, x0) から n 桁 (80 まで) の差分を送る。t[0] が x0 の桁。
 * tail は、この範囲より右に文字が出ていること。そのときは行末まで消す ESC[K を使わない
 */
static void
draw_span (int y, int x0, int n_cols, const struct look *t, int tail)
{
  struct look *p = phys[y] + x0;
  char dirty[TCOLS];
  int x, n = 0, blank, first, last;

  if (local)
    {
      con_span (y, x0, n_cols, t);
      return;
    }
  for (x = 0; x < n_cols; x++)
    {
      dirty[x] = t[x].ch != p[x].ch || t[x].look != p[x].look;
      n += dirty[x];
    }
  if (n == 0)
    return;

  /*
   * 全角の片方を上書きしたとき、もう片方がどうなるかは端末しだいなので、両方の桁を出し直す必要がある。
   * 後半の桁を 0 にしてあるので、全角の現れ方が変われば両方の桁が必ず違う値になり、
   * 全角から全角への変化は put_look が 2 桁とも出す。だから特別な扱いは要らない
   */

  /* 行末までの空白は、まとめて消すほうが短ければ ESC[K */
  for (blank = n_cols; blank > 0 && t[blank - 1].ch == ' ' && t[blank - 1].look == 0; blank--)
    ;
  first = last = -1;
  for (x = blank; x < n_cols; x++)
    if (dirty[x])
      {
        if (first < 0)
          first = x;
        last = x;
      }
  if (tail || first < 0 || last - first + 1 <= 3)
    first = n_cols;             /* 使わない */

  for (x = 0; x < first;)
    {
      if (!dirty[x])
        {
          x++;
          continue;
        }
      move_to (y, x0 + x);
      x += put_look (&t[x]);
      if (x0 + x >= term_cols)
        cur_y = cur_x = -1;     /* 右端に書いたあとの位置は端末しだい */
    }
  if (first < n_cols)
    {
      /* すでに空白の所にいるなら、そこから消す */
      if (cur_y != y || cur_x < x0 + blank || cur_x > x0 + first)
        move_to (y, x0 + first);
      if (cur_look & LOOK_REV)
        set_look (0);           /* 反転のまま消すと、塗りつぶす端末がある */
      out_str ("\033[K");
      for (x = first; x < n_cols; x++)
        p[x] = t[x];
    }
}

static void
draw_side (int y)
{
  const char *s = side[y - SIDE_Y];
  struct look t[TCOLS];

  build_text (s, side_bold[y - SIDE_Y], side_w, t);
  draw_span (y, SIDE_X, side_w, t, 0);
  side_out[y] = *s != 0;
}

/* 下の欄を 1 行上げる命令を n 回。スクロール範囲は使うときだけ決め、すぐ戻す */
static void
scroll_log (int n)
{
  struct look *top;
  int i, y, bottom = LOG_Y + log_h - 1;

  set_look (0);                 /* 新しい行を、今の色や反転で塗る端末がある */
  out_str ("\033[");
  out_num (LOG_Y + 1);
  out_ch (';');
  out_num (bottom + 1);
  out_ch ('r');
  cur_y = cur_x = -1;           /* ESC[r は左上に動かすが、そうしない端末もある */
  move_to (bottom, 0);
  for (i = 0; i < n; i++)
    {
      out_ch ('\n');
      top = phys[LOG_Y];
      for (y = LOG_Y; y < bottom; y++)
        phys[y] = phys[y + 1];
      phys[bottom] = top;
      blank_phys (bottom);
    }
  out_str ("\033[r");
  cur_y = cur_x = -1;
}

/* 下の欄に、まだ出していないものを出す。いちばん下が最新 */
static void
draw_log (void)
{
  struct look t[TCOLS];
  int i, n = log_new, over = log_out + log_new - log_h;

  if (over > 0)
    {
      if (over < log_out && !local)
        scroll_log (over);
      else
        n = log_h;              /* 残る行が無いか、流す命令の無い本体なので、全部書き換える */
      log_out = log_h - n;
    }
  for (; n > 0; n--, log_out++)
    {
      i = log_next - n;
      build_text (log_text[i < 0 ? i + LOG_MAX : i], 0, TCOLS, t);
      draw_span (LOG_Y + log_out, 0, TCOLS, t, 0);
    }
  log_new = 0;
}

/* 小さすぎる間の画面。文も端末からはみ出さないように切る */
static void
draw_small (void)
{
  static const char ask[] = "端末を 80x24 以上に広げてください";
  struct look t[TCOLS];
  int n = (int) sizeof (ask) - 1;

  clear_screen ();
  if (n > use_cols)
    n = use_cols;
  build_text (ask, 0, n, t);
  draw_span (0, 0, n, t, 0);
}

int
wrefresh (WINDOW *win)
{
  struct look t[TCOLS];
  int y;

  if (!started || dead)
    return OK;
  if (small)
    {
      if (win == curscr || !phys_valid)
        draw_small ();
      out_send ();
      return OK;
    }
  if (win == curscr || !phys_valid)
    clear_screen ();
  for (y = 0; y < ROWS; y++)
    {
      if (touched[y])
        {
          touched[y] = 0;
          build_cells (cells[y], TCOLS, t);
          draw_span (y, 0, TCOLS, t, side_out[y]);
        }
      if (side_touched[y])
        {
          side_touched[y] = 0;
          if (side_w > 0 && y >= SIDE_Y)
            draw_side (y);
        }
    }
  if (log_new > 0 && log_h > 0)
    draw_log ();
  if (local)
    con_cursor (at_y, at_x);
  else
    move_to (at_y, at_x);
  out_send ();
  return OK;
}

int
refresh (void)
{
  return wrefresh (stdscr);
}

void
vt_bell (void)
{
  if (!started || dead)
    return;
  if (local)
    {
      con_bell ();
      return;
    }
  out_ch ('\a');
  out_send ();
}

/* ---------------- キー ---------------- */

static long last_input;         /* 最後にキーを受けた時刻 */
static long last_check;         /* 最後に tty_hangup を呼んだ時刻 */
static int unget = TTY_NONE;    /* 読みすぎて戻した 1 バイト */
static int held = TTY_NONE;     /* 文字入力中: 次に返す、全角の後半 */
static int after_cr;            /* 直前のバイトが CR。続く LF / NUL は捨てる */
static int text_mode;
static int dead_turn;           /* 切断のあと、次に返すのは SPACE */
static void (*resize_fn) (void);

int
vt_dead (void)
{
  return dead;
}

void
vt_text_mode (int on)
{
  text_mode = on != 0;
  if (!on)
    held = TTY_NONE;
}

void
vt_on_resize (void (*fn) (void))
{
  resize_fn = fn;
}

/*
 * 切断と時間切れ、端末の大きさを調べる。now でなければ、tty_hangup は 1 秒に 1 回だけ。
 * 本体では切断も大きさの変化も無いので、時間切れだけ (tty_hangup は telnet の外だと「切れた」を返す)
 */
static void
check_dead (int now)
{
  long t;
  int cols, rows;
  unsigned long news;

  if (dead)
    return;
  t = tty_ticks ();
  if (!local && (now || t - last_check >= HANGUP_EVERY))
    {
      last_check = t;
      if (tty_hangup ())
        dead = VT_HANGUP;
      else
        {
          news = tty_size (&cols, &rows);
          set_size (cols, rows, news);
        }
    }
  if (!dead && t - last_input >= IDLE_LIMIT)
    dead = VT_IDLE;
  if (dead)
    muted = 1;
}

/*
 * 本体のキーを 1 つ、telnet で届くバイトと同じ形にして返す。矢印は KEY_ARROW + h j k l。
 * 字にならないキー (SHIFT や CTRL の上げ下げ、ファンクションキーなど) は飛ばす。無ければ譲ってから TTY_NONE
 */
static int
next_con (void)
{
  int k;

  while ((k = con_key ()) != CON_NONE)
    {
      last_input = tty_ticks ();
      switch (k)
        {
        case 0x3b00: return KEY_ARROW + 'h';
        case 0x3c00: return KEY_ARROW + 'k';
        case 0x3d00: return KEY_ARROW + 'l';
        case 0x3e00: return KEY_ARROW + 'j';
        }
      if (!(k & 0x8000) && (k & 0xff) != 0)     /* 0x8000 は、離したとき */
        return k & 0xff;
    }
  con_yield ();
  return TTY_NONE;
}

static int
next_byte (void)
{
  int c = unget;

  if (c != TTY_NONE)
    {
      unget = TTY_NONE;
      return c;
    }
  if (local)
    return next_con ();
  c = tty_getb ();
  if (c != TTY_NONE)
    last_input = tty_ticks ();
  return c;
}

/* 列や全角の続きを 1 バイト、短い時間だけ待つ */
static int
next_in_seq (void)
{
  long limit = tty_ticks () + SEQ_WAIT;
  int c;

  while ((c = next_byte ()) == TTY_NONE)
    {
      check_dead (0);
      if (dead || tty_ticks () >= limit)
        break;
    }
  return c;
}

/*
 * ESC [ または ESC O の続きを最後まで読み、矢印なら h j k l (修飾は無視)。
 * ほかの列と途中で切れた列は、読んだ分を捨てて 0。
 * 途中に制御コードか日本語が来たら、列だけ捨てて、それは次に読む
 * (日本語の前半を捨てると、後半が英字のコマンドに見えることがある)
 */
static int
read_seq (int intro)
{
  int odd = 0, i, c;

  for (i = 0; ; i++)
    {
      c = next_in_seq ();
      if (c == TTY_NONE || i >= SEQ_MAX || c == 0x7f)
        return 0;
      if (c < 0x20 || c >= 0x80)
        {
          unget = c;
          return 0;
        }
      if (i == 0 && intro == '[' && c == '[')
        {
          c = next_in_seq ();   /* Linux のコンソールの F1〜F5 (ESC [ [ A) */
          if (c < 0x20 || c >= 0x80)
            unget = c;
          return 0;
        }
      if (c >= 0x40)
        break;
      if (c != ';' && (c < '0' || c > '9'))
        odd = 1;                /* ESC [ ? … や ESC [ < … */
    }
  if (!odd)
    switch (c)
      {
      case 'A': return 'k';
      case 'B': return 'j';
      case 'C': return 'l';
      case 'D': return 'h';
      }
  return 0;
}

/* 届いているバイトからキーを 1 つ作る。無ければ TTY_NONE。待つのは列と全角の続きだけ */
static int
read_key (void)
{
  int c, n, count = 0;

  while (!dead && count++ < READ_MAX && (c = next_byte ()) != TTY_NONE)
    {
      if (c >= KEY_ARROW)
        {
          if (!text_mode)
            return c - KEY_ARROW;
          continue;
        }
      n = after_cr;
      after_cr = c == '\r' && !local;   /* 本体の RETURN は CR だけ。続く LF は ^J */
      if (c == 0 || (c == '\n' && n))
        continue;
      if (c == '\r' || c == '\n')
        {
          /* 切断のあとの TST は CR と "exit" を返し続ける。それで動かないように、ここで確かめる */
          check_dead (1);
          return dead ? TTY_NONE : c;
        }
      if (c == ESC)
        {
          if (local)
            return ESC;         /* 矢印とは値が違うので、続きを待たなくてよい */
          n = next_in_seq ();
          if (n != '[' && n != 'O')
            {
              unget = n;        /* 続きが無ければ TTY_NONE で、戻さないのと同じ */
              return dead ? TTY_NONE : ESC;
            }
          c = read_seq (n);
          if (c != 0 && !text_mode)
            return c;
          continue;
        }
      if (is_lead (c))
        {
          /*
           * 日本語はコマンドにならない。2 バイト目が英字に見えることがあるので一緒に捨てる。
           * 文字入力中は、受け取る側が 2 回続けて読むので、組がそろったときだけ渡す。
           * 全角の空白だけは半角と同じにする。日本語入力を切り忘れると［続く］で進めなくなるため
           */
          n = next_in_seq ();
          if (!is_trail (n))
            unget = n;
          else if (text_mode)
            {
              held = n;
              return c;
            }
          else if (c == 0x81 && n == 0x40)
            return ' ';
          continue;
        }
      if (c >= 0x80)
        {
          if (text_mode && c >= 0xa1 && c <= 0xdf)
            return c;           /* 半角カナ */
          continue;
        }
      return text_mode && c == 0x7f ? '\b' : c;
    }
  return TTY_NONE;
}

/* 本物と同じく、待つ前に描く。画面を使っていないときに呼ばれたら、切断のあとと同じに扱う */
int
getch (void)
{
  int c = held, was_small;

  if (c != TTY_NONE)
    {
      held = TTY_NONE;
      return c;
    }
  refresh ();
  while (started && !dead)
    {
      was_small = small;
      check_dead (0);
      c = read_key ();
      if (c != TTY_NONE && !was_small && !small)
        return c;
      held = TTY_NONE;          /* 小さすぎる間のキーは捨てる。全角なら後半も */
      if (resized && !dead)
        {
          if (resize_fn != NULL)
            resize_fn ();
          refresh ();
        }
    }
  dead_turn = !dead_turn;
  return dead_turn ? ESC : ' ';
}

/* 時計だけを見て待つ。入力には触らないので、届いたキーは次の getch で読める。本体では裏に譲りながら */
void
vt_sleep (int cs)
{
  long limit;

  if (dead || cs <= 0)
    return;
  if (!local)
    tty_flush ();
  limit = tty_ticks () + cs;
  while (tty_ticks () < limit)
    if (local)
      con_yield ();
}

/* 矢や魔法が 1 歩進むたびに、refresh のすぐ後で呼ぶ。待たないと、本体では画面の
   書き換え (1/60 秒) に負けて 3〜4 文字おきにしか見えず、telnet では途中の絵が 1 度に
   届いて最後の絵しか見えない。telnet は 1 歩ごとに送り切ってから待つ。短いと次の 1 歩とまとめて
   届いて、1〜2 文字おきに見える。PPP の実機で測ると、70 ミリ秒では 4 割がまとまり、
   90 でほぼ 1 歩ずつになった */
#if defined( ROGUE2_LINUX )
#define STEP_TTY 4
#else
#define STEP_TTY 9
#endif

void
vt_step (void)
{
  vt_sleep (local ? 3 : STEP_TTY);
}

/* ---------------- 開始と終了 ---------------- */

const char *
vt_error (void)
{
  return init_error;
}

static void
end_at_exit (void)
{
  endwin ();
}

WINDOW *
initscr (void)
{
  static int registered;
  int cols, rows;
  unsigned long news;

  if (started)
    return stdscr;
  if (dead)
    {
      init_error = "端末との接続が切れています";
      return NULL;
    }
  local = tty_open (&cols, &rows) != 0;
  if (!local)
    news = tty_size (&cols, &rows);
  else
    {
      news = 0;
      switch (con_open (&cols, &rows))
        {
        case CON_OK:
          break;
        case CON_BADMODE:
          init_error = "768x512 の画面 (横 96 文字) で起動してください";
          return NULL;
        default:
          init_error = "telnet でつないだ端末か、本体の画面から起動してください";
          return NULL;
        }
    }
  /* 0 は、大きさが届いていない。80x24 とみなす */
  if ((cols > 0 && cols < TCOLS) || (rows > 0 && rows < ROWS))
    {
      tty_close ();
      init_error = "端末の大きさを 80x24 以上にしてください";
      return NULL;
    }
  init_error = "";
  term_cols = term_rows = 0;    /* 前の大きさに関わらず決め直す */
  size_news = news;
  set_size (cols > 0 ? cols : TCOLS, rows > 0 ? rows : ROWS, news);
  size_known = cols > 0 && rows > 0;
  resized = 0;                  /* 始めに全部描くので、描き直しではない */
  for (rows = 0; rows < PROWS; rows++)
    phys[rows] = phys_buf[rows];
  memset (side, 0, sizeof (side));
  memset (side_out, 0, sizeof (side_out));
  log_next = log_count = log_new = log_out = 0;
  started = 1;
  if (!registered)
    {
      registered = 1;
      atexit (end_at_exit);
    }

  blank_all ();
  cur_attr = A_NORMAL;
  phys_valid = 0;
  cur_y = cur_x = -1;
  cur_look = LOOK_NONE;
  unget = held = TTY_NONE;
  after_cr = text_mode = 0;
  last_input = last_check = tty_ticks ();
  if (!local)
    out_str ("\033[?7l");       /* 右端で折り返さない。右下に書いても流れないように */
  return stdscr;
}

/* 余白を消す。シェルの表示に残さないため。出ていなければ何も送らない */
static void
wipe_margins (void)
{
  int y;

  for (y = 0; y < ROWS; y++)
    if (side_out[y])
      {
        set_look (0);
        move_to (y, SIDE_X);
        out_str ("\033[K");
      }
  if (log_out > 0)
    {
      set_look (0);
      move_to (LOG_Y, 0);
      out_str ("\033[J");
    }
}

/* 本体の画面の後始末。設定は変えていないので、右と下の欄を消してカーソルを置くだけ */
static void
end_con (void)
{
  int i;

  muted = 0;                    /* 時間切れのあとでも、終わりのことばは出す */
  for (i = 0; i < ROWS; i++)
    if (side_out[i])
      con_put (i, SIDE_X, side_w, "", con_attr (0));
  con_blank (ROWS);
  con_cursor (ROWS, 0);
  for (i = 0; i < KEY_BUF && con_key () != CON_NONE; i++)
    ;                           /* 残すと、シェルに打ったことになる */
  con_close ();
}

int
endwin (void)
{
  int cols, rows;
  unsigned long news;

  if (!started)
    return OK;
  started = 0;
  held = TTY_NONE;
  if (local)
    {
      end_con ();
      return OK;
    }
  if (dead != VT_HANGUP && tty_hangup ())
    dead = VT_HANGUP;
  /*
   * 相手が切れていれば何も送らない。時間切れのときは、まだつながっていてシェルに戻るので、
   * 後始末だけは送る (送らないと、折り返しなしや色が残る)
   */
  muted = dead == VT_HANGUP;
  if (!muted)
    {
      news = tty_size (&cols, &rows);
      set_size (cols, rows, news);
    }
  if (small || resized)
    clear_screen ();            /* 何がどこに出ているか分からない */
  else
    wipe_margins ();
  out_str ("\033[m\033[r\033[?7h\033[?25h");
  cur_y = cur_x = -1;
  if (small)
    out_str ("\033[H");         /* 24 行目は無い */
  else
    move_to (ROWS - 1, 0);
  out_str ("\r\n");
  out_send ();
  if (!muted)
    tty_flush ();
  tty_close ();
  return OK;
}

void
vt_puts (const char *s)
{
  int prev = 0;

  if (started || dead == VT_HANGUP)
    return;
  for (; *s; prev = *s++)
    {
      if (*s == '\n' && prev != '\r')
        out_ch ('\r');
      out_ch (*s);
    }
  out_send ();
}

/* telnet の先の端末にも本体にも、設定することが無い */
int raw (void) { return OK; }
int crmode (void) { return OK; }
int noecho (void) { return OK; }
int nonl (void) { return OK; }
