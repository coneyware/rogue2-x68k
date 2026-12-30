/*
 * con_x68k.h -- 本体の画面とキーボードに触る部分の境目
 *
 * vt_curses.c は、telnet の外で起動されたとき、ここの関数だけで本体の画面に描く。
 * 実機用は con_x68k.c、PC で動かす試験では test/ の偽物がこれを実装する。
 * ここには方針 (何をどの色で描くか、どのキーを使うか) を置かない。それは vt_curses.c の担当。
 * 行と桁は 0 から数える。
 */
#ifndef CON_X68K_H
#define CON_X68K_H

/* con_open の返り値 */
#define CON_OK      0
#define CON_NOTCON  1           /* 標準入力か標準出力が、本体のコンソールではない */
#define CON_BADMODE 2           /* 画面が 768x512 でないか、表示範囲が普段どおりでない */

/* 使う画面の大きさを *cols, *rows に入れる。本体の設定は何も変えない。断るときも変えない */
int con_open (int *cols, int *rows);
void con_close (void);

/* 字の色。CON_WHITE などに CON_BOLD と CON_REV を足す */
#define CON_CYAN    1
#define CON_YELLOW  2
#define CON_WHITE   3
#define CON_BOLD    4
#define CON_REV     8

/* (y, x) から n 桁に s を描く。s が短ければ残りは空白。カーソルは動かない */
void con_put (int y, int x, int n, const char *s, int attr);
void con_cursor (int y, int x);
void con_bell (void);

#define CON_NONE    (-1)        /* キーが来ていない */

/* キーを 1 つ読む。上位 8 ビットがスキャンコード、下位 8 ビットが ASCII。待たない */
int con_key (void);

/* 裏で動いているもの (rexd や telnetd) に 1 回譲る */
void con_yield (void);

#endif
