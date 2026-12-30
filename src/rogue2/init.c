/*
 * init.c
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
#include <curses.h>
#include <unistd.h>

#include "rogue.h"
#include "init.h"
#include "display.h"
#include "invent.h"
#include "level.h"
#include "machdep.h"
#include "main.h"
#include "message.h"
#include "object.h"
#include "pack.h"
#include "random.h"
#include "ring.h"
#include "save.h"
#include "score.h"
#include "vt.h"

char login_name[30];
static char player_name[9];	/* telnet: -p の名前。無ければ空 */
static int want_seed = -1;	/* telnet: -seed の数。無ければ -1 */
char *nick_name = "";
boolean score_only = 0, init_curses = 0;
boolean save_is_interactive = 1;
boolean show_skull = 1;
boolean ask_quit = 1;
#if !defined( ORIGINAL )
boolean pass_go = 1;
#endif /* Not ORIGINAL */
boolean use_color = 1;

extern char *fruit;
extern short party_room, party_counter;
extern boolean jump;

/* telnet: UTF-8 の文字数を数える utf8len, u8mb, utf8strlen は外した。strlen を使う */

static void set_player(void);

int
init(int argc, char *argv[])
{
    char *pn;
    int seed;
    WINDOW *main_window;
    char *rest_file = NULL;

    do_args(argc, argv);
    do_opts();

    pn = md_gln();
    /* telnet: 長い名前は断らずに切る。スコアの区切りに使う ':' は避ける */
    str_copy(login_name, sizeof(login_name), pn);
    for (pn = login_name; *pn; pn++) {
	if (*pn == ':') {
	    *pn = ';';
	}
    }
    /* telnet: -p の名前は ROGUEOPTS の name より優先する */
    if (player_name[0]) {
	set_player();
    }
    if (!nick_name[0]) {
	nick_name = login_name;
    }

    /* telnet: 続きがあるかを、画面を使う前に調べる。
     * 読めないセーブがあれば、理由を出して終わる (上書きしない) */
    if (!score_only) {
	rest_file = find_save(want_seed);
    }

    /* init curses */
    main_window = initscr();
    if (main_window == NULL) {
	/* telnet: ここで 1 を返すと「復元した」扱いになって遊び始めてしまう */
	vt_puts(vt_error());
	vt_puts("\n");
	md_exit(1);
    }
    init_color_attr();

    if ((LINES < ROGUE_LINES) || (COLS < ROGUE_COLUMNS)) {
	clean_up(mesg[14]);
    }

    start_window();
    init_curses = 1;

    if (score_only) {
	message("", 0);		/* by Yasha */
	put_scores((object *) 0, 0);
    }
    seed = md_gseed();
    (void) srrandom(seed);
    game_seed = (want_seed >= 0) ? want_seed : (seed & 0x7fffffff);
    if (rest_file) {
	restore(rest_file);	/* game_seed はセーブの中の値になる */
	if (player_name[0]) {
	    set_player();	/* 名前もセーブの中の値になっている */
	}
	return (1);
    }
    begin_part(PART_START);	/* telnet: */
    mix_colors();
    get_wand_and_ring_materials();
    make_scroll_titles();

    level_objects.next_object = 0;
    level_monsters.next_monster = 0;
    player_init();
    party_counter = party_level(1);	/* telnet: シードから決める */
    ring_stats(0);
    return 0;
}

void
player_init(void)
{
    object *obj;

    rogue.pack.next_object = 0;

    obj = alloc_object();
    get_food(obj, 1);
    (void) add_to_pack(obj, &rogue.pack, 1);

    obj = alloc_object();	/* initial armor */
    obj->what_is = ARMOR;
    obj->which_kind = RINGMAIL;
    obj->class = RINGMAIL + 2;
    obj->is_protected = 0;
    obj->d_enchant = 1;
    (void) add_to_pack(obj, &rogue.pack, 1);
    do_wear(obj);

    obj = alloc_object();	/* initial weapons */
    obj->what_is = WEAPON;
    obj->which_kind = MACE;
    obj->damage = "2d3";
    obj->hit_enchant = obj->d_enchant = 1;
    obj->identified = 1;
    (void) add_to_pack(obj, &rogue.pack, 1);
    do_wield(obj);

    obj = alloc_object();
    obj->what_is = WEAPON;
    obj->which_kind = BOW;
    obj->damage = "1d2";
    obj->hit_enchant = 1;
    obj->d_enchant = 0;
    obj->identified = 1;
    (void) add_to_pack(obj, &rogue.pack, 1);

    obj = alloc_object();
    obj->what_is = WEAPON;
    obj->which_kind = ARROW;
    obj->quantity = get_rand(25, 35);
    obj->damage = "1d2";
    obj->hit_enchant = 0;
    obj->d_enchant = 0;
    obj->identified = 1;
    (void) add_to_pack(obj, &rogue.pack, 1);
}

void
clean_up(char *estr)
{
    if (save_is_interactive) {
	if (init_curses) {
	    move(ROGUE_LINES - 1, 0);
#if !defined( ORIGINAL )
	    clrtoeol();
#endif /* Not ORIGINAL */
	    refresh();
	    stop_window();
	}
	endwin();
	/* telnet: 切断されていれば vt_puts は何も出さない */
	vt_puts("\n");
	vt_puts(estr);
	vt_puts("\n");
    }
    md_exit(0);
}

void
start_window(void)
{
    raw();
    crmode();
    noecho();
#if !defined( BAD_NONL )
    nonl();
#endif /* Not BAD_NONL */
}

void
stop_window(void)
{
    endwin();
}

void
byebye(void)
{
    if (ask_quit) {
	quit(1);
    } else {
	erase_saves();		/* telnet: やめたら続きは無い */
	clean_up(mesg[12]);	/* byebye_string */
    }
}

/* telnet: onintr と error_save は signal と一緒に外した */

/* telnet: -seed の数。10 進の 0〜0x7fffffff でなければ -1 */
static int
parse_seed(const char *s)
{
    int v = 0;

    if (!*s) {
	return -1;
    }
    for (; *s; s++) {
	if (*s < '0' || *s > '9' || v > (0x7fffffff - (*s - '0')) / 10) {
	    return -1;
	}
	v = v * 10 + (*s - '0');
    }
    return v;
}

/* telnet: -p の名前を player_name に入れる。セーブのファイル名になるので、
 * Human68k の装置名 (AUX.SAV も装置として開くことがある) と、
 * 配っているファイルと紛れる名前は断る。だめなら 0 */
static int
parse_player(const char *s)
{
    static const char *const bad[] = {
	"CON", "NUL", "AUX", "PRN", "LPT", "COM", "CLOCK", "PCM", "OPM",
	"MIDI", "ROGUE", "README", NULL
    };
    char up[sizeof(player_name)];
    int i, n = strlen(s);

    if (n < 1 || n >= sizeof(player_name)) {
	return 0;
    }
    for (i = 0; i <= n; i++) {
	up[i] = (s[i] >= 'a' && s[i] <= 'z') ? s[i] - 'a' + 'A' : s[i];
	if (i < n && !(up[i] >= 'A' && up[i] <= 'Z')
	    && !(up[i] >= '0' && up[i] <= '9')) {
	    return 0;
	}
    }
    strcpy(player_name, s);
    save_name(up);
    /* LPT1、AUX2、ROGUE2 などの、後ろに数字の付いたものも断る */
    while (n > 0 && up[n - 1] >= '0' && up[n - 1] <= '9') {
	up[--n] = 0;
    }
    for (i = 0; bad[i]; i++) {
	if (!strcmp(up, bad[i])) {
	    return 0;
	}
    }
    return 1;
}

/* telnet: スコアの名前 (login_name) と画面の名前 (nick_name) を -p に合わせる */
static void
set_player(void)
{
    str_copy(login_name, sizeof(login_name), player_name);
    nick_name = login_name;
}

void
do_args(int argc, char *argv[])
{
    /* telnet: getopt は fprintf を引き込むので使わない。
     * メッセージファイルは省ける。続きからは自動なので -r は黙って受け取るだけ */
    char path[MD_PATH_LEN], *mesg_file = NULL;
    int i;

    for (i = 1; i < argc; i++) {
	if (!strcmp(argv[i], "-s")) {
	    score_only = 1;
	} else if (!strcmp(argv[i], "-r")) {
	    continue;
	} else if (!strcmp(argv[i], "-seed")) {
	    if (++i >= argc || (want_seed = parse_seed(argv[i])) < 0) {
		vt_puts("-seed には 0〜2147483647 の数を付けてください。\n");
		usage();
	    }
	} else if (!strcmp(argv[i], "-p")) {
	    if (++i >= argc || !parse_player(argv[i])) {
		vt_puts("-p の名前が無いか、使えない名前です。\n");
		usage();
	    }
	} else if (argv[i][0] == '-' || mesg_file != NULL) {
	    usage();
	} else {
	    mesg_file = argv[i];
	}
    }
    if (mesg_file == NULL) {
	mesg_file = md_path(path, "mesg_J");
    }
    if (read_mesg(mesg_file)) {
	md_exit(1);
    }
}

opt envopt[] = {
    {"askquit", &ask_quit, NULL, 0, 0} ,
    {"jump", &jump, NULL, 0, 0} ,
#if !defined( ORIGINAL )
    {"passgo", &pass_go, NULL, 0, 0} ,
    {"tombstone", &show_skull, NULL, 0, 0} ,
#else /* Not ORIGINAL */
    {"skull", &show_skull, NULL, 0, 0} ,
#endif /* ORIGINAL */
#if defined( COLOR )
    {"color", &use_color, NULL, 0, 0} ,
#endif /* COLOR */
#if defined( JAPAN )
    {"fruit", NULL, &fruit, 0, 0} ,
#else /* not JAPAN */
    {"fruit", NULL, &fruit, 1, 0} ,
#endif /* not JAPAN */
    /* telnet: file と directory は外した (場所と名前は決まっている) */
    {"name", NULL, &nick_name, 0, 1} ,
#if defined( COLOR )
    {"map", NULL, &color_str, 0, 0} ,
#endif /* COLOR */
    {NULL, NULL, NULL, 0, 0}
};

#if defined( JAPAN )
char *optdesc[] = {
    "終了するかどうか確認をとる",
    "移動中の表示を行わない",
#if !defined( ORIGINAL )
    "通路の角で止まらずに進む",
    "ゲーム終了時に墓標を表示する",
#else /* Not ORIGINAL */
    "ゲーム終了時に骸骨を表示する",
#endif /* ORIGINAL */
#if defined( COLOR )
    "キャラクターをカラーで表示する",
#endif /* COLOR */
    mesg[16],
    "ニックネーム",
#if defined( COLOR )
    "キャラクターの表示色マッピング",
#endif /* COLOR */
    NULL
};
#else /* not JAPAN */
char *optdesc[] = {
    "Ask whether quit or not on quit signal",
    "Show position only at end of run",
#if !defined( ORIGINAL )
    "Follow turnings in passageways",
    "Print out tombstone and score when killed",
#else /* Not ORIGINAL */
    "Print out skull and score when killed",
#endif /* ORIGINAL */
#if defined( COLOR )
    "Show characters in map with color",
#endif /* COLOR */
    mesg[16],
    "Your nickname",
#if defined( COLOR )
    "Color mapping for characters",
#endif /* COLOR */
    NULL
};
#endif /*JAPAN*/

/*
 * do_opts
 * 対象となる環境変数を取得し解析にまわす
 */
void
do_opts(void)
{
    char *ep, *p;
    char envname[10];
    char envbuf[BUFSIZ];

    strcpy(envname, "ROGUEOPT?");
    envbuf[0] = 0;
    for (p = "S123456789"; *p; p++) {
	envname[8] = *p;
	if ((ep = getenv(envname))) {
	    /* telnet: 長すぎる分は切る */
	    str_cat(envbuf, sizeof(envbuf), ",");
	    str_cat(envbuf, sizeof(envbuf), ep);
	}
    }
    set_opts(envbuf);
}

/*
 * set_opts
 * 対象となる環境変数の字句解析・値の格納を行う
 */
void
set_opts(char *env)
{
    short not;
    char *ep, *p;
    opt *op;
    char optname[20];

    if (*env == 0) {
	return;
    }
    ep = env;
    for (;;) {
	while (*ep == ' ' || *ep == ',') {
	    ep++;
	}

	if (*ep == 0) {
	    break;
	}

	not = 0;
	if (!strncmp("no", ep, 2) || !strncmp("NO", ep, 2)) {
	    not = 1;
	    ep += 2;
	}
	p = optname;
	while (*ep && *ep != ',' && *ep != '=' && *ep != ':') {
	    /* telnet: optname に入らない分は捨てる */
	    if (p < optname + sizeof(optname) - 1) {
		*p++ = (*ep >= 'A' && *ep <= 'Z') ? *ep - 'A' + 'a' : *ep;
	    }
	    ep++;
	}
	*p = 0;
	if (optname[0] == 0) {	/* telnet: 空だと全部の項目に一致してしまう */
	    while (*ep && *ep != ',') {
		ep++;
	    }
	    continue;
	}
	for (op = envopt; op->name; op++) {
	    if (strncmp(op->name, optname, strlen(optname))) {
		continue;
	    }
	    if (op->bp) {
		*(op->bp) = !not;
	    }
	    if (op->cp && (*ep == '=' || *ep == ':')) {
		env_get_value(op->cp, ep + 1, op->ab, op->nc);
	    }
	}

	while (*ep && *ep != ',') {
	    ep++;
	}
    }
}

/*
 * env_get_value
 * 取得した環境変数の値を変数に格納する
 */
void
env_get_value(char **s, char *e, boolean add_blank, boolean no_colon)
{
    int i = 0;
    char *t, *p;

    t = e;

    while ((*e) && (*e != ',')) {
#if defined( EUC )
	/* EUC のマルチバイト文字は読み飛ばす */
	if (*e & 0x80) {
	    if ((*e >= '\xA1' && *e <= '\xFE')
		&& (*(e + 1) >= '\xA1' && *(e + 1) <= '\xFE')) {
		/* 漢字 */
		e += 2;
		i += 2;
	    } else if ((*e == '\x8E')
		       && ((*(e + 1) >= '\xA0') && (*(e + 1) <= '\xDF'))) {
		/* 半角カナ */
		e += 2;
		i += 2;
	    } else if ((*e == '\x8F')
		       && ((*(e + 1) >= '\xA1') && (*(e + 1) <= '\xFE'))
		       && ((*(e + 2) >= '\xA1') && (*(e + 2) <= '\xFE'))) {
		/* 補助漢字 */
		e += 3;
		i += 3;
	    } else {
		/* その他の領域 */
		e += 1;
		i += 1;
	    }
	    continue;
	}
#else /* not EUC */
	/* Shift JIS のマルチバイト文字は読み飛ばす */
	if (md_iskanji(*e) && e[1]) {	/* telnet: */
	    if (i + 2 >= 30) {
		break;
	    }
	    e += 2;
	    i += 2;
	    continue;
	}
#endif /* not EUC */
	if (*e == ':' && no_colon) {
	    *e = ';';		/* ':' reserved for score file purposes */
	}
	e++;
	if (++i >= 29) {	/* telnet: 名前は 30 バイトの配列に写すことがある */
	    break;
	}
    }

    /* 値入力 */
    /* telnet: ゲームの途中 (設定を変えたとき) なら、前の値のまま、
     * play_level() の先頭で保存して終わる */
    if (!(p = md_malloc(i + (add_blank ? 2 : 1)))) {
	if (init_curses) {
	    low_memory = 1;
	    return;
	}
	clean_up(mesg[17]);
    }
    *s = p;
    (void) strncpy(*s, t, i);
    if (add_blank) {
	(*s)[i++] = ' ';
    }
    (*s)[i] = '\0';
}
//あ
