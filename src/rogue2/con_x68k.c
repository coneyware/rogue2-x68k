/*
 * con_x68k.c -- 本体の画面とキーボード (con_x68k.h の実機用)
 *
 * 描くのもキーを読むのも IOCS を直接呼ぶ。DOS は通さない
 * (DOS で CON に触ると ^C の検査が入り、遊んでいる途中で終わってしまう)。
 * 色は _B_PUTMES の引数で渡し、画面の設定は何も変えないので、途中で落ちても本体に残るものが無い。
 * 注釈に書いた IOCS の性質は、X68000 の実機で測って確かめたもの。
 */
#include <stddef.h>

#define __DOS_INLINE__
#define __IOCS_INLINE__
#include <x68k/dos.h>
#include <x68k/iocs.h>
#include "con_x68k.h"

#define DEV_CHAR    0x80        /* 装置情報: キャラクタデバイス */
#define DEV_CONOUT  0x02
#define DEV_CONIN   0x01

/* _B_KEYINP / _B_KEYSNS は電卓を使うと d3 を壊すことがある。付属の関数は d3 を守らないので自前で呼ぶ */
static int
b_key (int func)
{
  register int d0 __asm__ ("d0") = func;

  __asm__ __volatile__ ("trap #15":"+d" (d0)::"d3", "cc", "memory");
  return d0;
}

/* _B_CONSOL の取得だけ。取得でもカーソルが動くかもしれないので、動いていたら戻す */
static void
get_range (int *pos, int *size)
{
  register int d0 __asm__ ("d0");
  register int d1 __asm__ ("d1");
  register int d2 __asm__ ("d2");
  int cur = _iocs_b_locate (-1, 0);

  d0 = 0x2e;
  d1 = d2 = -1;
  __asm__ __volatile__ ("trap #15":"+d" (d0), "+d" (d1), "+d" (d2)::"cc", "memory");
  *pos = d1;
  *size = d2;
  if (_iocs_b_locate (-1, 0) != cur)
    _iocs_b_locate (cur >> 16, cur & 0xffff);
}

static int
is_dev (int fd, int bits)
{
  int v = _dos_ioctrlgt (fd);

  bits |= DEV_CHAR;
  return v >= 0 && (v & bits) == bits;
}

int
con_open (int *cols, int *rows)
{
  int pos, size, n;

  if (!is_dev (0, DEV_CONIN) || !is_dev (1, DEV_CONOUT))
    return CON_NOTCON;
  if (_iocs_crtmod (-1) != 16)
    return CON_BADMODE;
  get_range (&pos, &size);
  n = (size & 0xffff) + 1;
  /* 32 行使ってよいのは、ファンクションキー行を消しているときだけ */
  if (pos != 0 || size >> 16 != 96 - 1 || (n != 31 && (n != 32 || _dos_c_fnkmod (-1) != 3)))
    return CON_BADMODE;
  *cols = 96;
  *rows = n;
  return CON_OK;
}

/* 設定を変えていないので、戻すものも無い。使い終わりを試験の偽物に知らせるためにある */
void
con_close (void)
{
}

/* カーソルの点滅は描く間だけ止める。止めたまま帰る道を作らない */
void
con_put (int y, int x, int n, const char *s, int attr)
{
  register int d0 __asm__ ("d0");
  register int d1 __asm__ ("d1");
  register int d2 __asm__ ("d2");
  register int d3 __asm__ ("d3");
  register int d4 __asm__ ("d4");
  register const char *a1 __asm__ ("a1");

  _iocs_b_curoff ();
  d0 = 0x2f;                    /* _B_PUTMES */
  d1 = attr;
  d2 = x;
  d3 = y;
  d4 = n - 1;
  a1 = s;
  __asm__ __volatile__ ("trap #15":"+d" (d0), "+d" (d1), "+d" (d2), "+d" (d3), "+d" (d4), "+a" (a1)::"cc",
                        "memory");
  _iocs_b_curon ();
}

void
con_cursor (int y, int x)
{
  _iocs_b_locate (x, y);
}

void
con_bell (void)
{
  _iocs_b_putc (7);
}

int
con_key (void)
{
  if (b_key (1) == 0)
    return CON_NONE;
  return b_key (0) & 0xffff;
}

void
con_yield (void)
{
  _dos_change_pr ();
}
