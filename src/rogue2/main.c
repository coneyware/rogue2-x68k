/*
 * main.c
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
#include <stdlib.h>
#include <string.h>

#include "rogue.h"
#include "main.h"
#include "init.h"
#include "level.h"
#include "message.h"
#include "monster.h"
#include "object.h"
#include "pack.h"
#include "play.h"
#include "random.h"
#include "trap.h"
#include "machdep.h"
#include "save.h"
#include "vt.h"

extern short party_room, cur_level;
#if !defined( ORIGINAL )
extern char *nick_name;
char mesg[507][80];		/* for separation */
#endif /* not ORIGINAL */


int
main(int argc, char *argv[])
{
#if !defined( ORIGINAL )
    int first = 1;
    char buf[80*3];
    char seed[32];		/* telnet: */
#endif /* ORIGINAL */

    md_set_home(argc > 0 ? argv[0] : NULL);	/* telnet: */

    if (init(argc, argv)) {	/* restored game */
	goto PL;
    }

    for (;;) {
	clear_level();
	make_level();
	/* telnet: 段ごとに乱数を入れ直す (level.c) */
	begin_part(PART_OBJECTS);
	put_objects();
	begin_part(PART_STAIRS);
	put_stairs();
	begin_part(PART_TRAPS);
	add_traps();
	begin_part(PART_MONSTERS);
	put_mons();
	begin_part(PART_AMULET);
	if (!has_amulet() && (cur_level >= AMULET_LEVEL)) {
	    put_amulet();
	}
	begin_part(PART_PLAYER);
	put_player(party_room);
	begin_part(PART_PLAY);
	print_stats(STAT_ALL);
#if !defined( ORIGINAL )
	if (first) {
	    fmt_n(buf, sizeof(buf), mesg[10], nick_name);
	    /* telnet: シードも見せる。名前が長くて「続く」の印まで
	     * 1 行に入らないときは分ける */
	    fmt_n(seed, sizeof(seed), " (シード %d)", game_seed);
	    if (strlen(buf) + strlen(seed) + strlen(mesg[11])
		>= ROGUE_COLUMNS) {
		message(buf, 0);
		buf[0] = 0;
	    }
	    str_cat(buf, sizeof(buf), buf[0] ? seed : seed + 1);
	    message(buf, 0);
	}
    PL:
	first = 0;
#else /* ORIGINAL */
    PL:
#endif /* ORIGINAL */
	play_level();
	free_stuff(&level_objects);
	free_stuff(&level_monsters);
    }
}

int
read_mesg(char *argv_msgfile)
{
    enum { buf_size = 512 };	/* telnet: いちばん長い行は 100 バイト */
    FILE *mesg_file;
    char buf[buf_size];
    int i, n, s, e;

    if ((mesg_file = fopen(argv_msgfile, "r")) == NULL) {
	vt_puts("メッセージファイルを開けません: ");
	vt_puts(argv_msgfile);
	vt_puts("\n");
	return 1;
    }

    while (fgets(buf, buf_size, mesg_file) != NULL) {
	if ((n = atoi(buf)) > 0 && n < 500) {
	    for (i = 0; buf[i] && buf[i] != '\"'; ++i) continue;
	    if (buf[i]) {
		s = i + 1;
	    } else {
	    FMTERR:
		fclose(mesg_file);	/* telnet: */
		vt_puts("メッセージファイルの形が違います: ");
		vt_puts(argv_msgfile);
		vt_puts("\n");
		return 1;
	    }
	    for (i = s; buf[i] && buf[i] != '\"'; ++i)
		continue;
	    if (buf[i]) {
		e = i - 1;
	    } else {
		goto FMTERR;
	    }

	    /* telnet: 79 バイトで切るときに漢字を割らない */
	    buf[e + 1] = '\0';
	    str_copy(mesg[n], sizeof(mesg[n]), &buf[s]);
	}
    }
    fclose(mesg_file);		/* telnet: */
    return 0;
}

void
usage(void)
{
    vt_puts("使い方: rogue2 [-s] [-seed 数字] [-p 名前] [メッセージファイル]\n"
	    "  -s          スコアを見る\n"
	    "  -seed 数字  地図のシード (0〜2147483647)。同じ数なら同じ地図になる\n"
	    "  -p 名前     遊ぶ人の名前 (英数字 8 文字まで)。続きも名前ごとに残る\n");
    md_exit(1);	/* telnet: */
}
//あ
