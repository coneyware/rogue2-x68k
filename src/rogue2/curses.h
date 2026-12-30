/*
 * curses.h -- rogue2 が使う分だけの小さな curses。実装は vt_curses.c
 *
 * 本物と同じ名前で同じ意味のものだけを置く。本物に無いものは vt.h にある。
 * 画面は 80x24 固定で、1 セルに 1 バイト (Shift-JIS)。全角は前半と後半を 1 バイトずつ
 * 続けて書けばよい (ゲームは画面を 1 バイトずつ控えて、1 バイトずつ書き戻す)。
 */
#ifndef CURSES_H
#define CURSES_H

#include <stddef.h>

typedef unsigned long chtype;
typedef unsigned long attr_t;
typedef struct vt_window WINDOW;

extern WINDOW *stdscr, *curscr;
extern int LINES, COLS;

/* chtype: 下から文字 8 ビット、色の組 8 ビット、属性。score.c が (組 << 8) を直接使う */
#define A_CHARTEXT    0x000000ffUL
#define A_COLOR       0x0000ff00UL
#define A_REVERSE     0x00010000UL
#define A_BOLD        0x00020000UL
#define A_NORMAL      0UL
#define A_STANDOUT    A_REVERSE
#define COLOR_PAIR(n) ((chtype) (n) << 8)

enum
{
  COLOR_BLACK, COLOR_RED, COLOR_GREEN, COLOR_YELLOW,
  COLOR_BLUE, COLOR_MAGENTA, COLOR_CYAN, COLOR_WHITE
};

#ifndef ERR
#define ERR (-1)
#define OK  0
#endif

WINDOW *initscr (void);         /* 使える画面でなければ NULL。理由は vt_error() */
int endwin (void);              /* 何度呼んでもよい */
int raw (void);
int crmode (void);
int noecho (void);
int nonl (void);

int start_color (void);
int assume_default_colors (int fg, int bg);
int init_pair (short pair, short fg, short bg);

int move (int y, int x);
int addch (chtype ch);
int mvaddch (int y, int x, chtype ch);
int addstr (const char *s);
int mvaddstr (int y, int x, const char *s);
chtype mvinch (int y, int x);
int clear (void);
int clrtoeol (void);
int refresh (void);
int wrefresh (WINDOW *win);     /* curscr なら、画面を消して全部描き直す */

int attrset (attr_t a);
int attron (attr_t a);
int attroff (attr_t a);
int standout (void);
int standend (void);
/* pair は本物では short *。ゲームが int * を渡しているので、それに合わせる */
int attr_get (attr_t *attrs, int *pair, void *opts);

int getch (void);               /* キーを待つ。返し方は vt.h */

int vt_getyx (int which);       /* 0 = 行、1 = 桁 */
#define getyx(w, y, x)  ((void) (w), (y) = vt_getyx (0), (x) = vt_getyx (1))

#endif
