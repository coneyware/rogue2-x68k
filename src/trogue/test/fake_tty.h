/*
 * fake_tty.h -- 台本で動く偽の tty_io と、試験の道具
 *
 * 時計は自分で進める: 読むものが無い tty_getb で 1、tty_ticks だけを 50 回続けて呼ばれても 1
 * (x68k_delay_cs のように時計だけ見て回る待ちが終わるように)。
 */
#ifndef FAKE_TTY_H
#define FAKE_TTY_H

/* 相手が切れたあとの tty_getb */
#define HANG_NOISE  0           /* 本物の TST と同じく CR と "exit" CR を返し続ける */
#define HANG_QUIET  1           /* 何も来ない */

extern long fake_now;
extern int fake_open_rc, fake_cols, fake_rows;  /* 大きさは、次の tty_open か tty_hangup で tty_size に出る (本物と同じ遅れ方) */
extern long fake_hang_at;       /* この時刻に相手が切れる。-1 = 切れない */
extern int fake_hang_mode;
extern const char *fake_endless;        /* 台本を読み終わったあと、これを繰り返し返し続ける (NULL = しない) */
extern int fake_endless_len;
extern void (*fake_idle) (void);        /* 読むものが無い tty_getb のたびに呼ぶ (NULL = しない) */
extern void (*fake_sized) (int cols, int rows); /* 大きさが 1 つ変わるたびに、見落とされる途中の分も呼ぶ (NULL = しない) */
extern int n_open, n_getb, n_hangup, n_flush, n_write;
extern int *n_close;            /* 親プロセスからも見えるように共有メモリに置く */
extern char *fake_out;
extern long fake_out_len;

/* 前に積んだバイトの delay (1/100 秒) あとに届くバイトを積む */
void fake_bytes (long delay, const char *s, int len);
void fake_str (long delay, const char *s);
/* 今から delay たったら、端末の大きさをこれにする。いくつ積んでもよい (早い順に積む)。
   tty_size に出るのは最後の大きさだけで、途中の分は返り値の回数にだけ残る */
void fake_resize (long delay, int cols, int rows);
int fake_left (void);           /* まだ読まれていないバイト数 */

/* ---- 試験の道具 (printf は使わない) ---- */
void say (const char *s);
void say_num (const char *s, long n);   /* s の後ろに数 */
void check_at (int ok, const char *what, const char *file, int line);
#define CHECK(x)  check_at ((x) != 0, #x, __FILE__, __LINE__)

/* 1 件を別のプロセスで動かす (画面を描く側の「切断」は一度立つと戻らないので)。落ちても固まっても失敗 */
void run_case (const char *name, void (*fn) (void));
int finish (const char *name);  /* 件数を出して終了コードを返す */

#endif
