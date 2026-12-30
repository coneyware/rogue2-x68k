/*
 * vt.h -- vt_curses.c のうち、本物の curses に無いもの
 *
 * getch() の返し方:
 *   ふだん (vt_text_mode (0)): 矢印は h j k l、ほかの列 (Home や F1 など) は捨てる。
 *     漢字とカナ、NUL は捨てる。ほかは届いたバイトのまま (CR LF は CR 1 つ)。
 *   文字入力中 (vt_text_mode (1)): 矢印も捨てる。漢字は 1 バイトずつそのまま返す。0x7f は 0x08 にする。
 *   本体のキーボードでも同じ。字にならないキー (SHIFT やファンクションキーなど) は捨てる。
 *     ESC は続きを待たずに返す。漢字は届かない。
 *   切断のあと (vt_dead () != 0): ESC と SPACE を交互に、待たずに返し続ける。
 *     ゲームのどの問いかけも、どちらかで抜けられる。
 *
 * 端末の大きさ:
 *   ゲームの画面 (LINES、COLS、mvinch などの範囲) は、端末がどれだけ広くても左上の 80x24 のまま。
 *   余りは下の vt_side と vt_log だけが使い、ゲームからは読めない。
 *     右の欄: 横 96 桁以上のとき。2〜24 行目、83 桁目から端末の右端まで (14〜72 桁)
 *     下の欄: 縦 26 行以上のとき。26 行目から端末の下端まで (最大 40 行)
 *   大きさは getch() で待つ間に 1 秒に 1 回調べ、変わっていれば全部描き直す。
 *   80x24 より小さい間は、広げるように頼む文だけを出し、キーは捨てる。
 *   本体の画面は 96x31 (ファンクションキー行を消していれば 32) のまま変わらない。右の欄は 14 桁になる。
 */
#ifndef VT_H
#define VT_H

/* 切断の理由 */
#define VT_HANGUP 1             /* 相手が切れた。もう何も送らない */
#define VT_IDLE   2             /* 30 分キーが来なかった。相手はまだいるかもしれない。本体で起きるのはこれだけ */

const char *vt_error (void);    /* initscr が NULL を返した理由 (改行なし) */
int vt_dead (void);             /* 0 か、上の理由。一度立ったら終わるまで戻らない */
void vt_text_mode (int on);
void vt_bell (void);
void vt_sleep (int cs);         /* 1/100 秒単位で待つ。先に refresh した分は送り切る。切断後は待たない。本体では裏に譲りながら待つ */
void vt_step (void);            /* 飛んでいる物の 1 歩。refresh した分を見せるために、本体は 20〜30、telnet は 80〜90、Linux は 30〜40 ミリ秒待つ */

#define VT_SIDE_LINES 23        /* 右の欄の行数 */
int vt_side_lines (void);       /* 右の欄の行数。出していなければ 0 で、入れてあった行も捨てる (古い中身を後で出さないため) */
int vt_side_cols (void);        /* 右の欄の桁数。出していなければ 0 */
void vt_side (int line, const char *s, int bold);       /* 右の欄の 1 行 (0〜) を決める。cp932。長ければ切る。出すのは次の refresh */
void vt_log (const char *s);    /* 下の欄に 1 行加える。欄が無くても控えておき、広げたときに出す */
void vt_on_resize (void (*fn) (void));  /* 大きさが変わって描き直す直前に呼ぶ関数。getch() の中から呼ぶ。NULL = 無し */

void vt_puts (const char *s);   /* 画面を使っていないとき (initscr の前、endwin の後) に 1 行ぶん出す。\n は CR LF にする。相手が切れていれば出さない */

#endif
