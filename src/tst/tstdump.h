/*
 * tstdump.h -- TST デバイスが IOCTRL 入力で返すダンプ構造体と、IOCTRL 出力の操作
 *
 * 端末ドライバ TST と、TST を使うプログラムで共有する。全部ビッグエンディアン。
 * long と 64 バイト配列だけなのでパディングは入らない (268 バイト)。
 */
#ifndef TSTDUMP_H
#define TSTDUMP_H

#define TST_MAGIC  0x54535435UL   /* 'TST5' */
#define TST_RING   64             /* 履歴・出力リングの大きさ (2 のべき) */

/* IOCTRL 出力 (コマンド 12) の操作番号。バッファは struct tstioctl */
#define TST_OP_FORGET  0          /* ソケットを忘れる */
#define TST_OP_SCAN    1          /* xip の trap 番号を探して控える (xip は呼ばない) */
#define TST_OP_VERSION 2          /* xip のバージョン取得を 1 回呼び、戻り値を控える */
#define TST_OP_SOCKET  3          /* arg = xip のソケット番号。以後の出力をソケットへ流し、
                                     入力をソケットから取る。待ち方は TST_WAIT_NONE に、
                                     シェル用モードと telnet モードは切に、
                                     切断後に流す列は TST_FEED_SHELL に、
                                     端末の大きさ (tn_cols / tn_rows) は 0 に戻る (操作 0 も同じ) */
#define TST_OP_WAIT    4          /* arg = 入力の待ち方 (TST_WAIT_*)。操作 3 の後に送る */
#define TST_OP_SHELL   5          /* arg = 1 でシェル用モード入、0 で切。操作 3 の後に送る
                                     (ソケットが未設定のときの「入」は何もしない) */
#define TST_OP_TELNET  6          /* arg = 1 で telnet モード入、0 で切。操作 3 の後に送る
                                     (ソケットが未設定のときの「入」は何もしない) */
#define TST_OP_FEED    7          /* arg = シェル用モードで切断後に流す列 (TST_FEED_*。ほかの値は何もしない)。
                                     流す位置は先頭に戻る。切断後なら先読みの取り置きも捨てる */

/* 入力 (コマンド 4) でソケットにデータが無いときの待ち方 */
#define TST_WAIT_NONE  0          /* 待たない。無ければすぐ 0x1A */
#define TST_WAIT_SPIN  1          /* その場で回って socklen を見続ける (譲らない) */
#define TST_WAIT_YIELD 2          /* 回るたびに DOS _CHANGE_PR で譲る */

/* シェル用モードで切断後に流す列 (操作 7) */
#define TST_FEED_SHELL 0          /* COMMAND.X を終わらせる列 */
#define TST_FEED_VIM   1          /* vim を終わらせる列 (vim を動かしている間だけ使う) */

/*
 * シェル用モード (操作 5)。COMMAND.X の端末にするための入力の動き。待ち方より優先する。
 *   - 時間切れなしで、_CHANGE_PR で譲りながらデータか切断を待つ
 *   - LF は CR に変えて返す。CR の直後の LF と NUL は捨てる
 *   - 切断したら 0x1A の代わりに、操作 7 で選んだ列を繰り返し返す
 *       TST_FEED_SHELL  CR だけの行と "exit" + CR
 *       TST_FEED_VIM    ESC ESC ":qa!" CR "n" を 4 回、CR だけの行と "exit" + CR を 1 回。
 *                       16 回ごとに 0x03 を 1 つ挟み、その後 1 秒は「入力なし」と答える
 *
 * telnet モード (操作 6)。telnet クライアントを相手にするための動き。シェル用モードとは別に入り切りする。
 *   - 入力: IAC の列を取り除く (IAC IAC は 0xFF、IAC IP は 0x03 にして渡す)。
 *     DO / WILL には WONT / DONT を返す (ECHO と SGA の一部、WILL NAWS は起動役の申し出への返事なので
 *     黙って捨てる)。
 *     IAC SB NAWS 幅 高さ IAC SE (端末の大きさ) は tn_cols / tn_rows に控える。ほかの SB は捨てる。
 *     控えるのは入力側のコマンドが呼ばれて IAC を処理したとき (届いただけでは入らない)。
 *     DEL (0x7F) は BS (0x08) に変える
 *   - 出力: 0xFF を IAC IAC にする
 *
 * 出力はモードに関係なくためてから送る (一杯・LF・入力側のコマンドと IOCTRL の入口で送る)。
 * 切断を見た後の出力は送らずに捨てる。
 */

struct tstioctl
{
  long op;                              /* TST_OP_* */
  long arg;                             /* 操作ごとの引数 (使わない操作では 0) */
};

/* trapno の値 (0〜7 以外) */
#define TST_TRAP_NOTFOUND (-1)    /* 探したが見つからない */
#define TST_TRAP_UNKNOWN  (-2)    /* まだ探していない */

struct tstdump
{
  unsigned long magic;                  /* TST_MAGIC */
  unsigned long calls;                  /* 総呼び出し回数 */
  unsigned long hist_pos;               /* 履歴の次の書き込み位置 (0〜63) */
  unsigned char hist[TST_RING];         /* コマンド番号の履歴 */
  unsigned long out_total;              /* 出力 (8 / 9) で受けた累計バイト数 */
  unsigned long out_pos;                /* 出力リングの次の書き込み位置 (0〜63) */
  unsigned char out_ring[TST_RING];     /* 直近の出力データ */
  long trapno;                          /* xip の trap 番号 (0〜7)。TST_TRAP_* */
  long version;                         /* バージョン取得の戻り値 (呼ぶ前は -1) */
  unsigned long ver_calls;              /* バージョン取得を呼んで戻ってきた回数 */
  long sock;                            /* 出力を流す xip のソケット番号 (未設定は -1) */
  unsigned long ws_calls;               /* write_s を呼んだ回数 */
  unsigned long ws_fails;               /* write_s の戻り値が長さと違った回数 */
  long ws_last;                         /* write_s の最後の戻り値 */
  long in_wait;                         /* 入力の待ち方 (TST_WAIT_*) */
  unsigned long in_total;               /* 入力 (4) でソケットから返した累計バイト数 */
  unsigned long rs_calls;               /* read_s を呼んだ回数 (先読みの分も含む) */
  unsigned long rs_fails;               /* read_s の戻り値が 1 でなかった回数 */
  long rs_last;                         /* read_s の最後の戻り値 */
  long sl_last;                         /* socklen の最後の戻り値 */
  unsigned long wait_loops;             /* 入力の待ちで回った回数 */
  unsigned long yields;                 /* _CHANGE_PR を呼んで戻ってきた回数 */
  unsigned long timeouts;               /* 入力の待ちが時間切れになった回数 */
  unsigned long discs;                  /* 切断 (socklen が負) を見た回数 */
  long in_shell;                        /* シェル用モード (1 = 入、0 = 切) */
  unsigned long in_drops;               /* シェル用モードで捨てた文字数 (CR の直後の LF / NUL) */
  unsigned long in_exits;               /* 切断後に流し込む列を最後まで渡した回数 ("exit" 1 回ごとに 1) */
  unsigned long ws_max;                 /* write_s 1 回で送ろうとした最大バイト数 (操作 3 で 0 に戻る) */
  unsigned long out_drops;              /* 切断後に送らずに捨てた出力のバイト数 */
  long in_telnet;                       /* telnet モード (1 = 入、0 = 切) */
  unsigned long tn_iacs;                /* telnet モードで受けた IAC の列の数 (IAC IAC も 1 と数える) */
  unsigned long tn_replies;             /* telnet モードで返した返事 (IAC WONT / DONT) の数 */
  unsigned long in_flushes;             /* 入力フラッシュ (コマンド 7) が呼ばれた回数 */
  unsigned long cc_drops;               /* 先読みで見せ続けても読まれないので捨てた 0x03 の数 */
  /* ここから下は後から足した欄 (マジックは 'TST5' のまま)。古いドライバから読むと 0 のまま残る */
  long tn_cols;                         /* telnet モード: NAWS で受けた端末の幅 (0 = まだ来ていない。
                                           操作 0 と 3 で 0 に戻る) */
  long tn_rows;                         /* telnet モード: NAWS で受けた端末の高さ (同上) */
  unsigned long tn_naws;                /* telnet モード: NAWS を受けて控えた回数 */
};

typedef char tstdump_size_check[sizeof (struct tstdump) == 268 ? 1 : -1];
typedef char tstioctl_size_check[sizeof (struct tstioctl) == 8 ? 1 : -1];

#endif
