/*
 * message.c
 *
 * This source herein may be modified and/or distributed by anybody who
 * so desires, with the following restrictions:
 *    1.)  No portion of this notice shall be removed.
 *    2.)  Credit shall not be taken for the creation of this source.
 *    3.)  This code is not to be traded, sold, or used for personal
 *         gain or profit.
 *
 */

#include <stdio.h>
#include <string.h>
#include <curses.h>

#include "rogue.h"
#include "message.h"
#include "margin.h"
#include "display.h"
#include "init.h"
#include "machdep.h"
#include "move.h"
#include "object.h"
#include "pack.h"
#include "vt.h"

char msg_line[ROGUE_COLUMNS] = "";
short msg_col = 0;
boolean msg_cleared = 1;
char hunger_str[8] = "";

extern boolean interrupted, save_is_interactive;
extern short add_strength;
extern short cur_level;

void
message(char *msg, boolean intrpt)
{
    if (!save_is_interactive) {
	return;
    }
    if (intrpt) {
	interrupted = 1;
    }

    if (!msg_cleared) {
	/* telnet: 前のメッセージが長いと「続き」の印が画面の外になる */
	int col = ROGUE_COLUMNS - 1 - (int) strlen(mesg[11]);

	mvaddstr_rogue(MIN_ROW - 1, (msg_col < col) ? msg_col : col, mesg[11]);
	refresh();
	wait_for_ack();
	check_message();
    }
    str_copy(msg_line, sizeof(msg_line), msg);	/* telnet: 1 行に収める */
    mvaddstr_rogue(MIN_ROW - 1, 0, msg_line);
    addch_rogue(' ');
    refresh();
    msg_cleared = 0;
    msg_col = strlen(msg_line);
    margin_prompt(0);		/* telnet: 消えるときに控える */
}

/* telnet: 直後にキーで答えを待つ問いかけ。message() と同じに出すが、
 * 過去のメッセージには入れない */
void
message_prompt(char *msg, boolean intrpt)
{
    message(msg, intrpt);
    margin_prompt(1);
}

void
remessage(void)
{
    if (msg_line[0]) {
	message_prompt(msg_line, 0);	/* telnet: 二重に控えない */
    }
}

void
check_message(void)
{
    if (msg_cleared) {
	return;
    }
    move(MIN_ROW - 1, 0);
    clrtoeol();
    margin_message(msg_line);	/* telnet: 余白に残す */
    refresh();
    msg_cleared = 1;
}

int
get_direction(void)
{
    int dir;

    message_prompt(mesg[55], 0);	/* telnet: 問いかけ */
    while (!is_direction(dir = rgetchar())) {
	sound_bell();
    }
    check_message();
    return dir;
}

int
get_input_line(char *prompt, char *insert, char *buf, char *if_cancelled,
	       boolean add_blank, boolean do_echo)
{
    int n;

    n = do_input_line(1, 0, 0, prompt, insert,
		      buf, if_cancelled, add_blank, do_echo, 0);
    return ((n < 0) ? 0 : n);
}

int
input_line(int row, int col, char *insert, char *buf, int ch)
{
    return do_input_line(0, row, col, "", insert, buf, "", 0, 1, ch);
}

int
do_input_line(boolean is_msg, int row, int col, char *prompt, char *insert,
	      char *buf, char *if_cancelled, boolean add_blank,
	      boolean do_echo, int first_ch)
{
    short ch;
    short i = 0, n = 0;
#if defined( JAPAN )
    short k;
    char kanji[MAX_TITLE_LENGTH];
#endif /* JAPAN */

    if (is_msg) {
	message_prompt(prompt, 0);	/* telnet: 問いかけ */
	n = strlen(prompt) + 1;
    } else {
	mvaddstr_rogue(row, col, prompt);
    }
    vt_text_mode(1);		/* telnet: 抜ける所は 1 か所。下で必ず 0 に戻す */

    if (insert[0]) {
	/* telnet: 入力できる長さまでに切る (buf と kanji は 30 バイト) */
	str_copy(buf, MAX_TITLE_LENGTH - 1, insert);
	insert = buf;
	mvaddstr_rogue(row, col + n, insert);
	i = strlen(insert);
#if defined( JAPAN )
	k = 0;
	while (k < i) {
	    ch = insert[k];
#if defined( EUC )
	    if (ch & 0x80) {	/* for EUC code by Yasha */
		kanji[k] = kanji[k + 1] = 1;
		k += 2;
	    } else {
		kanji[k] = 0;
		k++;
	    }
#else /* not EUC */
	    if (md_iskanji(ch) && insert[k + 1]) {
		kanji[k] = kanji[k + 1] = 1;
		k += 2;
	    } else {
		kanji[k] = 0;
		k++;
	    }
#endif /* not EUC */
	}
#endif /* JAPAN */
	move(row, col + n + i);
	refresh();
    }
#if defined( JAPAN )
    for (;;) {
	if (first_ch) {
	    ch = first_ch;
	    first_ch = 0;
	} else {
	    ch = rgetchar();
	}
	if (ch == '\r' || ch == '\n' || ch == CANCEL) {
	    break;
	}
	if ((ch == '\b') && (i > 0)) {
	    i -= kanji[i - 1] ? 2 : 1;
	    if (do_echo) {
		mvaddstr_rogue(row, col + n + i, "  ");
		move(row, col + n + i);
	    }
	} else if (
#if defined( EUC )
	    (ch >= ' ' && !(ch & 0x80)) && (i < MAX_TITLE_LENGTH - 2)
#else /* Shift JIS */
	    ((ch >= ' ' && ch <= '~') || (ch >= 0xa1 && ch <= 0xdf)) && (i < MAX_TITLE_LENGTH - 2)
#endif /* not EUC */
	    ) {
	    if ((ch != ' ') || (i > 0)) {
		buf[i] = ch;
		kanji[i] = 0;
		if (do_echo) {
		    addch(ch);
		}
		i++;
	    }
	} else if (
#if defined( EUC )
	    (ch & 0x80) && (i < MAX_TITLE_LENGTH - 3)
#else /* Shift JIS */
	    md_iskanji(ch) && (i < MAX_TITLE_LENGTH - 3)
#endif /* not EUC */
	    ) {
	    /* telnet: 2 バイト目になれないもの (改行、ESC、切断後の空白など) が
	     * 来たら、1 バイト目を捨てて、それを普通の 1 文字として扱う */
	    first_ch = rgetchar();
	    if (first_ch < 0x40 || first_ch == 0x7f || first_ch > 0xfc) {
		continue;
	    }
	    buf[i] = ch;
	    buf[i + 1] = first_ch;
	    first_ch = 0;
	    kanji[i] = kanji[i + 1] = 1;
	    if (do_echo) {
		addch_rogue(buf[i]);
		addch_rogue(buf[i + 1]);
	    }
	    i += 2;
	}
	else if (md_iskanji(ch)) {
	    /* telnet: 入りきらない漢字の 2 バイト目が、英字として残らないようにする */
	    first_ch = rgetchar();
	    if (first_ch >= 0x40 && first_ch != 0x7f) {
		first_ch = 0;
	    }
	}
	refresh();
    }
    vt_text_mode(0);		/* telnet: */
    if (is_msg) {
	check_message();
    }
    while ((i > 0) && (buf[i - 1] == ' ') && (kanji[i - 1] == 0)) {
	i--;
    }
    if (add_blank) {
	buf[i++] = ' ';
    }
#else /* not JAPAN */
	while (((ch = rgetchar()) != '\r') && (ch != '\n') && (ch != CANCEL)) {
	if ((ch >= ' ') && (ch <= '~') && (i < MAX_TITLE_LENGTH - 2)) {
	    if ((ch != ' ') || (i > 0)) {
		buf[i++] = ch;
		if (do_echo) {
		    addch_rogue(ch);
		}
	    }
	}
	if ((ch == '\b') && (i > 0)) {
	    i--;
	    if (do_echo) {
		mvaddch_rogue(row, col + n + i, ' ');
		move(row, col + n + i);
	    }
	}
	refresh();
    }
    if (is_msg) {
	check_message();
    }
    if (add_blank) {
	buf[i++] = ' ';
    } else {
	while ((i > 0) && (buf[i - 1] == ' ')) {
	    i--;
	}
    }
#endif /* not JAPAN */
	buf[i] = 0;

    if ((ch == CANCEL) || (i == 0) || ((i == 1) && add_blank)) {
	if (is_msg && if_cancelled) {
	    message(if_cancelled, 0);
	}
	return ((ch == CANCEL) ? -1 : 0);
    }
    return i;
}

int
rgetchar(void)
{
    int ch;

    for (;;) {
	ch = getch();

	switch (ch) {
	case '\022':
	    wrefresh(curscr);
	    break;
	    /* telnet: ^D (画面を rogue.screen に書き出す) は外した */
	default:
	    return ch;
	}
    }
}

/*
Level: 99 Gold: 999999 Hp: 999(999) Str: 99(99) Arm: 99 Exp: 21/10000000 Hungry
階: 99 金塊: 999999 体力: 999(999) 強さ: 99(99) 守備: 99 経験: 21/10000000 空腹
0    5    1    5    2    5    3    5    4    5    5    5    6    5    7    5
*/

void
print_stats(int stat_mask)
{
    char buf[16];
    boolean label;
    int row = ROGUE_LINES - 1;

    label = (stat_mask & STAT_LABEL) ? 1 : 0;

    if (stat_mask & STAT_LEVEL) {
	if (label) {
	    mvaddstr_rogue(row, 0, mesg[56]);
	}
	/* max level taken care of in make_level() */
	fmt_n(buf, sizeof(buf), "%d", cur_level);
#if defined( JAPAN )
	mvaddstr_rogue(row, 4, buf);
#else /* not JAPAN */
	mvaddstr_rogue(row, 7, buf);
#endif /* not JAPAN */
	pad(buf, 2);
    }
    if (stat_mask & STAT_GOLD) {
	if (label) {
	    if (rogue.gold > MAX_GOLD) {
		rogue.gold = MAX_GOLD;
	    }
#if defined( JAPAN )
	    mvaddstr_rogue(row, 7, mesg[57]);
#else /* not JAPAN */
	    mvaddstr_rogue(row, 10, mesg[57]);
#endif /* not JAPAN */
	}
	fmt_n(buf, sizeof(buf), "%ld", rogue.gold);
#if defined( JAPAN )
	mvaddstr_rogue(row, 13, buf);
#else /* not JAPAN */
	mvaddstr_rogue(row, 16, buf);
#endif /* not JAPAN */
	pad(buf, 6);
    }
    if (stat_mask & STAT_HP) {
	if (label) {
#if defined( JAPAN )
	    mvaddstr_rogue(row, 20, mesg[58]);
#else /* not JAPAN */
	    mvaddstr_rogue(row, 23, mesg[58]);
#endif /* not JAPAN */
	    if (rogue.hp_max > MAX_HP) {
		rogue.hp_current -= (rogue.hp_max - MAX_HP);
		rogue.hp_max = MAX_HP;
	    }
	}
	fmt_n(buf, sizeof(buf), "%d(%d)", rogue.hp_current, rogue.hp_max);
#if defined( JAPAN )
	mvaddstr_rogue(row, 26, buf);
#else /* not JAPAN */
	mvaddstr_rogue(row, 27, buf);
#endif /* not JAPAN */
	pad(buf, 8);
    }
    if (stat_mask & STAT_STRENGTH) {
	if (label) {
#if defined( JAPAN )
	    mvaddstr_rogue(row, 35, mesg[59]);
#else /* not JAPAN */
	    mvaddstr_rogue(row, 36, mesg[59]);
#endif /* not JAPAN */
	}
	if (rogue.str_max > MAX_STRENGTH) {
	    rogue.str_current -= (rogue.str_max - MAX_STRENGTH);
	    rogue.str_max = MAX_STRENGTH;
	}
	fmt_n(buf, sizeof(buf), "%d(%d)", (rogue.str_current + add_strength),
		rogue.str_max);
	mvaddstr_rogue(row, 41, buf);
	pad(buf, 6);
    }
    if (stat_mask & STAT_ARMOR) {
	if (label) {
	    mvaddstr_rogue(row, 48, mesg[60]);
	}
	if (rogue.armor && (rogue.armor->d_enchant > MAX_ARMOR)) {
	    rogue.armor->d_enchant = MAX_ARMOR;
	}
	fmt_n(buf, sizeof(buf), "%d", get_armor_class(rogue.armor));
#if defined( JAPAN )
	mvaddstr_rogue(row, 54, buf);
#else /* not JAPAN */
	mvaddstr_rogue(row, 53, buf);
#endif /* not JAPAN */
	pad(buf, 2);
    }
    if (stat_mask & STAT_EXP) {
	if (label) {
#if defined( JAPAN )
	    mvaddstr_rogue(row, 57, mesg[61]);
#else /* not JAPAN */
	    mvaddstr_rogue(row, 56, mesg[61]);
#endif /* not JAPAN */
	}
	/*  Max exp taken care of in add_exp() */
	fmt_n(buf, sizeof(buf), "%d/%ld", rogue.exp, rogue.exp_points);
#if defined( JAPAN )
	mvaddstr_rogue(row, 63, buf);
#else /* not JAPAN */
	mvaddstr_rogue(row, 61, buf);
#endif /* not JAPAN */
	pad(buf, 11);
    }
    if (stat_mask & STAT_HUNGER) {
#if defined( JAPAN )
	mvaddstr_rogue(row, 75, hunger_str);
	clrtoeol();
#else /* not JAPAN */
	mvaddstr_rogue(row, 73, hunger_str);
	clrtoeol();
#endif /* not JAPAN */
    }
    refresh();
}

void
pad(char *s, short n)
{
    short i;

    for (i = strlen(s); i < n; i++) {
	addch_rogue(' ');
    }
}

void
sound_bell(void)
{
    vt_bell();			/* telnet: */
}

boolean
is_digit(short ch)
{
    return (boolean) ((ch >= '0') && (ch <= '9'));
}

int
r_index(char *str, int ch, boolean last)
{
    int i;

    if (last) {
	for (i = strlen(str) - 1; i >= 0; i--) {
	    if (str[i] == ch) {
		return i;
	    }
	}
    } else {
	for (i = 0; str[i]; i++) {
	    if (str[i] == ch) {
		return i;
	    }
	}
    }
    return -1;
}
//あ
