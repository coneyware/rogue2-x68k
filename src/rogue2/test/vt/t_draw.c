/*
 * t_draw.c -- 描画の試験の C 側
 *
 * 描画の関数を乱数で呼び、同じことを下の「手本」にもして、refresh のたびに
 * 「送ったバイト列」と「手本の画面」を標準出力に出す。手本は vt_curses.c の中身を見ない。
 * 端末の画面が正しいかどうかは check_draw.py が、VT100 の模擬と手本とで決める。
 * 本体の画面 (local) では、バイト列の代わりに、偽の本体の画面 (fake_con.c) のマスを出す。
 * カーソル位置、mvinch、返り値はここで比べる。
 *
 *   t_draw 種 回数 [wide | wide100 | local | local32]
 *     wide 無し: 端末は 80x24 のまま。余白の関数も呼ぶが、何も送らないはず
 *     wide 有り: 途中で端末の大きさを変え、何度か終えて始め直す
 *     wide100: wide と同じだが、96〜99 桁にはしない。その幅に右の欄を出さない、前の版と比べるため
 *     local: 本体の画面。96x31 (local32 はファンクションキー行を消した 96x32)。何度か終えて始め直す
 */
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "curses.h"
#include "vt.h"
#include "tty_io.h"
#include "fake_tty.h"
#include "con_x68k.h"
#include "fake_con.h"

#define NROW 24
#define NCOL 80

#define F_QUIET 1               /* 何も変えていない。何も送らないはず */
#define F_FULL  2               /* 全部描き直すはず。check_draw.py が送る前の端末を乱しておく */
#define F_BEGIN 4               /* initscr のあとの最初 */

#define NSIDE 23
#define NLOG  40
#define TEXT  128

static unsigned long rnd_state;

static int
rnd (int n)
{
  rnd_state = (rnd_state * 1103515245UL + 12345UL) & 0xffffffffUL;
  return (int) ((rnd_state >> 12) % (unsigned long) n);
}

/* ---- 手本。画面は 1920 桁の 1 本の列として持つ ---- */

struct mcell
{
  unsigned char ch, pair, attr; /* attr: 1 = 反転、2 = 太字 */
};

static struct mcell m[NROW * NCOL];
static int mpos;                /* 書く位置 */
static int mstuck;              /* 右下に書いたまま */
static int mpair, mattr;
static signed char mfg[256], mbg[256];
static int mfull = 1, mchanged = 1, mbells;

/* 余白の手本は、渡した文字列をそのまま持つだけ。どこにどう出るはずかは check_draw.py が決める */
static int wide_run, local_run;
static int no_9x;              /* 96〜99 桁にはしない */
static int mcols = NCOL, mrows = NROW;  /* 描く側に見えているはずの端末の大きさ */
static unsigned long mnews;     /* 描く側が見たはずの、大きさの知らせの回数 */
static int mknown;              /* 大きさが届いている */
static char mside[NSIDE][TEXT], mlog[NLOG][TEXT];
static int mbold[NSIDE], mnlog, mbegin = 1;

static int m_small (void) { return mcols < NCOL || mrows < NROW; }
static int m_side_on (void) { return !m_small () && mcols >= 96; }
static int m_log_on (void) { return !m_small () && mrows >= 26; }

static void
m_erase (int from, int to)
{
  static const struct mcell blank = { ' ', 0, 0 };

  while (from < to)
    m[from++] = blank;
}

static int
m_put (int ch, int pair, int attr)
{
  m[mpos].ch = (unsigned char) ch;
  m[mpos].pair = (unsigned char) pair;
  m[mpos].attr = (unsigned char) attr;
  if (mpos == NROW * NCOL - 1)
    {
      mstuck = 1;
      return ERR;
    }
  mpos++;
  return OK;
}

static int
m_eol (void)
{
  if (mstuck)
    return ERR;
  m_erase (mpos, (mpos / NCOL + 1) * NCOL);
  return OK;
}

static int
m_addch (int ch, int pair, int attr)
{
  int n, col = mpos % NCOL;

  if (pair == 0)
    pair = mpair;
  attr |= mattr;
  if (ch == '\n')
    {
      m_eol ();
      if (mpos >= (NROW - 1) * NCOL)
        return ERR;
      mpos += NCOL - col;
    }
  else if (ch == '\r')
    {
      mpos -= col;
      mstuck = 0;
    }
  else if (ch == '\b')
    {
      mpos -= col > 0;
      mstuck = 0;
    }
  else if (ch == '\t')
    {
      if (col >= NCOL - 8 && mpos < (NROW - 1) * NCOL)
        {
          m_eol ();
          mpos += NCOL - col;
          return OK;
        }
      for (n = (col / 8 + 1) * 8 - col; n > 0; n--)
        if (m_put (' ', pair, attr) == ERR)
          return ERR;
    }
  else
    return m_put (ch == 0 ? ' ' : ch < 32 || ch == 127 ? '?' : ch, pair, attr);
  return OK;
}

/* 組になる 2 バイトか。s は 0 で終わる */
static int
wide_at (const char *s)
{
  int a = s[0] & 0xff, b = a ? s[1] & 0xff : 0;

  return ((a > 0x80 && a < 0xa0) || (a > 0xdf && a < 0xfd)) && b > 0x3f && b != 0x7f && b < 0xfd;
}

static int
m_addstr (const char *s)
{
  int i;

  for (i = 0; s[i]; i++)
    {
      if (wide_at (s + i))
        {
          if (mpos % NCOL == NCOL - 1 && m_addch (' ', 0, 0) == ERR)
            return ERR;
          m_addch (s[i] & 0xff, 0, 0);
          i++;
        }
      if (m_addch (s[i] & 0xff, 0, 0) == ERR)
        return ERR;
    }
  return OK;
}

static int
m_move (int y, int x)
{
  if (y < 0 || x < 0 || y >= NROW || x >= NCOL)
    return ERR;
  mpos = y * NCOL + x;
  mstuck = 0;
  return OK;
}

static chtype
m_cell (int pos)
{
  return (chtype) m[pos].ch | (chtype) m[pos].pair << 8 | (chtype) m[pos].attr << 16;
}

/* ---- 記録 ---- */

static void
emit (const void *v, long n)
{
  const char *p = v;

  while (n > 0)
    {
      long k = write (1, p, (size_t) n);

      if (k <= 0)
        _exit (2);
      p += k;
      n -= k;
    }
}

static void
emit_n (long v, int bytes)
{
  unsigned char b[4];
  int i;

  for (i = 0; i < bytes; i++)
    b[i] = (unsigned char) (v >> (8 * i) & 0xff);
  emit (b, bytes);
}

/*
 * 端末の本当の大きさの移り変わり。描く側には最後の大きさしか見えないが、端末の画面は途中の大きさでも崩れる。
 * 記録に入れて、check_draw.py が模擬の端末を同じ順に変える。手本が気づくかどうかとは関係なく入れる
 */
static int sized[256][2], n_sized;

static void
term_sized (int cols, int rows)
{
  if (cols == 0 || rows == 0)
    return;                     /* 大きさが分からないという知らせ。端末は変わらない */
  CHECK (n_sized < 256);
  sized[n_sized][0] = cols;
  sized[n_sized++][1] = rows;
}

static void
emit_sized (void)
{
  int i;

  emit_n (n_sized, 2);
  for (i = 0; i < n_sized; i++)
    {
      emit_n (sized[i][0], 2);
      emit_n (sized[i][1], 2);
    }
  n_sized = 0;
}

/* 前の記録からあとに、端末か本体の画面に何かを出したか */
static int put_was;

static int
drawn (void)
{
  return fake_out_len > 0 || n_put != put_was;
}

/* 出したもの。telnet ならバイト列、本体なら画面の全部 */
static void
emit_out (void)
{
  if (!local_run)
    {
      emit_n (fake_out_len, 4);
      return;
    }
  CHECK (fake_out_len == 0);
  emit_n (8 + (long) sizeof (fake_scr), 4);
}

static void
emit_raw (void)
{
  if (local_run)
    {
      emit_n (fake_cy, 1);
      emit_n (fake_cx, 1);
      emit_n (n_bell, 4);
      emit_n (n_put - put_was, 2);
      emit (fake_scr, sizeof (fake_scr));
      put_was = n_put;
    }
  else
    emit (fake_out, fake_out_len);
  fake_out_len = 0;
}

/* refresh して 1 回ぶんを記録する。how: 0 = refresh、1 = wrefresh (stdscr)、2 = wrefresh (curscr)、3 = 描画済み */
static void
frame (const char *label, int how)
{
  int flags = 0, i;

  if (local_run && !mbegin && (mfull || how == 2))
    fake_con_junk ();           /* 全部描き直すはずなので、残っていたら分かるようにする */
  CHECK ((how == 0 ? refresh () : how == 1 ? wrefresh (stdscr) : how == 2 ? wrefresh (curscr) : OK) == OK);
  if (mfull || how == 2)
    flags |= F_FULL;
  else if (!mchanged)
    flags |= F_QUIET;
  if (mbegin)
    flags |= F_BEGIN;
  emit ("FRAM", 4);
  emit_out ();
  emit_n (flags, 1);
  emit_n (mbells, 1);
  emit_n (mpos / NCOL, 1);
  emit_n (mpos % NCOL, 1);
  emit_n ((long) strlen (label), 1);
  emit (label, (long) strlen (label));
  emit (mfg, sizeof (mfg));
  emit (mbg, sizeof (mbg));
  emit (m, sizeof (m));
  emit_n (mcols, 2);
  emit_n (mrows, 2);
  emit_sized ();
  for (i = 0; i < NSIDE; i++)
    {
      emit_n (mbold[i], 1);
      emit (mside[i], TEXT);
    }
  emit_n (mnlog, 1);
  emit (mlog, sizeof (mlog));
  emit_raw ();
  mfull = mchanged = mbells = mbegin = 0;
}

/* ---- 両方に同じことをする ---- */

static void
same_pos (void)
{
  int y, x;

  getyx (stdscr, y, x);
  CHECK (y == mpos / NCOL && x == mpos % NCOL);
  mchanged = 1;
}

static void
do_move (int y, int x)
{
  CHECK (move (y, x) == m_move (y, x));
  same_pos ();
}

static void
do_addch (chtype ch)
{
  int r = addch (ch);

  if (ch >> 18)                 /* 符号つきの char が広がったもの */
    ch &= 0xff;
  CHECK (r == m_addch ((int) (ch & 0xff), (int) (ch >> 8 & 0xff), (int) (ch >> 16 & 3)));
  same_pos ();
}

static void
do_addstr (const char *s)
{
  CHECK (addstr (s) == m_addstr (s));
  same_pos ();
}

static void
do_mvaddstr (int y, int x, const char *s)
{
  int want = m_move (y, x) == ERR ? ERR : m_addstr (s);

  CHECK (mvaddstr (y, x, s) == want);
  same_pos ();
}

static void
do_eol (void)
{
  CHECK (clrtoeol () == m_eol ());
  same_pos ();
}

static void
do_clear (void)
{
  CHECK (clear () == OK);
  m_erase (0, NROW * NCOL);
  mpos = mstuck = 0;
  mfull = 1;
  same_pos ();
}

static void
do_pair (int n, int fg, int bg)
{
  CHECK (init_pair ((short) n, (short) fg, (short) bg) == OK);
  mfg[n] = (signed char) fg;
  mbg[n] = (signed char) bg;
  mchanged = 1;
}

static void
do_attr (int pair, int attr)
{
  attr_t a = COLOR_PAIR (pair) | (attr_t) attr << 16, now;
  int p;

  switch (rnd (6))
    {
    case 0:
      attron (a);
      if (pair)
        mpair = pair;
      mattr |= attr;
      break;
    case 1:
      attroff (a);
      if (pair)
        mpair = 0;
      mattr &= ~attr;
      break;
    case 2:
      standout ();
      mpair = 0;
      mattr = 1;
      break;
    case 3:
      standend ();
      mpair = mattr = 0;
      break;
    default:
      attrset (a);
      mpair = pair;
      mattr = attr;
    }
  CHECK (attr_get (&now, &p, NULL) == OK);
  CHECK (p == mpair && now == (COLOR_PAIR (mpair) | (attr_t) mattr << 16));
}

static chtype
do_inch (int y, int x)
{
  chtype c = mvinch (y, x);

  if (m_move (y, x) == ERR)
    CHECK (c == (chtype) ERR);
  else
    CHECK (c == m_cell (mpos));
  same_pos ();
  return c;
}

/* 画面全体が手本と同じか。カーソルは戻す */
static void
same_cells (void)
{
  int i, bad = 0, pos = mpos, stuck = mstuck;

  for (i = 0; i < NROW * NCOL; i++)
    bad += mvinch (i / NCOL, i % NCOL) != m_cell (i);
  CHECK (bad == 0);
  if (!stuck)
    CHECK (move (pos / NCOL, pos % NCOL) == OK);
  else
    {
      chtype c = m_cell (pos);

      attrset (c & ~(chtype) 0xff);
      mvaddch (pos / NCOL, pos % NCOL, c);
      attrset (COLOR_PAIR (mpair) | (attr_t) mattr << 16);
    }
}

/* ---- 乱数の画面 ---- */

/* 全角。「漢」「あ」「ゲ」(83 51 = 'Q')「表」(95 5c = '\')「─」と、後半が 0x5b / 0x7e / 0x80 / 0xfc の字 */
static const char wide[][3] = {
  "\x8a\xbf", "\x82\xa0", "\x83\x51", "\x95\x5c", "\x84\x9f", "\x81\x5b", "\x83\x7e", "\x83\x80", "\xe0\xfc", "\xea\xa2"
};
#define NWIDE ((int) (sizeof (wide) / sizeof (wide[0])))

static void
rnd_text (char *s, int max)
{
  int n = 1 + rnd (max), i = 0, kind = rnd (4);

  while (i < n)
    {
      int r = kind == 3 ? rnd (3) : kind;

      if (r == 0)
        s[i++] = (char) (' ' + rnd (95));
      else if (r == 1)
        {
          memcpy (s + i, wide[rnd (NWIDE)], 2);
          i += 2;
        }
      else if (rnd (3) == 0)
        s[i++] = (char) (0xa1 + rnd (63));      /* 半角カナ */
      else
        s[i++] = ' ';
    }
  s[i] = 0;
}

/* はみ出しと端も混ぜる */
static int rnd_y (void) { return rnd (30) == 0 ? rnd (40) - 8 : rnd (12) == 0 ? NROW - 1 : rnd (NROW); }
static int rnd_x (void) { return rnd (30) == 0 ? rnd (120) - 20 : rnd (5) == 0 ? NCOL - 1 - rnd (4) : rnd (NCOL); }

static chtype
rnd_ch (void)
{
  switch (rnd (12))
    {
    case 0: return (chtype) rnd (256);                  /* 何でも (制御コードも、片側だけの全角も) */
    case 1: return (chtype) (long) (signed char) rnd (256);
    case 2: return ' ' | COLOR_PAIR (rnd (16));
    case 3: return ' ' | A_REVERSE;
    case 4: return (chtype) (33 + rnd (94)) | COLOR_PAIR (rnd (16)) | (chtype) rnd (4) << 16;
    case 5: return "\n\t\r\b"[rnd (4)];
    case 6: return (chtype) (wide[rnd (NWIDE)][rnd (2)] & 0xff);
    default: return (chtype) (33 + rnd (94));
    }
}

/* ゲームの窓の開け閉め: 行ごとに 1 バイトずつ控え、上に書き、1 バイトずつ戻す。途中で refresh も来る */
static void
save_and_restore (void)
{
  static chtype keep[NROW][NCOL];
  int y0 = rnd (NROW), y1 = y0 + rnd (NROW - y0), x0 = rnd (NCOL), x1 = x0 + rnd (NCOL - x0), y, x;
  char s[64];

  for (y = y0; y <= y1; y++)
    for (x = x0; x <= x1; x++)
      keep[y][x] = do_inch (y, x);
  for (y = y0; y <= y1; y++)
    {
      rnd_text (s, 40);
      do_mvaddstr (y, x0, s);
      do_eol ();
    }
  frame ("", 0);
  attrset (A_NORMAL);
  mpair = mattr = 0;
  for (y = y0; y <= y1; y++)
    for (x = x0; x <= x1; x++)
      {
        CHECK (mvaddch (y, x, keep[y][x]) == (m_move (y, x), m_addch ((int) (keep[y][x] & 0xff),
                                              (int) (keep[y][x] >> 8 & 0xff), (int) (keep[y][x] >> 16 & 3))));
        same_pos ();
        if (rnd (400) == 0)
          frame ("", 0);
      }
}

static void
change (void)
{
  char s[128];
  int i, y, x;

  switch (rnd (22))
    {
    case 0: case 1: case 2: case 3: case 4:
      rnd_text (s, rnd (10) == 0 ? 100 : 20);
      do_mvaddstr (rnd_y (), rnd_x (), s);
      break;
    case 5: case 6: case 7: case 8:
      do_move (rnd_y (), rnd_x ());
      do_addch (rnd_ch ());
      break;
    case 9: case 10:
      for (i = rnd (12); i > 0; i--)
        do_addch (rnd_ch ());
      break;
    case 11:
      rnd_text (s, 12);
      do_addstr (s);
      break;
    case 12:
      do_move (rnd_y (), rnd_x ());
      /* FALLTHRU */
    case 13:
      do_eol ();
      break;
    case 14: case 15: case 16:
      do_attr (rnd (4) ? rnd (16) : rnd (256), rnd (3) ? 0 : rnd (4));
      break;
    case 17:
      /* 今ある字の片側だけを上書きする */
      y = rnd (NROW);
      x = rnd (NCOL - 1);
      for (i = 0; i < NCOL - 1 && m[y * NCOL + (x + i) % (NCOL - 1)].ch < 0x81; i++)
        ;
      do_move (y, (x + i) % (NCOL - 1) + rnd (2));
      do_addch (rnd (2) ? 'x' : ' ');
      break;
    case 18:
      do_inch (rnd_y (), rnd_x ());
      break;
    case 19:
      if (rnd (3) == 0)
        save_and_restore ();
      break;
    case 20:
      if (rnd (8) == 0)
        do_pair (1 + rnd (15), rnd (9) - 1, rnd (3) ? 0 : rnd (9) - 1);
      else if (rnd (12) == 0)
        do_clear ();
      break;
    default:
      if (rnd (2))
        do_move (NROW - 1, NCOL - 1 - rnd (3));
      else
        {
          vt_bell ();
          mbells++;
        }
    }
}

/* ---- 余白と、端末の大きさ ---- */

static void
do_side (int line, const char *s, int bold)
{
  vt_side (line, s, bold);
  if (line < 0 || line >= NSIDE)
    return;
  if (m_side_on () && (strcmp (mside[line], s) != 0 || mbold[line] != (bold != 0)))
    mchanged = 1;
  strcpy (mside[line], s);
  mbold[line] = bold != 0;
}

static void
do_log (const char *s)
{
  vt_log (s);
  if (mnlog == NLOG)
    memmove (mlog[0], mlog[1], sizeof (mlog) - TEXT);
  else
    mnlog++;
  strcpy (mlog[mnlog - 1], s);
  if (m_log_on ())
    mchanged = 1;
}

static void
do_lines (void)
{
  int i, n = vt_side_lines ();

  CHECK (n == (m_side_on () ? NSIDE : 0));
  if (n == 0)
    for (i = 0; i < NSIDE; i++)
      mside[i][0] = 0;
}

static void
change_margin (void)
{
  char s[TEXT];
  int i;

  rnd_text (s, rnd (4) ? 40 : 100);
  if (rnd (8) == 0)
    strcat (s, "\x8a");         /* 相手のいない前半 */
  switch (rnd (6))
    {
    case 0:
      do_lines ();
      break;
    case 1:
      do_side (rnd (NSIDE + 2) - 1, rnd (2) ? "" : s, rnd (2));
      break;
    case 2:
      i = rnd (NSIDE);
      strcpy (s, mside[i]);     /* 前と同じ行。送らないはず */
      do_side (i, s, mbold[i]);
      break;
    case 3:
      for (i = rnd (rnd (4) ? 4 : 60); i >= 0; i--)
        {
          rnd_text (s, 70);
          do_log (s);
        }
      break;
    default:
      do_side (rnd (NSIDE), s, rnd (4) == 0);
    }
}

/* 描く側が次に大きさを見たあとの手本。0 は変化なし。同じ大きさでも、知らせが増えていれば描き直す */
static int
size_differs (void)
{
  int cols, rows;
  unsigned long news = tty_size (&cols, &rows);

  return cols != 0 && rows != 0 && (cols != mcols || rows != mrows || news - mnews > (mknown ? 0UL : 1UL));
}

static int
see_size (void)
{
  int cols, rows;

  if (!size_differs ())
    return 0;
  mnews = tty_size (&cols, &rows);
  mknown = 1;
  mcols = cols;
  mrows = rows;
  mfull = 1;
  return 1;
}

/*
 * キー待ちの途中、読むものが無かったとき。大きさが変わって描き直していたら、そこまでを記録する。
 * 描き直すのは大きさに気づいた回の終わりなので、ここから見えるのは次の回
 */
static void
while_waiting (void)
{
  static int late;

  if (fake_out_len > 0)
    {
      CHECK (see_size ());      /* 変わってもいないのに送ってはいけない */
      frame ("", 3);
    }
  late = size_differs () ? late + 1 : 0;
  CHECK (late < 2);
}

static void
on_resize (void)
{
  int cols, rows;

  /* このときは、もう新しい大きさになっている */
  tty_size (&cols, &rows);
  mcols = cols;
  mrows = rows;
  mfull = 1;
  if (rnd (2))
    do_lines ();
  if (rnd (2))
    change_margin ();
  /* 描いたあとの while_waiting に、変わったことが分かるようにする */
  mcols = 0;
}

static int
fix_cols (int cols)
{
  return no_9x && cols >= 96 && cols < 100 ? cols - 4 : cols;
}

static void
rnd_size (int *cols, int *rows)
{
  static const int cs[] = { 1, 2, 79, 80, 81, 82, 95, 96, 97, 98, 99, 100, 101, 120, 153, 154, 155, 160, 300 };
  static const int rs[] = { 1, 2, 23, 24, 25, 26, 27, 28, 50, 64, 65, 66, 67, 120 };

  *cols = fix_cols (rnd (2) ? cs[rnd (19)] : 60 + rnd (120));
  *rows = rnd (2) ? rs[rnd (14)] : 20 + rnd (60);
  if (rnd (20) == 0)
    *cols = *rows = 0;
}

static void
change_size (void)
{
  int i, n = 1 + rnd (4), cols, rows, was[6][2];
  long t = 0;

  frame ("", 0);
  was[0][0] = mcols;
  was[0][1] = mrows;
  /* 1 秒より短い間隔で変わることもある。見落とされた大きさには描かれない */
  for (i = 0; i < n; i++)
    {
      rnd_size (&cols, &rows);
      if (i > 0 && rnd (2))     /* ひとつ前の大きさに戻る。続けて来れば、描く側には回数しか見えない */
        {
          cols = was[i - 1][0];
          rows = was[i - 1][1];
        }
      else if (i > 0 && cols == 0)
        cols = rows = 30;       /* 0 が変化を隠すと、次の知らせまで気づけない。0 は落ち着いているときだけ */
      if (i == n - 1)           /* 最後は遊べる大きさにする。小さいままだと getch が返らない */
        {
          if (cols < NCOL)
            cols = fix_cols (NCOL + rnd (100));
          if (rows < NROW)
            rows = NROW + rnd (60);
        }
      was[i + 1][0] = cols ? cols : was[i][0];
      was[i + 1][1] = cols ? rows : was[i][1];
      t += rnd (3) ? rnd (40) : 150;
      fake_resize (t, cols, rows);
      if (rnd (3) == 0)
        fake_str (20, "x");     /* 小さい間なら捨てられ、そうでなければここで返る */
    }
  fake_str (t + 250, "y");
  fake_idle = while_waiting;
  vt_on_resize (rnd (2) ? on_resize : NULL);
  do
    {
      i = getch ();
      CHECK (i == 'x' || i == 'y');
      see_size ();              /* 気づいたのと同時にキーが来たら、描き直しは次の refresh */
      CHECK (!m_small ());
      if (i == 'x')
        frame ("", 0);
    }
  while (i != 'y' && !vt_dead ());
  vt_on_resize (NULL);
  fake_idle = NULL;
  CHECK (vt_dead () == 0);
}

static void
do_end (void)
{
  int cols, rows;

  if (wide_run && rnd (3) == 0)
    {
      /* 終わるときに初めて見る変化。半分は元の大きさに戻る */
      do
        rnd_size (&cols, &rows);
      while (cols == 0);
      fake_resize (0, cols, rows);
      if (rnd (2))
        fake_resize (0, mcols, mrows);
    }
  endwin ();
  emit ("ENDW", 4);
  emit_sized ();
  emit_out ();
  emit_raw ();
}

static void
do_begin (void)
{
  int cols = 0, rows;

  if (local_run)
    {
      fake_con_junk ();
      mcols = FAKE_COLS;
      mrows = fake_con_rows;
    }
  if (wide_run)
    {
      do
        rnd_size (&fake_cols, &fake_rows);
      while (fake_cols != 0 && (fake_cols < NCOL || fake_rows < NROW));
      mcols = fake_cols ? fake_cols : NCOL;
      mrows = fake_rows ? fake_rows : NROW;
    }
  fake_sized = term_sized;
  CHECK (initscr () == stdscr && stdscr != curscr && LINES == NROW && COLS == NCOL);
  if (!local_run)
    mnews = tty_size (&cols, &rows);
  mknown = cols != 0;
  m_erase (0, NROW * NCOL);
  mpos = mstuck = mpair = mattr = 0;
  memset (mside, 0, sizeof (mside));
  mnlog = 0;
  mbegin = mfull = 1;
}

/* ---- 決まった場面。送る量の目安にもなる ---- */

static void
map_screen (void)
{
  int y, x;

  attrset (COLOR_PAIR (3));
  mpair = 3;
  for (y = 5; y < 15; y++)
    for (x = 20; x < 50; x++)
      {
        do_move (y, x);
        do_addch (y == 5 || y == 14 ? '-' : x == 20 || x == 49 ? '|' : '.');
      }
  attrset (0);
  mpair = 0;
  do_mvaddstr (0, 0, "\x82\xe6\x82\xa4\x82\xb1\x82\xbb\x81\x41\x96\xc0\x8b\x7b\x82\xd6\x81\x42");
  do_mvaddstr (23, 0, "\x8a\x4b: 1  \x8b\xe0\x89\xdd: 0  \x91\xcc\x97\xcd: 12(12)");
  do_move (10, 30);
}

static void
scenes (void)
{
  static chtype keep[NCOL];
  int i, n;

  frame ("最初の画面 (空)", 0);
  for (i = 1; i <= 7; i++)
    do_pair (i, i, COLOR_BLACK);
  for (i = 1; i <= 7; i++)
    do_pair (7 + i, COLOR_BLACK, i);
  map_screen ();
  frame ("部屋 1 つと上下の行", 0);
  do_addch ('.' | COLOR_PAIR (3));
  do_addch ('@');
  do_move (10, 31);
  CHECK (!drawn ());
  refresh ();
  CHECK (local_run ? n_put - put_was == 1 : fake_out_len > 0 && fake_out_len < 30);
  frame ("1 歩", 3);
  frame ("何もしない", 0);
  frame ("何もしない (wrefresh)", 1);
  frame ("描き直し", 2);

  /* メッセージを控えて、別の漢字を書いて、1 バイトごとに refresh しながら戻す */
  for (i = 0; i < 20; i++)
    keep[i] = do_inch (0, i);
  do_mvaddstr (0, 1, "\x8a\xbf\x8e\x9a\x82\xf0\x8f\x91\x82\xad");
  frame ("漢字を 1 桁ずらして上書き", 0);
  for (i = 0; i < 20; i++)
    {
      do_move (0, i);
      do_addch (keep[i]);
      frame ("", 0);
    }

  /* 色の帯: 空白でも見える */
  for (i = 0; i < 15; i++)
    {
      do_move (2 + i, 10);
      for (n = 0; n < 30; n++)
        do_addch (' ' | COLOR_PAIR (i));
    }
  frame ("色の帯", 0);
  attrset (A_REVERSE);
  mattr = 1;
  do_mvaddstr (23, 0, "          ");
  attrset (0);
  mattr = 0;
  frame ("反転の空白", 0);

  /* 右端と右下 */
  for (i = 0; i < NROW; i++)
    {
      do_move (i, NCOL - 1);
      do_addch (0x8a);
    }
  frame ("右端に全角の前半", 0);
  do_mvaddstr (5, NCOL - 1, "\x8a\xbf");
  do_mvaddstr (NROW - 1, NCOL - 1, "\x8a\xbf");
  frame ("右端で分かれる全角", 0);
  do_mvaddstr (NROW - 1, NCOL - 2, "\x8a\xbfz");
  do_eol ();
  frame ("右下の全角", 0);
  do_clear ();
  frame ("clear", 0);
  do_clear ();
  map_screen ();
  frame ("clear して描く", 0);
}

int
main (int argc, char **argv)
{
  int i, k, frames;
  chtype c;

  if (argc != 3 && argc != 4)
    return 2;
  if (argc == 4 && strncmp (argv[3], "local", 5) == 0)
    {
      local_run = 1;
      fake_open_rc = -1;
      fake_con_rc = CON_OK;
      fake_con_rows = strcmp (argv[3], "local32") == 0 ? 32 : 31;
    }
  else
    {
      wide_run = argc == 4;
      no_9x = wide_run && strcmp (argv[3], "wide100") == 0;
    }
  rnd_state = strtoul (argv[1], NULL, 10) * 7919UL;
  frames = atoi (argv[2]);
  do_begin ();

  /* 範囲外はどれも断られ、何も変わらない */
  CHECK (raw () == OK && crmode () == OK && noecho () == OK && nonl () == OK && start_color () == OK);
  CHECK (assume_default_colors (COLOR_WHITE, COLOR_BLACK) == OK);
  CHECK (init_pair (0, 1, 1) == ERR && init_pair (256, 1, 1) == ERR && init_pair (-1, 1, 1) == ERR);
  CHECK (init_pair (1, 8, 0) == ERR && init_pair (1, 0, -2) == ERR && addstr (NULL) == ERR);
  CHECK (mvaddch (NROW, 0, 'x') == ERR && mvaddch (0, NCOL, 'x') == ERR && mvaddstr (-1, 0, "x") == ERR);
  c = mvinch (0, -1);
  CHECK (c == (chtype) ERR);
  same_pos ();

  scenes ();
  for (i = 0; i < frames; i++)
    {
      if (rnd (10) > 0)
        for (k = rnd (rnd (6) ? 6 : 40); k >= 0; k--)
          change ();
      if (rnd (4) == 0)
        for (k = rnd (4); k >= 0; k--)
          change_margin ();
      if (wide_run && rnd (25) == 0)
        change_size ();
      if ((wide_run || local_run) && rnd (200) == 0)
        {
          do_end ();
          do_begin ();
        }
      if (rnd (20) == 0)
        same_cells ();
      frame ("", rnd (12) == 0 ? 2 : rnd (2));
    }

  do_end ();
  emit ("DONE", 4);
  return finish ("t_draw");
}
