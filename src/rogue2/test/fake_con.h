/*
 * fake_con.h -- 台本で動く偽の本体の画面とキーボード (con_x68k.h の実装)
 *
 * 画面は、実機の _B_PUTMES の規則でマスに書く。範囲外、全角の半分だけ、実機では幅の変わる字、
 * 使い始める前と終わったあとの書き込みは、その場で落とす。使っている間に tty_io の関数が呼ばれても落とす
 * (実機では、本体の画面に VT100 の列が出たり、「切れた」と誤ったりする)。
 * 時計とプロセスの分け方は fake_tty.h のものを使う。con_yield で時計が 1 進む。
 */
#ifndef FAKE_CON_H
#define FAKE_CON_H

#define FAKE_ROWS   32
#define FAKE_COLS   96

/* マスの中身 */
#define CELL_HALF   0           /* 半角 1 字 */
#define CELL_LEAD   1           /* 全角の前半 */
#define CELL_TRAIL  2           /* 全角の後半 */
#define CELL_BROKEN 3           /* 相手を上書きされた全角の片割れ。refresh のあとに残っていたら間違い */

struct fake_cell
{
  unsigned char ch, kind, attr;
};

extern struct fake_cell fake_scr[FAKE_ROWS][FAKE_COLS];
extern int fake_con_rc;         /* 次の con_open の返り値。はじめは CON_NOTCON */
extern int fake_con_rows;       /* 31 か 32 */
extern int fake_cy, fake_cx;
extern int fake_con_used;       /* con_open から con_close まで */
extern int n_con_open, n_con_close, n_put, n_yield, n_bell;
extern void (*fake_con_want) (void);    /* con_key のたびに、キーを見る前に呼ぶ (NULL = しない) */

/* 使う前の画面を、ごみで埋める。全角もカーソルも置く */
void fake_con_junk (void);

/* 前に積んだキーの delay (1/100 秒) あとに届くキー (上位がスキャンコード、下位が ASCII) を積む */
void fake_key (long delay, int code);
int fake_keys_left (void);

/* 本体の画面を使っている間なら落とす */
void fake_con_guard (const char *what);

#endif
