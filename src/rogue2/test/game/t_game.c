/*
 * t_game.c -- ゲーム丸ごとの試験の本体。run.py が 1 ゲームごとに別プロセスで動かす
 *
 * 本物の vt_curses.c と src/trogue/test/fake_tty.c をリンクし、次を --wrap で差し替える:
 *   tty_getb          キーが無くなったら、適当なキーを積む
 *   play_level の rgetchar (Makefile の sed で play_rgetchar に変える)
 *                     命令待ちの場所。ここで次の命令を決め、状態の検査と書き出しをする
 *   addstr など       80 桁を越えて書いたら止める
 *   message など      余白に残すものと残さないもの (問いかけ) の区別を確かめる
 *   tty_hangup        端末の大きさが変わった所を、見落とされる途中の分も、送ったバイト列の記録 (raw_fp) に入れる
 *   fopen などの入出力  Human68k に合わせ (rename は同名があると失敗)、失敗や停電を起こす
 * 本体の画面で遊ぶとき (local=1) は、../fake_con.c の画面を命令待ちのたびに調べ、キーは con_want で渡す。
 *
 * 引数: 名前=値。名前は下の args_of[] を見る
 */
#define _GNU_SOURCE
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "rogue.h"
#include "curses.h"
#include "vt.h"
#include "message.h"
#include "object.h"
#include "pack.h"
#include "level.h"
#include "save.h"
#include "machdep.h"
#include "invent.h"
#include "fake_tty.h"
#include "con_x68k.h"
#include "fake_con.h"
#include "tty_io.h"

FILE *__real_fopen (const char *, const char *);
size_t __real_fwrite (const void *, size_t, size_t, FILE *);

int rogue_main (int argc, char **argv);
extern boolean wizard;
extern short cur_level, max_level;
int srrandom (int);

/* ---- 引数 ---- */
static long o_seed = 1, o_cmds = 300, o_hang = -1, o_noise,
  o_god, o_gift, o_deep, o_wiz, o_ckpt = -1, o_after = 40, o_failio, o_dieio, o_lost,
  o_nomem, o_win, o_score, o_idle, o_text, o_nohang, o_mapchk = 1,
  o_cols = 80, o_rows = 24, o_resize, o_small, o_local, o_gseed = -1, o_amulet, o_up;
static char *o_dir = ".", *o_out, *o_out2, *o_syms, *o_keys, *o_raw, *o_args, *o_floors;
static struct { const char *name; long *n; char **s; } args_of[] = {
  { "seed", &o_seed, 0 },       /* 乱数の種 (ゲームとキーの両方) */
  { "gseed", &o_gseed, 0 },     /* 時刻から作るゲームの種だけを変える (無ければ seed と同じ) */
  { "args", 0, &o_args },       /* ゲームに渡す引数。空白で区切る。"" は空の引数 */
  { "floors", 0, &o_floors },   /* 階ができるたびに、このファイルに中身を書き足す */
  { "up", &o_up, 0 },           /* deep で階を移るとき、上る割合 (%)。無ければ 12 回に 1 回 */
  { "amulet", &o_amulet, 0 },   /* この命令のときに魔除けを持たせる */
  { "cmds", &o_cmds, 0 },       /* この数の命令のあと切断する */
  { "hang", &o_hang, 0 },       /* この数のバイトを読んだところで切断する (問いかけの途中もある) */
  { "noise", &o_noise, 0 },     /* 1 = 切断のあと、本物の TST のようにごみが届き続ける */
  { "idle", &o_idle, 0 },       /* この命令からあと、キーが来ない (30 分で時間切れ) */
  { "god", &o_god, 0 },         /* 体力と満腹を保つ */
  { "gift", &o_gift, 0 },       /* 持ち物をときどき足す。2 = いっぱいまで足す (右の欄に入りきらない) */
  { "deep", &o_deep, 0 },       /* どこでも > で降りる割合 (%) */
  { "wiz", &o_wiz, 0 },         /* 魔法使いの命令も使う */
  { "ckpt", &o_ckpt, 0 },       /* この命令の前に状態を out に書く。続きの種を固定し、after 個あとで out2 に書く */
  { "after", &o_after, 0 },
  { "nohang", &o_nohang, 0 },   /* 0 = ckpt で切断して保存、1 = 切断せずに続ける */
  { "out", 0, &o_out }, { "out2", 0, &o_out2 }, { "syms", 0, &o_syms },
  { "failio", &o_failio, 0 },   /* この番号の書き込みの操作を失敗させる */
  { "dieio", &o_dieio, 0 },     /* この番号の操作の直前で電源が切れる */
  { "lost", &o_lost, 0 },       /* 停電のとき、書きかけのファイルが 0=そのまま 1=半分 2=空 */
  { "nomem", &o_nomem, 0 },     /* この番号の malloc から失敗する */
  { "win", &o_win, 0 },         /* 魔除けを持って地上に出る */
  { "score", &o_score, 0 },     /* -s を付けて起動する */
  { "mapchk", &o_mapchk, 0 },
  { "text", &o_text, 0 },       /* 文字入力の直接の試験 */
  { "cols", &o_cols, 0 }, { "rows", &o_rows, 0 },       /* 始めの端末の大きさ */
  { "resize", &o_resize, 0 },   /* tty_getb がこの回数くらい呼ばれるたびに、端末の大きさを変える */
  { "small", &o_small, 0 },     /* 1 = 80x24 より小さくもする (その間のキーは捨てられる) */
  { "local", &o_local, 0 },     /* 1 = 本体の画面で遊ぶ。切断は無いので、上の「切断する」は、キーが来なくなって 30 分で終わる */
  { "raw", 0, &o_raw },         /* 送ったバイト列と、命令待ちのときの画面のあるべき姿の記録 (check_screen.py が読む) */
  { "dir", 0, &o_dir }, { "keys", 0, &o_keys },
};

/* ---- 道具 ---- */
static unsigned long long rs;
static unsigned
rnd (unsigned n)
{
  rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17;
  return (unsigned) (rs >> 20) % n;
}

static unsigned char last_keys[32];  /* 最後に読まれたキー。0 は命令の区切り */
static int n_last;
static int in_ack;              /* 「続く」を出して SPACE を待っている */
static int n_io, in_game, ended, n_restored, n_cmd, last_digit;

static void
die (const char *what)
{
  int i, j;
  char b[82];

  for (i = 0; i < LINES; i++)
    {
      for (j = 0; j < COLS; j++)
        b[j] = (char) (mvinch (i, j) & A_CHARTEXT);
      strcpy (b + j, "\n");
      say (b);
    }
  say ("keys");
  for (i = n_last < 32 ? 0 : n_last - 32; i < n_last; i++)
    say_num (last_keys[i % 32] ? " " : "\n  ", last_keys[i % 32]);
  say_num ("\nhero ", rogue.row); say_num (",", rogue.col);
  say_num (" turn of command ", n_cmd); say ("\n");
  say ("BUG ");
  say (what);
  say_num (" level ", cur_level);
  say ("\n");
  abort ();
}

static long n_keys;
static const char *how = "none";

/* ---- 端末の大きさ ---- */

/* 大きさの乱数は別にする。同じ種なら、大きさを変えても変えなくても、ゲームとキーは同じになる */
static unsigned long long rs_size;
static unsigned
rnd_size (unsigned n)
{
  rs_size ^= rs_size << 13; rs_size ^= rs_size >> 7; rs_size ^= rs_size << 17;
  return (unsigned) (rs_size >> 20) % n;
}

static void
change_size (void)
{
  static const int c[] = { 80, 81, 95, 96, 99, 100, 101, 120, 153, 154, 155, 160, 300 };
  static const int r[] = { 24, 25, 26, 27, 30, 50, 64, 65, 66, 100 };
  int cols = c[rnd_size (13)], rows = r[rnd_size (10)];

  if (o_small && rnd_size (4) == 0)
    {
      if (rnd_size (3))
        cols = 1 + (int) rnd_size (79);
      if (rnd_size (3))
        rows = 1 + (int) rnd_size (23);
    }
  if (rnd_size (3) == 0)        /* すぐ元に戻る。ゲームからは、大きさは同じで知らせの回数だけが増えて見える */
    {
      int cols0 = fake_cols, rows0 = fake_rows;

      fake_resize (0, cols, rows);
      if (cols0 > 0 && rows0 > 0)
        {
          cols = cols0;
          rows = rows0;
        }
      else
        cols = 80, rows = 24;
    }
  fake_resize (0, cols, rows);
}

/* raw の記録。O = 送ったバイト列、R = 大きさが変わった、F = 命令待ちの画面のあるべき姿 */
static FILE *raw_fp;
static char logged[40][80];     /* 余白に残したもの。輪 */
static long n_logged;

static void
put_int (long n)
{
  putc ((int) (n & 255), raw_fp); putc ((int) (n >> 8 & 255), raw_fp); putc ((int) (n >> 16 & 255), raw_fp);
}

static void
put_out (void)
{
  if (!raw_fp)
    return;
  if (fake_out_len > 0)
    {
      putc ('O', raw_fp);
      put_int (fake_out_len);
      __real_fwrite (fake_out, 1, (size_t) fake_out_len, raw_fp);
    }
  fake_out_len = 0;
}

static void
put_size (int cols, int rows)
{
  static int c0, r0;

  if (cols <= 0 || rows <= 0)   /* 片方だけでも 0 なら、届いていない */
    cols = 80, rows = 24;
  if (cols == c0 && rows == r0)
    return;                     /* 同じ大きさの知らせだけ。端末の画面は崩れない */
  c0 = cols;
  r0 = rows;
  put_out ();
  putc ('R', raw_fp);
  put_int (cols);
  put_int (rows);
}

int __real_tty_hangup (void);
int
__wrap_tty_hangup (void)
{
  fake_con_guard ("本体の画面なのに tty_hangup");
  fake_sized = raw_fp ? put_size : NULL;        /* 途中の大きさも 1 つずつ記録する */
  return __real_tty_hangup ();
}

/* ---- 右の欄のあるべき中身 ----
 * 狭い欄 (18 桁より狭い) の短い書き方は、get_desc() の長い文を分けて並べ替える。
 * 何が見えてよいかも、長い文から決まる */
static struct side_line
{
  int bold;
  char text[100];               /* 'i' の一覧と同じ長い行 */
  char head[72], tail[28];      /* 短い行。名前と、切ってはいけない後ろ (個数と数字) */
} side_want[23];

static int
is_lead (int c)
{
  return (c >= 0x81 && c <= 0x9f) || (c >= 0xe0 && c <= 0xfc);
}

/* s の頭が pat ならその長さ。違えば止める */
static size_t
skip_text (const char *s, const char *pat)
{
  if (strncmp (s, pat, strlen (pat)) != 0)
    die (s);
  return strlen (pat);
}

/* s の終わりから pat を取り除く。無ければ 0 */
static int
cut_end (char *s, const char *pat)
{
  size_t n = strlen (s), k = strlen (pat);

  if (n < k || strcmp (s + n - k, pat) != 0)
    return 0;
  s[n - k] = 0;
  return 1;
}

/* 全角の数字と符号の列を半角にして out に足す。ほかの字が来たら止まる。返り値は次の位置 */
static char *
half_num (char *s, char *out)
{
  unsigned char *p = (unsigned char *) s;

  out += strlen (out);
  for (; p[0]; p += 2)
    {
      if (p[0] == 0x82 && p[1] >= 0x4f && p[1] <= 0x58)
        *out++ = (char) (p[1] - 0x4f + '0');
      else if (p[0] == 0x81 && (p[1] == 0x7b || p[1] == 0x7c || p[1] == 0x43))
        *out++ = p[1] == 0x7b ? '+' : p[1] == 0x7c ? '-' : ',';
      else
        break;
    }
  *out = 0;
  return (char *) p;
}

/* s の中の、括弧 open_ (2 バイト) から数字、閉じる括弧までを抜き取り、半角にして out に足す。無ければ何もしない */
static void
take_num (char *s, const char *open_, char *out)
{
  char *p, *q;

  for (p = s; *p; p += is_lead (*(unsigned char *) p) && p[1] ? 2 : 1)
    if (strncmp (p, open_, 2) == 0)
      {
        q = half_num (p + 2, out);
        if (q == p + 2 || q[0] != open_[0] || q[1] != open_[1] + 1)
          die ("数字の括弧");
        memmove (p, q + 2, strlen (q + 2) + 1);
        return;
      }
}

static void
set_short (object *o, struct side_line *w)
{
  char s[100], num[24] = "", rest[8] = "", *p = s, *name = name_of (o);

  strcpy (s, w->text + 3);
  if (o->what_is == AMULET)     /* これだけは、長い名前の頭でなく種類の名前。長い名前には、手にしていても印が無い */
    strcpy (s, name);
  else if (w->bold && !cut_end (s, mesg[o == rogue.weapon ? 35 : o == rogue.armor ? 36 : o == rogue.left_ring ? 37 : 38]))
    die ("身に着けている印が無い");
  if (o->what_is == FOOD || (o->quantity > 1 && o->what_is != ARMOR))
    {
      strcpy (w->tail, "x");
      p = half_num (p, w->tail);
      p += skip_text (p, mesg[o->what_is == WEAPON ? 29 : o->what_is != FOOD ? 32 : o->which_kind == RATION ? 30 : 31]);
      if (strcmp (w->tail, "x1") == 0)
        w->tail[0] = 0;
      if (*p == ' ')
        p++;
    }
  if (o->what_is == WEAPON || o->what_is == ARMOR || o->what_is == RING)
    take_num (p, "\201\151", num);      /* （ */
  if (o->what_is == ARMOR || o->what_is == WAND)
    {
      take_num (p, "\201\155", rest);     /* ［ */
      if (rest[0])
        sprintf (num + strlen (num), "[%s]", rest);
    }
  if (o->what_is & (SCROL | POTION | WAND | RING))
    {
      if (!cut_end (p, name))
        die ("種類の名前が無い");
      if (!cut_end (p, mesg[34]) && o->what_is == SCROL)
        cut_end (p, mesg[33]);
      strcat (p, name);
    }
  strcat (w->tail, num);
  memcpy (w->head, w->text, 3);
  strcpy (w->head + 3, p);
}

static void
set_side (void)
{
  object *o;
  struct side_line *w;
  int i, n = 0;

  memset (side_want, 0, sizeof (side_want));
  for (o = rogue.pack.next_object; o; o = o->next_object)
    n++;
  for (i = 0, o = rogue.pack.next_object; i < 23 && o; i++, o = o->next_object)
    {
      w = &side_want[i];
      if (i == 22 && n > 23)
        {
          sprintf (w->text, "\202\331\202\251 %d \214\302", n - 22);  /* ほか n 個 */
          strcpy (w->head, w->text);
          break;
        }
      w->bold = o == rogue.weapon || o == rogue.armor || o == rogue.left_ring || o == rogue.right_ring;
      sprintf (w->text, "%c%c ", o->ichar, o->what_is == ARMOR && o->is_protected ? '}' : ')');
      get_desc (o, w->text + 3, 0);
      set_short (o, w);
    }
}

/* 命令待ちの画面のあるべき姿 */
static void
put_frame (int cmd)
{
  int i, j, n;

  if (!raw_fp)
    return;
  put_out ();
  putc ('F', raw_fp);
  putc (cmd, raw_fp);              /* ひとつ前の命令 */
  put_int (cur_level);
  put_int (n_logged);
  for (i = 0; i < 24; i++)
    for (j = 0; j < 80; j++)
      putc ((int) (mvinch (i, j) & A_CHARTEXT), raw_fp);
  move (rogue.row, rogue.col);
  putc (rogue.row, raw_fp);
  putc (rogue.col, raw_fp);
  for (i = 0; i < 23; i++)
    {
      putc (side_want[i].bold, raw_fp);
      __real_fwrite (side_want[i].text, 1, 100, raw_fp);
      __real_fwrite (side_want[i].head, 1, 72, raw_fp);
      __real_fwrite (side_want[i].tail, 1, 28, raw_fp);
    }
  n = n_logged < 40 ? (int) n_logged : 40;
  putc (n, raw_fp);
  for (i = n; i > 0; i--)
    __real_fwrite (logged[(n_logged - i) % 40], 1, 80, raw_fp);
}

/* 読むものが無くなっていれば、乱数のキーを足す */
static void
fill_keys (void)
{
  if (fake_left () == 0 && fake_hang_at < 0 && (in_game || in_ack) && !(o_idle && n_cmd >= o_idle))
    {
      static const char fill[] = "     \033\033\033\r\ry nabcdefghijklmnopqrstuvwxyz.*-=)]?!/@^%,0123\b\177\020";
      char b[2];
      if (rnd (40) == 0)
        fake_bytes (0, "\212\277\216\232\261", 5);      /* 漢字、カナ */
      else if (rnd (30) == 0)
        fake_bytes (0, "\033[A", 3);
      else
        {
          b[0] = fill[rnd (sizeof (fill) - 1)];
          fake_bytes (rnd (3), b, 1);
        }
    }
}

static void
count_key (int c)
{
  if (c >= 0 && fake_hang_at < 0)
    {
      n_keys++;
      last_keys[n_last++ % 32] = (unsigned char) c;
      if (o_hang >= 0 && n_keys >= o_hang)
        fake_hang_at = fake_now;
    }
}

int __real_tty_getb (void);
int
__wrap_tty_getb (void)
{
  int c;

  fake_con_guard ("本体の画面なのに tty_getb");
  if (o_resize && in_game && rnd_size ((unsigned) o_resize) == 0)
    change_size ();
  fill_keys ();
  c = __real_tty_getb ();
  count_key (c);
  return c;
}

/* ---- 本体の画面 ---- */

/* キーを待つときの本体の画面が、あるべき姿か。getch が描いたあとなので、ゲームの画面と同じはず */
static void
check_local (void)
{
  struct fake_cell *f;
  struct side_line *w;
  char want[81];
  int y, x, y0, x0, c, n;

  getyx (stdscr, y0, x0);
  if (fake_cy != y0 || fake_cx != x0)
    die ("本体のカーソルの位置");
  for (y = 0; y < fake_con_rows; y++)
    for (x = 0; x < FAKE_COLS; x++)
      {
        f = &fake_scr[y][x];
        if (f->kind == CELL_BROKEN)
          die ("本体の画面に全角の片割れ");
        if ((y == 24 || (x >= 80 && (y == 0 || y > 24 || x < 82))) && (f->ch != ' ' || (f->attr & 8)))
          die ("本体の画面の余白にごみ");
        if (y < 24 && x < 80)
          {
            c = (int) (mvinch (y, x) & A_CHARTEXT);
            if (f->ch != c)
              {
                say_num ("row ", y); say_num (" col ", x); say_num (" want ", c); say_num (" got ", f->ch); say ("\n");
                die ("本体の画面がゲームと違う");
              }
          }
      }
  move (y0, x0);
  /* 右の欄は 14 桁。名前だけを、漢字を割らずに切る */
  for (y = 0; y < 23; y++)
    {
      w = &side_want[y];
      for (n = 0; w->head[n]; n += c)
        {
          c = is_lead ((unsigned char) w->head[n]) && w->head[n + 1] ? 2 : 1;
          if (n + c > 14 - (int) strlen (w->tail) && n >= 3)
            break;
        }
      snprintf (want, sizeof (want), "%.*s%s%14s", n, w->head, w->tail, "");
      for (x = 0; x < 14; x++)
        {
          f = &fake_scr[1 + y][82 + x];
          if (f->ch != (unsigned char) want[x] || (want[x] != ' ' && !(f->attr & 4) != !w->bold))
            {
              say (w->text); say (" / "); say (want); say ("\n");
              die ("本体の右の欄が違う");
            }
        }
    }
  /* 下の欄は、新しいものから 6 行 */
  n = n_logged < fake_con_rows - 25 ? (int) n_logged : fake_con_rows - 25;
  for (y = 0; y < n; y++)
    {
      snprintf (want, sizeof (want), "%-80s", logged[(n_logged - n + y) % 40]);
      for (x = 0; x < 80; x++)
        if (fake_scr[25 + y][x].ch != (unsigned char) want[x])
          die ("本体の下の欄が違う");
    }
}

static int local_due;           /* 命令を待つ所。次にキーを見るときに画面を調べる */

/* telnet 用に積んだバイトを、本体のキーの値にして渡す。スキャンコードは使われないので 1 にしておく */
static void
con_want (void)
{
  int c, n = TTY_NONE;

  if (local_due)
    check_local ();
  local_due = 0;
  if (fake_keys_left ())
    return;
  if (fake_hang_at >= 0)
    return;                     /* 人がいなくなった */
  fill_keys ();
  if (!fake_left ())
    return;
  c = __real_tty_getb ();
  count_key (c);
  if (c == 27 && fake_left () >= 2)
    {
      n = __real_tty_getb ();
      count_key (n);
      if (n == '[')
        {
          c = __real_tty_getb ();
          count_key (c);
          fake_key (0, c == 'A' ? 0x3c00 : c == 'B' ? 0x3e00 : c == 'C' ? 0x3d00 : 0x3b00);
          return;
        }
    }
  if (c >= 0)
    fake_key (0, 0x100 | c);
  if (n >= 0)
    fake_key (0, 0x100 | n);
  if (rnd_size (20) == 0)       /* SHIFT の上げ下げ */
    {
      fake_key (0, 0x7000);
      fake_key (0, 0xf000);
    }
}

/* ---- 余白に残すメッセージ ----
 * message() で出したものは、消えるときに 1 回ずつ、出した順に残る。message_prompt() で出したものは残らない。
 * message() で出したまま、続けてキーを待ってはいけない (それは問いかけなので message_prompt() を使う) */
extern boolean msg_cleared, save_is_interactive;
extern char msg_line[];
static char shown[2][80];       /* message() で出して、まだ残していないもの */
static int n_shown;
static char *cancelled;
static int by_message;          /* いちばん新しいのは message() のほう */

void __real_message (char *, boolean);
void
__wrap_message (char *s, boolean intrpt)
{
  if (save_is_interactive && *s)
    {
      if (n_shown == 2)
        die ("message not logged");
      strncpy (shown[n_shown++], s, 79);
    }
  __real_message (s, intrpt);
  by_message = *s != 0;
}

void __real_message_prompt (char *, boolean);
void
__wrap_message_prompt (char *s, boolean intrpt)
{
  __real_message_prompt (s, intrpt);
  by_message = 0;
}

int __real_get_input_line (char *, char *, char *, char *, boolean, boolean);
int
__wrap_get_input_line (char *prompt, char *insert, char *buf, char *if_cancelled, boolean blank, boolean echo)
{
  int n;

  cancelled = if_cancelled;     /* message.c の中から message() で出す */
  n = __real_get_input_line (prompt, insert, buf, if_cancelled, blank, echo);
  by_message = 0;
  return n;
}

void __real_vt_log (const char *);
void
__wrap_vt_log (const char *s)
{
  size_t n = strlen (s);

  if (n == 0 || n > 79)
    die ("log length");
  if (n_shown && !strncmp (s, shown[0], n) && (n >= 78 || !shown[0][n]))
    {
      memcpy (shown[0], shown[1], 80);
      n_shown--;
    }
  else if (!cancelled || strcmp (s, cancelled))
    {
      say ("log ["); say (s); say ("] shown ["); say (n_shown ? shown[0] : "-"); say ("]\n");
      die ("logged something else");
    }
  memset (logged[n_logged % 40], 0, 80);
  strcpy (logged[n_logged++ % 40], s);
  __real_vt_log (s);
}

void __real_wait_for_ack (void);
void __wrap_wait_for_ack (void) { in_ack++; __real_wait_for_ack (); in_ack--; }

int __real_rgetchar (void);
int
__wrap_rgetchar (void)
{
  if (by_message && !in_ack && !msg_cleared && !vt_dead ())
    {
      say ("["); say (msg_line); say ("]\n");
      die ("waits for a key after message()");
    }
  return __real_rgetchar ();
}

/* ---- 画面の検査 ---- */
static void
room_for (int len)
{
  if (vt_getyx (1) + len > COLS)
    {
      say_num ("row ", vt_getyx (0));
      say_num (" col ", vt_getyx (1));
      say_num (" len ", len);
      say ("\n");
      die ("80 columns");
    }
}
int __real_addstr (const char *);
int __real_mvaddstr (int, int, const char *);
int __real_addch (chtype);
int __real_mvaddch (int, int, chtype);
int __real_move (int, int);
int __wrap_addstr (const char *s) { room_for ((int) strlen (s)); return __real_addstr (s); }
int
__wrap_mvaddstr (int y, int x, const char *s)
{
  if (y < 0 || y >= LINES || x < 0 || x + (int) strlen (s) > COLS)
    {
      say_num ("mvaddstr row ", y); say_num (" col ", x); say (" ["); say (s); say ("]\n");
      die ("80 columns");
    }
  return __real_mvaddstr (y, x, s);
}
/* 最後の桁に書くと次の行の頭に進むので、addch の位置はつねに画面の中 */
int __wrap_addch (chtype c) { room_for (1); return __real_addch (c); }
int
__wrap_mvaddch (int y, int x, chtype c)
{
  if (y < 0 || y >= LINES || x < 0 || x >= COLS)
    die ("mvaddch outside");
  return __real_mvaddch (y, x, c);
}
int
__wrap_move (int y, int x)
{
  if (y < 0 || y >= LINES || x < 0 || x >= COLS)
    die ("move outside");
  return __real_move (y, x);
}

/* 命令待ちのとき、画面が地図だけになっていて、地図と物の列が合っていること */
static void
check_state (void)
{
  int i, j, c, at = 0;
  object *o;

  if (vt_getyx (0) != rogue.row || vt_getyx (1) != rogue.col)
    die ("cursor");
  for (i = MIN_ROW; i < ROGUE_LINES - 1; i++)
    for (j = 0; j < ROGUE_COLUMNS; j++)
      {
        c = (int) (mvinch (i, j) & A_CHARTEXT);
        if (c == '@')
          at++;
        if (c > '~' || (c >= 'a' && c <= 'z') || !strchr ("@ .-|#+%^*!?/=)]:,~&ABCDEFGHIJKLMNOPQRSTUVWXYZ", c)
            || (dungeon[i][j] == 0 && c != ' ' && c != '@'))
          {
            say_num ("row ", i); say_num (" col ", j); say_num (" char ", c); say ("\n");
            die ("screen is not the map");
          }
        if ((dungeon[i][j] & MONSTER) && !object_at (&level_monsters, i, j))
          die ("monster mark without monster");
        if ((dungeon[i][j] & OBJECT) && !object_at (&level_objects, i, j))
          die ("object mark without object");
      }
  if (at != 1 && !o_wiz)        /* 魔法使いの ^T と ^X は、罠の上の @ に重ねて描く (上流のまま。封印されていて使えない) */
    { say_num ("count of @: ", at); say ("\n"); die ("@"); }
  for (o = level_monsters.next_object; o; o = o->next_object)
    if (!(dungeon[o->row][o->col] & MONSTER))
      die ("monster without mark");
  for (o = level_objects.next_object; o; o = o->next_object)
    if (!(dungeon[o->row][o->col] & OBJECT))
      die ("object without mark");
  if (rogue.weapon && rogue.weapon->in_use_flags != BEING_WIELDED)
    die ("weapon mark");
  if (rogue.armor && rogue.armor->in_use_flags != BEING_WORN)
    die ("armor mark");
  move (rogue.row, rogue.col);
}

/* ---- 状態の書き出し ----
 * nm で調べたゲームの全変数 (関数の中の static も) を、番地によらない形で書く。
 * これと別に、列になっている物と画面も書く。比べて良い悪いを決めるのは run.py */
extern char __executable_start[], _end[];

static __attribute__ ((no_sanitize_address, noinline)) unsigned char
peek (const unsigned char *p)
{
  return *p;
}

static __attribute__ ((no_sanitize_address)) void
put_mem (FILE *f, const unsigned char *p, long n)
{
  while (n > 0)
    {
      unsigned long long v = 0;
      int i;
      if (((unsigned long) p & 7) == 0 && n >= 8)
        {
          for (i = 7; i >= 0; i--)
            v = v << 8 | peek (p + i);
          if (v >= (unsigned long) __executable_start && v < (unsigned long) _end)
            fprintf (f, " I%llx", v - (unsigned long) __executable_start);
          else if (v >> 40 && v >> 47 == 0)
            fprintf (f, " P");
          else
            fprintf (f, " %llx", v);
          p += 8, n -= 8;
        }
      else
        {
          fprintf (f, " %02x", peek (p));
          p++, n--;
        }
    }
  fprintf (f, "\n");
}

static void
put_list (FILE *f, const char *name, object *o, int is_mon)
{
  int k = 0;

  for (; o; o = o->next_object, k++)
    {
      fprintf (f, "%s.%d flags=%lx damage=%s quantity=%d ichar=%d kill_exp=%d prot=%d cursed=%d class=%d ident=%d",
               name, k, o->m_flags, o->damage, o->quantity, o->ichar, o->kill_exp,
               o->is_protected, o->is_cursed, o->class, o->identified);
      fprintf (f, " which=%d o=%d,%d,%d pos=%d,%d d_ench=%d quiver=%d t=%d,%d hit=%d what=%d picked=%d use=%d%s\n",
               o->which_kind, o->o_row, o->o_col, o->o, o->row, o->col, o->d_enchant, o->quiver,
               o->trow, o->tcol, o->hit_enchant, o->what_is, o->picked_up, o->in_use_flags, is_mon ? " M" : "");
    }
  fprintf (f, "%s.count %d\n", name, k);
}

static int
index_of (object *w)
{
  object *o;
  int k = 0;

  for (o = rogue.pack.next_object; o; o = o->next_object, k++)
    if (o == w)
      return k;
  return -1;
}

static void
put_ids (FILE *f, const char *name, struct id *t, int n)
{
  int i;
  for (i = 0; i < n; i++)
    fprintf (f, "%s.%d value=%d status=%d title=%s real=%s\n", name, i, t[i].value, t[i].id_status,
             t[i].title ? t[i].title : "-", t[i].real ? t[i].real : "-");
}

static void
dump (const char *path)
{
  extern char hit_message[], hunger_str[], *nick_name, *fruit, *color_str;
  extern struct id id_weapons[], id_armors[], id_rings[];
  FILE *f = fopen (path, "w"), *s = fopen (o_syms, "r");
  char line[200], name[120];
  unsigned long addr, size;
  int i, j;

  if (!f || !s)
    die ("dump files");
  while (fgets (line, sizeof (line), s))
    if (sscanf (line, "%lx %lx %119s", &addr, &size, name) == 3)
      {
        fprintf (f, "var %s", name);
        put_mem (f, (unsigned char *) __executable_start + addr, (long) size);
      }
  fclose (s);
  put_list (f, "pack", rogue.pack.next_object, 0);
  put_list (f, "objects", level_objects.next_object, 0);
  put_list (f, "monsters", level_monsters.next_object, 1);
  fprintf (f, "worn %d %d %d %d\n", index_of (rogue.armor), index_of (rogue.weapon),
           index_of (rogue.left_ring), index_of (rogue.right_ring));
  fprintf (f, "hero %d %d %d %d %ld %d %ld %d,%d %d %d\n", rogue.hp_current, rogue.hp_max, rogue.str_current,
           rogue.str_max, rogue.gold, rogue.exp, rogue.exp_points, rogue.row, rogue.col, rogue.fchar, rogue.moves_left);
  fprintf (f, "names %s|%s|%s|%s|%s\n", hit_message, hunger_str, nick_name, fruit, color_str);
  put_ids (f, "id_potions", id_potions, POTIONS);
  put_ids (f, "id_scrolls", id_scrolls, SCROLS);
  put_ids (f, "id_wands", id_wands, WANDS);
  put_ids (f, "id_rings", id_rings, RINGS);
  put_ids (f, "id_weapons", id_weapons, WEAPONS);
  put_ids (f, "id_armors", id_armors, ARMORS);
  for (i = 1; i < ROGUE_LINES; i++)
    {
      fprintf (f, "screen%02d ", i);
      for (j = 0; j < ROGUE_COLUMNS; j++)
        /* 色は比べない。設定で色を変えると、続けた方は描き直した所から変わり、復元した方は全部変わる */
        fprintf (f, "%lx ", mvinch (i, j) & A_CHARTEXT);
      fprintf (f, "\n");
    }
  move (rogue.row, rogue.col);
  fclose (f);
}

/* ---- 階ができるたびの書き出し ----
 * run.py が、同じシードの回どうしで比べる。戻った階の「level N again」は部屋と通路だけを比べる。
 * お守りは持っているかどうかで変わってよいので、別の行に書いて、印も消す */
static void
put_map (FILE *f, const char *name)
{
  int i, j;
  object *o;

  fprintf (f, "%s", name);
  for (i = 0; i < ROGUE_LINES; i++)
    {
      fprintf (f, " ");
      for (j = 0; j < ROGUE_COLUMNS; j++)
        {
          int m = dungeon[i][j];
          if ((m & OBJECT) && (o = object_at (&level_objects, (short) i, (short) j)) && o->what_is == AMULET)
            m &= ~OBJECT;
          fprintf (f, "%x.", m);
        }
    }
  fprintf (f, "\n");
}

static int floor_made;          /* テレポート (use.c) の put_player() では書かない */
void __real_make_level (void);
void
__wrap_make_level (void)
{
  static int started;
  int was = max_level, i, j, big = 0;
  FILE *f;

  __real_make_level ();
  if (!o_floors)
    return;
  floor_made = 1;
  if (!(f = __real_fopen (o_floors, "a")))
    die ("floors");
  if (!started++ && !n_restored)
    {
      fprintf (f, "level 0 new\n");
      put_list (f, "pack", rogue.pack.next_object, 0);
      put_ids (f, "id_potions", id_potions, POTIONS);
      put_ids (f, "id_scrolls", id_scrolls, SCROLS);
      put_ids (f, "id_wands", id_wands, WANDS);
      put_ids (f, "id_rings", id_rings, RINGS);
    }
  fprintf (f, "level %d %s\n", cur_level, cur_level > was || was == 1 ? "new" : "again");
  put_map (f, "base");
  for (i = 0; i < MAXROOMS; i++)
    if (!(rooms[i].is_room & R_NOTHING))
      {
        room *r = &rooms[i];
        big += r->right_col - r->left_col > 40;
        fprintf (f, "room.%d %o %d,%d-%d,%d", i, r->is_room, r->top_row, r->left_col, r->bottom_row, r->right_col);
        for (j = 0; j < 4; j++)
          if (r->doors[j].oth_room != NO_ROOM)
            fprintf (f, " %d:%d %d,%d %d,%d", j, r->doors[j].oth_room, r->doors[j].oth_row, r->doors[j].oth_col,
                     r->doors[j].door_row, r->doors[j].door_col);
        fprintf (f, "\n");
      }
  if (big)
    fprintf (f, "big 1\n");
  fclose (f);
}

/* 怪物の起きている状態は、このあとの wake_room() で隠密の指輪などに左右されるので、その前に書く */
void __real_put_player (short);
void
__wrap_put_player (short nr)
{
  extern short party_room;
  FILE *f;
  object *o;
  int i, k = 0;

  if (!floor_made)
    {
      __real_put_player (nr);
      return;
    }
  if (!(f = __real_fopen (o_floors, "a")))
    die ("floors");
  put_map (f, "full");
  fprintf (f, "party %d\n", party_room);
  for (i = 0; i < MAX_TRAPS; i++)
    if (traps[i].trap_type != NO_TRAP)
      fprintf (f, "trap.%d %d %d,%d\n", i, traps[i].trap_type, traps[i].trap_row, traps[i].trap_col);
  for (o = level_objects.next_object; o; o = o->next_object)
    if (o->what_is == AMULET)
      fprintf (f, "amulet %d,%d\n", o->row, o->col);
    else
      fprintf (f, "object.%d %d.%d x%d at %d,%d %s hit %d ench %d class %d cursed %d prot %d ident %d ichar %d quiver %d\n",
               k++, o->what_is, o->which_kind, o->quantity, o->row, o->col, o->damage, o->hit_enchant, o->d_enchant,
               o->class, o->is_cursed, o->is_protected, o->identified, o->ichar, o->quiver);
  put_list (f, "monster", level_monsters.next_object, 1);
  floor_made = 0;
  __real_put_player (nr);
  fprintf (f, "hero %d,%d\n", rogue.row, rogue.col);
  fclose (f);
}

/* ---- 命令を選ぶ ---- */
static const char dirs[] = "hjklyubn";
static const int drow[] = { 0, 1, -1, 0, -1, -1, 1, 1 }, dcol[] = { -1, 0, 0, 1, -1, 1, -1, 1 };
int can_move (int, int, int, int);

/* (r,c) への最初の一歩。mask で目標を決める。行けなければ 0 */
static int
step_to (unsigned short mask)
{
  static short from[ROGUE_LINES][ROGUE_COLUMNS];
  static short q[ROGUE_LINES * ROGUE_COLUMNS][2];
  int h = 0, t = 0, d, r, c, nr, nc;

  memset (from, -1, sizeof (from));
  q[t][0] = rogue.row; q[t++][1] = rogue.col;
  from[rogue.row][rogue.col] = 100;
  while (h < t)
    {
      r = q[h][0]; c = q[h++][1];
      if ((dungeon[r][c] & mask) && h > 1)
        {
          while (1)
            {
              d = from[r][c];
              nr = r - drow[d]; nc = c - dcol[d];
              if (nr == rogue.row && nc == rogue.col)
                return dirs[d];
              r = nr; c = nc;
            }
        }
      for (d = 0; d < 8; d++)
        {
          nr = r + drow[d]; nc = c + dcol[d];
          if (nr < MIN_ROW || nr > ROGUE_LINES - 2 || nc < 0 || nc >= ROGUE_COLUMNS || from[nr][nc] >= 0
              || !can_move (r, c, nr, nc))
            continue;
          from[nr][nc] = (short) d;
          q[t][0] = (short) nr; q[t++][1] = (short) nc;
        }
    }
  return 0;
}

static void
push (const char *s)
{
  fake_bytes (0, s, (int) strlen (s));
}

static void
use_item (void)
{
  char b[8] = "", *p = b;
  object *o;
  int n = 0, k;

  for (o = rogue.pack.next_object; o; o = o->next_object)
    n++;
  if (!n)
    return;
  k = (int) rnd ((unsigned) n);
  for (o = rogue.pack.next_object; k--; o = o->next_object);
  if (rnd (6) == 0)
    {
      *p++ = "drcIwtez"[rnd (8)];
      if (p[-1] == 't' || p[-1] == 'z')
        *p++ = dirs[rnd (8)];
      *p++ = (char) o->ichar;
      push (b);
      if (b[0] == 'c')
        {
          push (rnd (2) ? "\212\277\216\232\203\\\261" : "abcdefghijklmnopqrstuvwxyz0123456789");
          for (n = (int) rnd (6); n > 0; n--)
            push ("\b");
          push ("\r");
        }
      return;
    }
  switch (o->what_is)
    {
    case FOOD: *p++ = 'e'; break;
    case POTION: *p++ = rnd (6) ? 'q' : 't'; break;
    case SCROL: *p++ = 'r'; break;
    case ARMOR: push ("T   "); *p++ = 'W'; break;
    case WEAPON: *p++ = (o->which_kind <= SHURIKEN && rnd (3)) ? 't' : 'w'; break;
    case WAND: *p++ = 'z'; break;
    case RING: if (rnd (3) == 0) push (rnd (2) ? "Rl " : "Rr "); *p++ = 'P'; break;
    default: *p++ = 'I'; break;
    }
  if (b[0] == 't' || b[0] == 'z')
    *p++ = dirs[rnd (8)];
  *p++ = (char) o->ichar;
  *p = 0;
  push (b);
  if (o->what_is == RING)
    push (rnd (2) ? "l" : "r");
}

static void
gen_command (void)
{
  char b[8] = "";
  int c, r = (int) rnd (100);

  if (o_god)
    {
      rogue.hp_max = 700; rogue.hp_current = 700;
      if (rogue.moves_left < 400 && rnd (4))
        rogue.moves_left = 1200;
      print_stats (STAT_HP);
    }
  if (o_gift && rnd (o_gift > 1 ? 2 : 12) == 0 && pack_count (0) < MAX_PACK_COUNT - (o_gift > 1 ? 0 : 2))
    add_to_pack (gr_object (), &rogue.pack, 1);
  if (!o_wiz)
    wizard = 0;
  if (o_amulet && n_cmd == o_amulet)
    {
      object *a = alloc_object ();
      a->what_is = AMULET;
      add_to_pack (a, &rogue.pack, 1);
    }
  if (o_win && n_cmd == o_win)
    {
      object *a = alloc_object ();
      a->what_is = AMULET;
      add_to_pack (a, &rogue.pack, 1);
      cur_level = 1;            /* 次の < で地上へ出る */
      wizard = 0;
      dungeon[rogue.row][rogue.col] |= STAIRS;
      dungeon[rogue.row][rogue.col] &= (unsigned short) ~TRAP;
      push ("<");
      return;
    }
  if ((int) rnd (100) < o_deep)
    {
      wizard = 1;
      push ((o_up ? (long) rnd (100) >= o_up || cur_level < 3 : rnd (12) || cur_level < 5) ? ">" : "<");
      return;
    }
  if (dungeon[rogue.row][rogue.col] & STAIRS && rnd (2))
    push (">");
  else if (r < 25 && (c = step_to (STAIRS)))
    b[0] = (char) (rnd (4) ? c : c - 32), push (b);
  else if (r < 40 && (c = step_to (OBJECT)))
    b[0] = (char) c, push (b);
  else if (r < 48 && (c = step_to (MONSTER)))
    b[0] = "fF"[rnd (2)], b[1] = (char) c, push (b);
  else if (r < 55)
    b[0] = dirs[rnd (8)], push (b);
  else if (r < 65)
    b[0] = (char) (rnd (2) ? dirs[rnd (8)] - 32 : dirs[rnd (8)] & 31), push (b);
  else if (r < 85)
    use_item ();
  else if (r < 90)
    push (rnd (2) ? "5s" : rnd (2) ? "20s" : "99.");
  else if (r < 97)
    {
      static const char *info[] = { "i", "I*", ")", "]", "=", "\020\020\020", "D?", "D ", "/A", "/@", "?", "@", "v", "o",
        "^h", ",", "a", "mh", "3l", "\022", "\001", "D!", "\177", "\003", "!", "\004", "&", "Q ", "Qn", "z", "d",
        "I", "r", "w", "R", "o\r\r\r\r\r\r\r\r", "on\ny\rabc\b\b\r\r\r", "12\033", "0", "\030", "\027" };
      push (info[rnd (sizeof (info) / sizeof (info[0]))]);
    }
  else if (o_wiz)
    {
      static const char wk[] = "\011\023\024\017\001\003\007\015\030";
      b[0] = wk[rnd (sizeof (wk) - 1)];
      push (b);
      if (b[0] == 3 || b[0] == 7)
        {
          b[0] = "!?/=)]:,*"[rnd (9)]; b[1] = (char) ('a' + rnd (26)); b[2] = 0;
          push (b);
        }
    }
  else
    push (".");
  if (rnd (3) == 0)
    push (rnd (2) ? " " : "\033");
}

/* rand_around() の並べ替えの種は保存していない (run.py の説明を見る)。
 * 続きを比べるときは両方で同じ並びにする */
extern char t_pos[] __asm__ ("t_pos");

static void
same_random (void)
{
  memcpy (t_pos, "\010\007\001\003\004\005\002\006\0", 9);
  srrandom (4321);
  rs = 88172645463325252ULL;
}

static void
report (void)
{
  say ("END ");
  say (how);
  say_num (" restored ", n_restored);
  say_num (" gold ", rogue.gold);
  say_num (" cmds ", n_cmd);
  say_num (" keys ", n_keys);
  say_num (" level ", cur_level);
  say_num (" max ", max_level);
  say_num (" io ", n_io);
  say ("\n");
}

int
play_rgetchar (void)
{
  static int restored_ckpt, last;
  int c;

  in_game = 1;
  if (msg_cleared && n_shown)
    die ("message not logged");
  if (!last_digit)              /* 回数の途中では、下の gen_command が足した物がまだ欄に無い */
    {
      if (raw_fp || o_local)
        set_side ();
      put_frame (last);
      local_due = 1;
    }
  if (last_digit)
    {
      if (fake_left () == 0 && fake_hang_at < 0)
        push ("\033");
      goto get;
    }
  if (low_memory)               /* 足りなくなったら、次の命令を待たずに保存して終わるはず */
    die ("low_memory");
  n_cmd++;
  last_keys[n_last++ % 32] = 0;
  if (vt_dead ())
    die ("command after disconnect");
  if (o_mapchk)
    check_state ();
  if (o_keys)
    {
      if (n_cmd == 1)
        push (o_keys);
      if (fake_left () == 0)
        fake_hang_at = fake_now;
      goto get;
    }
  if (n_cmd == o_ckpt)
    {
      do                        /* 読み残しを、vt_curses.c の中の 1 バイトも含めて捨てる */
        {
          if (!fake_left ())
            push ("x");
          c = getch ();
        }
      while (c != 'x' || fake_left () || fake_keys_left ());
      check_message ();
      move (rogue.row, rogue.col);
      if (o_nohang)
        {
          dump (o_out);
          same_random ();
          restored_ckpt = 1;
        }
      else
        fake_hang_at = fake_now;
    }
  if (restored_ckpt && n_cmd == o_ckpt + o_after)
    {
      check_message ();
      dump (o_out2);
      how = "ckpt";
      put_out ();
      report ();
      fflush (NULL);
      _exit (0);
    }
  if (n_cmd > o_cmds && fake_hang_at < 0)
    fake_hang_at = fake_now;
  if (fake_left () == 0 && fake_hang_at < 0 && !(o_idle && n_cmd >= o_idle))
    gen_command ();
 get:
  last = c = __real_rgetchar ();
  last_digit = c >= '0' && c <= '9';
  return c;
}

void __real_leave_game (void);
void
__wrap_leave_game (void)
{
  how = "saved";
  if (o_mapchk)
    check_state ();
  if (o_ckpt >= 0 && !o_nohang && n_cmd == o_ckpt)
    dump (o_out);
  __real_leave_game ();
}

void __real_restore (char *);
void __wrap_restore (char *p) { __real_restore (p); n_restored++; }
void __real_killed_by (object *, short);
void __wrap_killed_by (object *m, short o) { how = "died"; __real_killed_by (m, o); }
void __real_byebye (void);
void
__wrap_byebye (void)
{
  how = "quit";
  __real_byebye ();
  how = "none";                 /* やめるのをやめた */
}
void __real_win (void);
void __wrap_win (void) { how = "won"; __real_win (); }
int __wrap_md_gseed (void) { return (int) (o_gseed >= 0 ? o_gseed : o_seed); }

/* ---- 入出力。書く側の操作に番号を付けて、失敗させたり、そこで止めたりする ---- */
static char cur_tmp[300];
static FILE *cur_fp;
void clean_up (char *);

static int
io_fails (void)
{
  n_io++;
  if (n_io == o_dieio)
    {
      struct stat st;
      if (cur_fp)
        {
          if (o_lost == 0)
            fflush (cur_fp);
          if (stat (cur_tmp, &st) == 0 && truncate (cur_tmp, o_lost == 2 ? 0 : o_lost == 1 ? st.st_size / 2 : st.st_size))
            _exit (3);
        }
      say_num ("POWER OFF at io ", n_io);
      say ("\n");
      _exit (77);
    }
  return n_io == o_failio;
}

int __real_fclose (FILE *);
int __real_rename (const char *, const char *);
int __real_unlink (const char *);

FILE *
__wrap_fopen (const char *p, const char *m)
{
  FILE *f;

  if (m[0] != 'w')
    return __real_fopen (p, m);
  if (io_fails ())
    {
      errno = EACCES;
      return NULL;
    }
  f = cur_fp = __real_fopen (p, m);
  strncpy (cur_tmp, p, sizeof (cur_tmp) - 1);
  return f;
}
size_t
__wrap_fwrite (const void *b, size_t s, size_t n, FILE *f)
{
  if (f != cur_fp)
    return __real_fwrite (b, s, n, f);
  if (io_fails ())
    return 0;
  return __real_fwrite (b, s, n, f);
}
int
__wrap_fclose (FILE *f)
{
  if (f == cur_fp)
    {
      int bad = io_fails ();
      cur_fp = NULL;
      if (bad)                  /* たまっていた分が書けなかった */
        {
          __real_fclose (f);
          if (truncate (cur_tmp, 1000))
            _exit (3);
          return EOF;
        }
    }
  return __real_fclose (f);
}
int
__wrap_rename (const char *a, const char *b)
{
  struct stat st;

  if (io_fails ())
    return -1;
  if (stat (b, &st) == 0)       /* DOS _RENAME と同じ */
    {
      errno = EEXIST;
      return -1;
    }
  return __real_rename (a, b);
}
int
__wrap_unlink (const char *p)
{
  if (io_fails ())
    return -1;
  return __real_unlink (p);
}

char *__real_md_malloc (int);
char *
__wrap_md_malloc (int n)
{
  static int k;
  if (o_nomem && in_game && ++k >= o_nomem)
    return NULL;
  return __real_md_malloc (n);
}

/* ---- 終わり ---- */
static void
at_end (void)
{
  if (!ended)
    {
      ended = 1;
      put_out ();
      if (!o_local && n_open && *n_close == 0)
        die ("exit without endwin");
      if (o_local)
        {
          if (n_con_open != n_con_close)
            die ("本体の画面を片付けずに終わった");
          if (memchr (fake_out, 27, (size_t) fake_out_len))
            die ("本体の画面に ESC の列");
        }
      report ();
    }
}

/* ---- 文字入力 ---- */
#define KAN "\212\277"          /* 漢 */
#define JI  "\216\232"          /* 字 */
#define HYO "\225\134"          /* 表。2 バイト目が 0x5c */
static void
line (const char *keys, const char *want, int back)
{
  char buf[200];
  int n, i;

  memset (buf, '#', sizeof (buf));
  in_game = 0;
  push (keys);
  n = get_input_line ("name?", "", buf, "gone", 0, 1);
  if (strcmp (buf, want) || n != (strchr (keys, '\033') && !strchr (keys, '[') ? 0 : (int) strlen (want)))
    {
      say ("NG keys ["); say (keys); say ("] got ["); say (buf); say ("] want ["); say (want);
      say_num ("] ret ", n); say ("\n");
      ended = 1;
      exit (1);
    }
  for (i = 0; i < back; i++)
    if ((mvinch (0, 5 + (int) strlen (want) + i) & A_CHARTEXT) != ' ')
      die ("BS leaves a half character");
  if (fake_left ())
    die ("keys left");
  push ("a\261" KAN);           /* 文字入力から抜けたあとは、漢字が捨てられる */
  if (__real_rgetchar () != 'a')
    die ("text mode");
  push ("b");
  if (__real_rgetchar () != 'b')
    die ("text mode stays on");
  check_message ();
}

static void
text_test (void)
{
  char big[200], cut[200];
  int i;

  clear ();
  line ("abc\r", "abc", 0);
  line (KAN JI "\r", KAN JI, 0);
  line (KAN JI "\b\r", KAN, 2);
  line ("a" KAN "\b\bb\r", "b", 0);
  line (HYO "\b\r", "", 2);
  line (HYO "x\b\r", HYO, 1);
  line ("\261\262\b\r", "\261", 1);
  line (KAN "\261\b\b\r", "", 3);
  line ("\b\b\ba\r", "a", 0);
  line ("a\177b\r", "b", 0);       /* 文字入力中の DEL は BS */
  line ("abc\033", "abc", 0);
  line ("a\033[Ab\r", "ab", 0);
  line ("  ab  \r", "ab", 0);
  /* 長すぎる入力: 画面の右端で止まり、漢字の半分は残らない */
  for (i = 0; i < 100; i++)
    memcpy (big + 2 * i % 198, KAN, 2);
  for (i = 0; i < 2; i++)
    {
      char buf[200];
      memset (buf, 0, sizeof (buf));
      push (i ? "x" : "");
      fake_bytes (0, big, 196);
      push ("\r");
      get_input_line ("name?", "", buf, "gone", 0, 1);
      strcpy (cut, i ? "x" : "");
      while (strlen (cut) + 2 <= strlen (buf))
        strcat (cut, KAN);
      say_num ("long line: ", (long) strlen (buf));
      say ("\n");
      if (strcmp (cut, buf) || strlen (buf) < 20 || (mvinch (1, 0) & A_CHARTEXT) != ' ')
        die ("long line");
      check_message ();
    }
  /* 0 行目の長いメッセージに「続く」が付いても、次の行に出ない */
  for (i = 0; i < 6 * 200; i++)
    {
      int n = i % 200, k;
      static const char *head[] = { "", "a", "ab" };
      strcpy (cut, head[i / 200 % 3]);
      for (k = (int) strlen (cut); k + 2 <= n; k += 2)
        strcat (cut, i / 600 ? KAN : HYO);
      message (cut, 0);
      push (" ");
      message (cut, 1);
      for (k = 0; k < 80; k++)
        if ((mvinch (1, k) & A_CHARTEXT) != ' ')
          die ("message wraps to the map");
      check_message ();
      while (fake_left ())
        __real_tty_getb ();
    }
  say ("text ok\n");
  ended = 1;
  exit (0);
}

/* 設定 (o) を変えるたびに 80 バイトまで捨てられる。上流のまま。人が打つ回数なので害は無い */
const char *__lsan_default_suppressions (void);
const char *__lsan_default_suppressions (void) { return "leak:env_get_value\n"; }
const char *__lsan_default_options (void);
const char *__lsan_default_options (void) { return "print_suppressions=0"; }

int
main (int argc, char **argv)
{
  static char prog[300], *args[12];
  int i, j, n = 0;

  for (i = 1; i < argc; i++)
    {
      char *v = strchr (argv[i], '=');
      if (!v)
        return 2;
      *v++ = 0;
      for (j = 0; j < (int) (sizeof (args_of) / sizeof (args_of[0])); j++)
        if (!strcmp (args_of[j].name, argv[i]))
          {
            if (args_of[j].n)
              *args_of[j].n = atol (v);
            else
              *args_of[j].s = v;
            break;
          }
      if (j == (int) (sizeof (args_of) / sizeof (args_of[0])))
        return 2;
    }
  rs = (unsigned long long) o_seed * 0x9e3779b97f4a7c15ULL + 12345;
  rs_size = rs ^ 0x5555;
  fake_cols = (int) o_cols;
  fake_rows = (int) o_rows;
  if (o_raw)
    {
      if (!(raw_fp = __real_fopen (o_raw, "wb")))
        return 2;
      put_size (fake_cols, fake_rows);
    }
  if (o_local)
    {
      fake_open_rc = -1;
      fake_con_rc = CON_OK;
      fake_con_want = con_want;
      fake_con_junk ();
    }
  fake_hang_mode = o_noise ? HANG_NOISE : HANG_QUIET;
  alarm (120);
  atexit (at_end);
  snprintf (prog, sizeof (prog), "%s/rogue2.x", o_dir);
  args[n++] = prog;
  if (o_score)
    args[n++] = "-s";
  if (o_args)
    {
      char *p = strtok (o_args, " ");
      for (; p && n < 11; p = strtok (NULL, " "))
        args[n++] = strcmp (p, "\"\"") ? p : "";
    }
  if (o_text)
    {
      extern int init (int, char **);
      md_set_home (prog);
      if (init (n, args))
        return 1;
      text_test ();
    }
  if (o_score)
    in_game = 1;
  return rogue_main (n, args);
}
