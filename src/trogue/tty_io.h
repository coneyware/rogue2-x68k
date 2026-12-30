/*
 * tty_io.h -- DOS と TST に触る部分の境目
 *
 * 画面を描く側 (rogue2 では vt_curses.c) は、ここの関数だけで端末とやりとりする。
 * 実機用は tty_io.c、PC で動かす試験では test/ の偽物がこれを実装する。
 * ここには方針 (切断をいつ調べるか、何分で時間切れにするか) を置かない。それは画面を描く側の担当。
 */
#ifndef TTY_IO_H
#define TTY_IO_H

#define TTY_NONE  (-1)          /* いま読めるバイトが無い */

/*
 * 端末を使い始める。telnet の中 (TST が telnet モードでソケットを覚えている) なら 0 を返し、
 * 端末の大きさを *cols, *rows に入れる (届いていなければ両方 0)。telnet の外なら -1。
 * ^C で落ちないようにする細工もここで入れる。
 */
int tty_open (int *cols, int *rows);

/* tty_open でした細工を元に戻す。何度呼んでもよい。画面の後始末 (エスケープ) は呼ぶ側がする */
void tty_close (void);

/* そのまま (改行の変換なしで) 送る。TST のバッファに残ることがある */
void tty_write (const char *buf, int len);

/* TST のバッファに残っている出力を送り切る。届いているキーは捨てない */
void tty_flush (void);

/* 1 バイト読む (0〜255)。待たない。無ければ、ほかのスレッドに 1 回譲ってから TTY_NONE */
int tty_getb (void);

/* 相手が切れていれば 1。TST のダンプを読むので、毎回の tty_getb ごとには呼ばないこと */
int tty_hangup (void);

/*
 * 端末の大きさ。最後の tty_hangup (か tty_open) で読んだ値を返すだけで、実機には問い合わせない。
 * まだ届いていなければ両方 0。途中で変わった大きさも、tty_getb を回していればここに出る。
 * 返り値は、大きさの知らせを受けた回数。同じ大きさでも、増えていれば途中で変わって戻ったかもしれない
 * (端末の画面は、そのとき崩れている)。始まりは 0 とは限らないので、前に見た値と比べること
 */
unsigned long tty_size (int *cols, int *rows);

/* 起動からの時間 (1/100 秒)。日をまたいでも戻らない */
long tty_ticks (void);

#endif
