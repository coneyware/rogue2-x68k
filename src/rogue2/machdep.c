/*
 * machdep.c
 *
 * This source herein may be modified and/or distributed by anybody who
 * so desires, with the following restrictions:
 *    1.)  No portion of this notice shall be removed.
 *    2.)  Credit shall not be taken for the creation of this source.
 *    3.)  This code is not to be traded, sold, or used for personal
 *         gain or profit.
 *
 */

/* telnet: X68000 (Human68k) 用に書き直した。DOS を直接呼ぶのは、ここと con_x68k.c と tty_io.c だけ。
 * signal は使わない (^C による中断、切断時の error_save は無い。切断は vt_dead() で見る)。
 * セーブの改ざん検査に使っていた md_get_file_id, md_link_count, md_gfmt は、
 * セーブの形式を変えて要らなくなったので外した。 */

#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "rogue.h"
#include "machdep.h"
#include "init.h"
#include "vt.h"

/* telnet: ゲームのファイル (mesg_J, ROGUE2.SAV など) を置く場所。
 * 実行ファイルと同じ所にする。どのディレクトリーから起動しても同じセーブが見え、
 * シェルのカレントディレクトリーを変えずに済む。 */
static char home_dir[128];

/* 漢字の 1 バイト目か */
int
md_iskanji(int c)
{
    c &= 0xff;
    return (c >= 0x81 && c <= 0x9f) || (c >= 0xe0 && c <= 0xfc);
}

/* md_set_home:
 * argv[0] からディレクトリーの部分 (最後の区切りまで) を取り出す。
 * elf2x68k の argv[0] は、PSP の実行ファイルのパスと名前をつないだもの
 * (A:\DIR\rogue2.x)。区切りが無ければ空のままで、カレントを使う。
 */
void
md_set_home(const char *argv0)
{
    int i, n = 0;

    if (argv0 == NULL) {
	return;
    }
    for (i = 0; argv0[i]; i++) {
	if (md_iskanji(argv0[i]) && argv0[i + 1]) {
	    i++;		/* 2 バイト目の 0x5c は区切りではない */
	} else if (argv0[i] == '/' || argv0[i] == '\\' || argv0[i] == ':') {
	    n = i + 1;
	}
    }
    if (n < (int) sizeof(home_dir)) {
	memcpy(home_dir, argv0, n);
	home_dir[n] = '\0';
    }
}

/* md_path: ゲームのファイルのフルパスを buf (MD_PATH_LEN) に作る */
char *
md_path(char *buf, const char *name)
{
    int n = strlen(home_dir);

    memcpy(buf, home_dir, n);
    strncpy(buf + n, name, MD_PATH_LEN - 1 - n);
    buf[MD_PATH_LEN - 1] = '\0';
    return buf;
}

/* md_gct(): (Get Current Time)
 *
 * This function returns the current year, month(1-12), day(1-31), hour(0-23),
 * minute(0-59), and second(0-59).  This is used for identifying the time
 * at which a game is saved.
 */

void
md_gct(struct rogue_time *rt_buf)
{
#if defined( __human68k__ )
    /* telnet: localtime() は時差の解釈で sscanf を引き込むので、DOS に聞く */
    extern int _dos_getdate(void);
    extern int _dos_gettim2(void);
    int d = _dos_getdate(), t = _dos_gettim2();

    rt_buf->year = ((d >> 9) & 0x7f) + 80;
    rt_buf->month = (d >> 5) & 0x0f;
    rt_buf->day = d & 0x1f;
    rt_buf->hour = (t >> 16) & 0x1f;
    rt_buf->minute = (t >> 8) & 0x3f;
    rt_buf->second = t & 0x3f;
#else
    struct tm *t;
    time_t seconds;

    time(&seconds);
    t = localtime(&seconds);

    rt_buf->year = t->tm_year;
    rt_buf->month = t->tm_mon + 1;
    rt_buf->day = t->tm_mday;
    rt_buf->hour = t->tm_hour;
    rt_buf->minute = t->tm_min;
    rt_buf->second = t->tm_sec;
#endif
}

/* md_df: (Delete File)
 *
 * This function deletes the specified file, and returns true (1) if the
 * operation was successful.
 */

boolean
md_df(char *fname)
{
    if (unlink(fname)) {
	return 0;
    }
    return 1;
}

/* md_gln: (Get login name)
 *
 * This routine returns the login name of the user.  This string is
 * used mainly for identifying users in score files.
 *
 * A dummy string may be returned if you are unable to implement this
 * function, but then the score file would only have one name in it.
 */

char *
md_gln(void)
{
    char *name;

    /* 環境変数 FIGHTER が設定されているなら最優先で取得する */
    name = getenv("FIGHTER");
    if (name != NULL && *name) {
        return name;
    }

    /* telnet: getlogin は無い。環境変数 USER を取得する */
    name = getenv("USER");
    if (name != NULL && *name) {
        return name;
    }

    /* 上記全てが取得できないならば A FIGHTER とする */
    return "A FIGHTER";
}

/* md_malloc()
 *
 * This routine allocates, and returns a pointer to, the specified number
 * of bytes.  This routines absolutely MUST be implemented for your
 * particular system or the program will not run at all.  Return zero
 * when no more memory can be allocated.
 */

char *
md_malloc(int n)
{
    return malloc(n);
}

/* md_gseed() (Get Seed)
 *
 * This function returns a seed for the random number generator (RNG).  This
 * seed causes the RNG to begin generating numbers at some point in it's
 * sequence.  Without a random seed, the RNG will generate the same set
 * of numbers, and every game will start out exactly the same way.
 */

int
md_gseed(void)
{
    return (int)time(NULL);
}

/* md_exit():
 *
 * This function causes the program to discontinue execution and exit.
 * This function must be implemented or the program will continue to
 * hang when it should quit.
 */

void
md_exit(int status)
{
#if defined( __human68k__ )
    /* telnet: exit() は使わない。stdio を使った後の exit() は標準入出力 (0〜2) も _CLOSE するので、
     * telnet のシェルが本体のキーボードと画面を向いてしまい、接続を切っても rexteld に戻らない
     * (実機で確認)。ファイルは使うたびに fclose しているので、書き残しは無い */
    _exit(status);
#else
    exit(status);
#endif
}
//あ
