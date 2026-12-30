/*
 * fake_con.c -- 台本で動く偽の本体の画面とキーボード (fake_con.h の実装)
 */
#include <stdlib.h>
#include <string.h>
#include "tty_io.h"
#include "con_x68k.h"
#include "fake_tty.h"
#include "fake_con.h"

#define KEYS    4096

struct fake_cell fake_scr[FAKE_ROWS][FAKE_COLS];
int fake_con_rc = CON_NOTCON;
int fake_con_rows = 31;
int fake_cy, fake_cx;
int fake_con_used;
int n_con_open, n_con_close, n_put, n_yield, n_bell;
void (*fake_con_want) (void);

static struct
{
  long at;
  int code;
} keys[KEYS];
static int key_head, key_tail;
static int starved;             /* キーが無いと返したあと、まだ譲っていない */

static void
die (const char *what, long n)
{
  say ("fake_con: ");
  say (what);
  say_num (" ", n);
  say ("\n");
  abort ();
}

static void
need_used (void)
{
  if (!fake_con_used)
    die ("本体の画面を使っていない間に触った", 0);
}

void
fake_con_guard (const char *what)
{
  if (fake_con_used)
    die (what, 0);
}

void
fake_con_junk (void)
{
  int y, x, wide;

  for (y = 0; y < FAKE_ROWS; y++)
    for (x = 0; x < FAKE_COLS; x++)
      {
        wide = (y + x / 2) % 3 == 0;    /* 全角はどれも偶数の桁から */
        fake_scr[y][x].ch = (unsigned char) (!wide ? '#' : x % 2 ? 0xbf : 0x8a);
        fake_scr[y][x].kind = (unsigned char) (!wide ? CELL_HALF : x % 2 ? CELL_TRAIL : CELL_LEAD);
        fake_scr[y][x].attr = (unsigned char) (y % 2 ? 14 : 3);
      }
  fake_cy = 20;
  fake_cx = 5;
}

int
con_open (int *cols, int *rows)
{
  if (fake_con_used)
    die ("con_close の前に、もう一度 con_open した", 0);
  if (fake_con_rc != CON_OK)
    return fake_con_rc;
  n_con_open++;
  fake_con_used = 1;
  starved = 0;
  *cols = FAKE_COLS;
  *rows = fake_con_rows;
  return CON_OK;
}

void
con_close (void)
{
  need_used ();
  n_con_close++;
  fake_con_used = 0;
}

/* (y, x) に書く前に、そこにあった全角の相手を片割れにする */
static void
part (int y, int x)
{
  struct fake_cell *c = &fake_scr[y][x];

  if (c->kind == CELL_LEAD && x + 1 < FAKE_COLS)
    c[1].kind = CELL_BROKEN;
  else if (c->kind == CELL_TRAIL && x > 0)
    c[-1].kind = CELL_BROKEN;
}

static void
set_cell (int y, int x, int ch, int kind, int attr)
{
  part (y, x);
  fake_scr[y][x].ch = (unsigned char) ch;
  fake_scr[y][x].kind = (unsigned char) kind;
  fake_scr[y][x].attr = (unsigned char) attr;
}

void
con_put (int y, int x, int n, const char *s, int attr)
{
  int i, c, low;

  need_used ();
  n_put++;
  if (y < 0 || y >= fake_con_rows || x < 0 || n < 1 || x + n > FAKE_COLS)
    die ("con_put の場所が画面の外", y * 1000L + x);
  if (attr < 1 || attr > 15 || (attr & 3) == 0)
    die ("con_put の属性が違う", attr);
  if (strlen (s) > (size_t) n)
    die ("con_put の文字列が幅より長い", n);
  for (i = 0; i < n; i++)
    {
      c = *s ? (unsigned char) *s++ : ' ';
      if ((c >= 0x81 && c <= 0x9f) || (c >= 0xe0 && c <= 0xef))
        {
          low = (unsigned char) *s;
          if (low < 0x40 || low == 0x7f || low > 0xfc)
            die ("con_put の全角が半分だけ", c);
          s++;
          /* 1 字の中の 2 桁は同時に書かれるので、途中の片割れは作らない */
          set_cell (y, x + i, c, CELL_HALF, attr);
          set_cell (y, x + i + 1, low, CELL_TRAIL, attr);
          fake_scr[y][x + i++].kind = CELL_LEAD;
        }
      else if ((c >= ' ' && c <= '~') || (c >= 0xa1 && c <= 0xdf))
        set_cell (y, x + i, c, CELL_HALF, attr);
      else
        die ("con_put に、そのまま出せないバイト", c);
    }
}

void
con_cursor (int y, int x)
{
  need_used ();
  if (y < 0 || y >= fake_con_rows || x < 0 || x >= FAKE_COLS)
    die ("con_cursor の場所が画面の外", y * 1000L + x);
  fake_cy = y;
  fake_cx = x;
}

void
con_bell (void)
{
  need_used ();
  n_bell++;
}

void
fake_key (long delay, int code)
{
  long t = key_tail > key_head && keys[key_tail - 1].at > fake_now ? keys[key_tail - 1].at : fake_now;

  if (key_head == key_tail)
    key_head = key_tail = 0;
  if (key_tail == KEYS)
    die ("キーを積みすぎた", KEYS);
  keys[key_tail].at = t + delay;
  keys[key_tail++].code = code;
}

int
fake_keys_left (void)
{
  return key_tail - key_head;
}

int
con_key (void)
{
  need_used ();
  if (starved)
    die ("キーを待つ間に、裏に譲っていない", 0);
  if (fake_con_want)
    fake_con_want ();
  if (key_head < key_tail && keys[key_head].at <= fake_now)
    return keys[key_head++].code;
  starved = 1;
  return CON_NONE;
}

void
con_yield (void)
{
  starved = 0;
  n_yield++;
  fake_now++;
  if (fake_idle)
    fake_idle ();
}

/* ---- 本体の画面を使っている間に、呼ばれてはいけないもの。リンクの --wrap で割り込む ---- */

#define WEAK __attribute__ ((weak))     /* test/game は、自分で割り込むものを持っている */

int __real_tty_getb (void);
int __real_tty_hangup (void);
void __real_tty_write (const char *s, int len);
void __real_tty_flush (void);
unsigned long __real_tty_size (int *cols, int *rows);
int __wrap_tty_getb (void);
int __wrap_tty_hangup (void);
void __wrap_tty_write (const char *s, int len);
void __wrap_tty_flush (void);
unsigned long __wrap_tty_size (int *cols, int *rows);

WEAK int
__wrap_tty_getb (void)
{
  fake_con_guard ("本体の画面なのに tty_getb");
  return __real_tty_getb ();
}

WEAK int
__wrap_tty_hangup (void)
{
  fake_con_guard ("本体の画面なのに tty_hangup");
  return __real_tty_hangup ();
}

WEAK void
__wrap_tty_write (const char *s, int len)
{
  fake_con_guard ("本体の画面なのに tty_write");
  __real_tty_write (s, len);
}

WEAK void
__wrap_tty_flush (void)
{
  fake_con_guard ("本体の画面なのに tty_flush");
  __real_tty_flush ();
}

WEAK unsigned long
__wrap_tty_size (int *cols, int *rows)
{
  fake_con_guard ("本体の画面なのに tty_size");
  return __real_tty_size (cols, rows);
}
