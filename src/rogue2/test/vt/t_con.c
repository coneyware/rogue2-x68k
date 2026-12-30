/*
 * t_con.c -- 本体の画面のときの、キー、時間切れ、開始と終了の試験 (描画は t_draw の local)
 *
 * 使っている間に tty_io の関数を呼んだときと、キーを待つ間に譲らなかったときは、fake_con.c が落とす。
 */
#include <string.h>
#include <unistd.h>
#include "curses.h"
#include "vt.h"
#include "tty_io.h"
#include "con_x68k.h"
#include "fake_tty.h"
#include "fake_con.h"

#define IDLE_CS (30L * 60 * 100)        /* 30 分 */

/* 本体で押したときの値 (実測) */
#define K_LEFT  0x3b00
#define K_UP    0x3c00
#define K_RIGHT 0x3d00
#define K_DOWN  0x3e00
#define K_ESC   0x011b
#define K_BS    0x0f08
#define K_RET   0x1d0d
#define K_ENTER 0x4e0d
#define K_SHIFT 0x7000
#define K_CTRL  0x7100
#define K_UPPED 0x8000          /* 離したとき */

static void
local (void)
{
  fake_open_rc = -1;
  fake_con_rc = CON_OK;
  fake_con_junk ();
}

static void
start (void)
{
  local ();
  CHECK (initscr () == stdscr && vt_dead () == 0 && n_con_open == 1);
  refresh ();
}

/* y0 行目から下が、普通の空白か */
static int
blank_from (int y0)
{
  int y, x;

  for (y = y0; y < fake_con_rows; y++)
    for (x = 0; x < FAKE_COLS; x++)
      if (fake_scr[y][x].ch != ' ' || fake_scr[y][x].kind != CELL_HALF || (fake_scr[y][x].attr & 8))
        return 0;
  return 1;
}

/* ゲームの画面の右が、普通の空白か */
static int
right_blank (void)
{
  int y, x;

  for (y = 0; y < 24; y++)
    for (x = 80; x < FAKE_COLS; x++)
      if (fake_scr[y][x].ch != ' ' || fake_scr[y][x].kind != CELL_HALF || (fake_scr[y][x].attr & 8))
        return 0;
  return 1;
}

/* 使い終わった形か。telnet の列は 1 バイトも出ていない */
static int
ended (void)
{
  return n_con_close == 1 && !fake_con_used && fake_cy == 24 && fake_cx == 0 && blank_from (24) && right_blank ()
         && fake_out_len == 0 && *n_close == 0;
}

/* ---- キー ---- */

struct one
{
  int code[12];                 /* 0 で終わり */
  const char *want;             /* getch が順に返すもの */
};

static const struct one game[] = {
  { { K_LEFT, K_DOWN, K_UP, K_RIGHT }, "hjkl" },
  { { K_ESC }, "\033" },
  { { K_ESC, K_UP }, "\033k" },                 /* telnet の列には組み立てない */
  { { K_ESC, 0x1c5b, 0x1e41 }, "\033[A" },
  { { K_RET, K_ENTER, K_RET }, "\r\r\r" },
  { { K_RET, 0x240a }, "\r\n" },                /* RETURN のあとの ^J */
  { { K_BS, 0x2308, 0x1a10, 0x2c03, 0x1f13 }, "\010\010\020\003\023" },
  { { 0x3520, 0x4337, 0x4d33, 0x1151, 0x353f }, " 73Q?" },
  { { K_SHIFT, 0x1151, K_SHIFT | K_UPPED, K_CTRL, K_CTRL | K_UPPED }, "Q" },
  { { 0x1e61 | K_UPPED, 0x1071 | K_UPPED, K_UP | K_UPPED, K_ESC | K_UPPED, K_RET | K_UPPED }, "" },      /* 離したコード */
  { { 0x6300, 0x6c00, 0x3600, 0x5400 }, "" },   /* ファンクションキーなど、字の無いもの */
  { { 0x00b1, 0x00b2, 0x0080, 0x00a0, 0x00fd, 0x1071 }, "q" },  /* カナと、文字でないバイト */
  { { 0x0083, 0x0051, 0x1071 }, "q" },          /* 日本語 FP の全角は、2 バイトとも捨てる */
  { { 0x0081, 0x0040, 0x1071 }, " q" },         /* 全角の空白は半角と同じ */
  { { 0x0082, K_UP }, "k" }                     /* 前半だけのあとは生かす */
};

static const struct one text[] = {
  { { 0x1e61, K_LEFT, K_UP, K_RIGHT, K_DOWN, 0x2e62 }, "ab" },
  { { K_BS, 0x377f }, "\010\010" },
  { { 0x00b1, 0x00df, 0x0080, 0x00a0, 0x00fd }, "\xb1\xdf" },
  { { 0x0082, 0x00a0, 0x0083, 0x0051 }, "\x82\xa0\x83Q" },
  { { K_SHIFT, 0x1e41, K_SHIFT | K_UPPED, K_ESC, K_RET }, "A\033\r" }
};

static const struct one *the;
static int the_text, the_gap;

static void
key_case (void)
{
  const char *p;
  int i;

  start ();
  vt_text_mode (the_text);
  for (i = 0; i < 12 && the->code[i]; i++)
    fake_key (the_gap, the->code[i]);
  fake_key (the_gap, 0x127e);   /* 終わりの印 */
  for (p = the->want; *p; p++)
    CHECK (getch () == (unsigned char) *p);
  CHECK (getch () == '~');
}

/* ESC は続きを待たない。ほかのキーも、届いたその時に返る */
static void
no_wait (void)
{
  long t;

  start ();
  fake_key (0, K_ESC);
  fake_key (0, K_UP);
  t = fake_now;
  CHECK (getch () == 27 && getch () == 'k' && fake_now == t);
}

/* 待っている間は、1 周ごとに譲る。キーがあるうちは譲らない */
static void
yields (void)
{
  int was;

  start ();
  was = n_yield;
  fake_key (0, 0x1e61);
  fake_key (0, 0x1e61);
  CHECK (getch () == 'a' && getch () == 'a' && n_yield == was);
  fake_key (500, 0x1e61);
  CHECK (getch () == 'a' && n_yield - was > 450);       /* 時計は tty_ticks でも少し進む */
}

static void
sleep_yields (void)
{
  long t;
  int was;

  start ();
  fake_key (0, 0x1e61);
  t = fake_now;
  was = n_yield;
  vt_sleep (100);
  CHECK (fake_now - t >= 100 && fake_now - t < 110 && n_yield - was > 90);
  CHECK (fake_keys_left () == 1 && getch () == 'a');
  t = fake_now;
  vt_sleep (0);
  vt_sleep (-1);
  CHECK (fake_now == t);
}

/* 飛んでいる物の 1 歩。20〜30 ミリ秒待ち、もう描いた後で、キーを失わない */
static void
step_waits (void)
{
  long t;
  int was;

  start ();
  fake_key (0, 0x1e61);
  mvaddstr (3, 4, "*");
  refresh ();
  CHECK (fake_scr[3][4].ch == '*');
  t = fake_now;
  was = n_yield;
  vt_step ();
  CHECK (fake_now - t == 3 && n_yield > was);
  CHECK (fake_keys_left () == 1 && getch () == 'a');
}

/* 待つ前に描く */
static void
getch_draws (void)
{
  start ();
  mvaddstr (3, 4, "x");
  fake_key (0, 0x1e61);
  CHECK (fake_scr[3][4].ch == ' ' && getch () == 'a' && fake_scr[3][4].ch == 'x' && fake_cy == 3 && fake_cx == 5);
}

/* ---- 時間切れ ---- */

static void
idle_limit (void)
{
  long t;
  int c, puts;

  start ();
  fake_key (0, 0x1e61);
  CHECK (getch () == 'a');
  t = fake_now;
  c = getch ();
  CHECK (vt_dead () == VT_IDLE && fake_now - t >= IDLE_CS && fake_now - t < IDLE_CS + 200);
  CHECK ((c == 27 && getch () == ' ') || (c == ' ' && getch () == 27));
  puts = n_put;
  mvaddstr (0, 0, "x");
  refresh ();
  vt_bell ();
  CHECK (n_put == puts && n_bell == 0);
  CHECK (endwin () == OK && ended ());
  vt_puts ("bye\n");            /* 終わりのことばは出す */
  CHECK (fake_out_len == 5 && memcmp (fake_out, "bye\r\n", 5) == 0);
}

/* 遊んでいれば切れない。字にならないキーでも、触っていれば数え直す */
static void
not_idle (void)
{
  int i;

  start ();
  for (i = 0; i < 6; i++)
    {
      fake_key (IDLE_CS - 1000, i % 2 ? K_UP : 0x1e61);
      CHECK (getch () == (i % 2 ? 'k' : 'a') && vt_dead () == 0);
    }
  for (i = 0; i < 5; i++)
    fake_key (IDLE_CS - 1000, K_SHIFT);
  fake_key (IDLE_CS - 1000, 0x1e61);
  CHECK (getch () == 'a' && vt_dead () == 0);
}

/* telnet の「切れた」は、本体では見ない */
static void
no_hangup (void)
{
  start ();
  fake_hang_at = fake_now;
  fake_key (300, K_RET);
  CHECK (getch () == '\r' && vt_dead () == 0);
  CHECK (endwin () == OK && ended ());
}

/* ---- 開始と終了 ---- */

static void
refuse (int rc, const char *word)
{
  struct fake_cell was[FAKE_ROWS][FAKE_COLS];

  local ();
  fake_con_rc = rc;
  memcpy (was, fake_scr, sizeof (was));
  CHECK (initscr () == NULL && strstr (vt_error (), word) != NULL && strchr (vt_error (), '\n') == NULL);
  CHECK (memcmp (was, fake_scr, sizeof (was)) == 0 && n_put == 0 && fake_cy == 20 && fake_cx == 5);
  CHECK (n_con_open == 0 && n_con_close == 0 && fake_out_len == 0);
  /* 始まっていないので、何をしても画面に触らない */
  refresh ();
  vt_bell ();
  CHECK (getch () == 27 && getch () == ' ');
  endwin ();
  CHECK (n_put == 0 && n_con_close == 0 && fake_out_len == 0);
  vt_puts ("x\n");
  CHECK (fake_out_len == 3 && memcmp (fake_out, "x\r\n", 3) == 0);
}

static void refuse_notcon (void) { refuse (CON_NOTCON, "telnet"); }
static void refuse_mode (void) { refuse (CON_BADMODE, "768x512"); }

/* telnet でつながっていれば、本体の画面は見にも行かない */
static void
telnet_first (void)
{
  fake_con_rc = CON_OK;
  CHECK (initscr () == stdscr && n_con_open == 0 && n_open == 1);
  refresh ();
  CHECK (fake_out_len > 0 && n_put == 0);
  endwin ();
  CHECK (*n_close == 1 && n_con_close == 0);
}

/* 右の欄の行数と桁数。本体の画面ではいつも 14 桁 */
static void
side_local (void)
{
  start ();
  CHECK (vt_side_lines () == VT_SIDE_LINES && vt_side_cols () == 14);
}

static const int widths[][2] = { { 80, 0 }, { 95, 0 }, { 96, 14 }, { 99, 17 }, { 100, 18 }, { 154, 72 }, { 200, 72 } };
static const int *width;

static void
side_telnet (void)
{
  fake_cols = width[0];
  CHECK (initscr () == stdscr && n_open == 1);
  CHECK (vt_side_lines () == (width[1] ? VT_SIDE_LINES : 0) && vt_side_cols () == width[1]);
}

static void
end_case (void)
{
  int i;

  start ();
  for (i = 0; i < 24; i++)
    mvaddstr (i, 0, "abc");
  vt_log ("log");
  vt_side (0, "a) side", 0);
  vt_side (VT_SIDE_LINES - 1, "w) 45678901234567", 1);
  refresh ();
  CHECK (!blank_from (24) && fake_scr[1][82].ch == 'a' && fake_scr[23][95].ch == '4');
  for (i = 0; i < 20; i++)
    fake_key (0, 0x1e61);
  CHECK (endwin () == OK && ended () && fake_keys_left () == 0);
  CHECK (fake_scr[0][0].ch == 'a' && fake_scr[23][2].ch == 'c');        /* ゲームの画面は残す */
  i = n_put;
  CHECK (getch () == 27 || getch () == 27);     /* 終わったあとは待たない */
  endwin ();
  refresh ();
  vt_bell ();
  vt_sleep (10);
  CHECK (n_put == i && n_con_close == 1 && n_bell == 0);
  vt_puts ("a\nb");
  CHECK (fake_out_len == 4 && memcmp (fake_out, "a\r\nb", 4) == 0);
}

/* キーが来続けていても終わる */
static void
endless_keys (void)
{
  int i;

  start ();
  for (i = 0; i < 1000; i++)
    fake_key (0, 0x1e61);
  CHECK (endwin () == OK && ended () && fake_keys_left () > 0);
}

/* 1 つのプロセスで、終えてからもう一度始める */
static void
again (void)
{
  start ();
  endwin ();
  fake_con_junk ();
  CHECK (initscr () == stdscr && n_con_open == 2);
  refresh ();
  CHECK (blank_from (0));
  fake_key (0, K_UP);
  CHECK (getch () == 'k');
  endwin ();
  CHECK (n_con_close == 2);
}

static void
bell (void)
{
  start ();
  vt_bell ();
  CHECK (n_bell == 1 && fake_out_len == 0);
}

int
main (void)
{
  size_t i;

  for (i = 0; i < 2 * (sizeof (game) / sizeof (*game) + sizeof (text) / sizeof (*text)); i++)
    {
      size_t k = i / 2, n = sizeof (game) / sizeof (*game);

      the = k < n ? &game[k] : &text[k - n];
      the_text = k >= n;
      the_gap = i % 2 ? 3 : 0;
      run_case (the_text ? "text" : "game", key_case);
    }
#define RUN(f) run_case (#f, f)
  RUN (no_wait);
  RUN (yields);
  RUN (sleep_yields);
  RUN (step_waits);
  RUN (getch_draws);
  RUN (idle_limit);
  RUN (not_idle);
  RUN (no_hangup);
  RUN (refuse_notcon);
  RUN (refuse_mode);
  RUN (telnet_first);
  RUN (side_local);
  for (i = 0; i < sizeof (widths) / sizeof (*widths); i++)
    {
      width = widths[i];
      RUN (side_telnet);
    }
  RUN (end_case);
  RUN (endless_keys);
  RUN (again);
  RUN (bell);
  return finish ("t_con");
}
