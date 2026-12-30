/*
 * save.c
 *
 * This source herein may be modified and/or distributed by anybody who
 * so desires, with the following restrictions:
 *    1.)  No portion of this notice shall be removed.
 *    2.)  Credit shall not be taken for the creation of this source.
 *    3.)  This code is not to be traded, sold, or used for personal
 *         gain or profit.
 *
 */

/* telnet: 保存と復元は作り直した。上流は構造体をそのまま書き、直接上書きし、
 * 復元すると消していた。ここでは
 *   - 項目ごとに大きさと範囲を決めて書き、読むときも同じ範囲で調べる
 *   - ROGUE2.TMP に書いて読み直し、正しければ ROGUE2.SAV にする
 *   - 復元したら ROGUE2.SAV を ROGUE2.BAK に変える (停電しても残る)
 *   - 死んだとき、勝ったとき、やめたときは全部消す
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <curses.h>

#include "rogue.h"
#include "save.h"
#include "display.h"
#include "init.h"
#include "level.h"
#include "machdep.h"
#include "message.h"
#include "monster.h"
#include "object.h"
#include "pack.h"
#include "ring.h"
#include "room.h"
#include "vt.h"

extern boolean detect_monster, being_held, see_invisible, wizard;
extern short cur_level, max_level, cur_room;
extern char hunger_str[];
extern char login_name[];
extern short party_room, party_counter;
extern short foods;
extern boolean is_wood[];
extern short bear_trap, halluc, blind, confused, levitate, haste_self;
extern short m_moves, extra_hp, less_hp;
extern short move_left_cou, heal_exp, heal_n, heal_c;
extern boolean heal_alt, reg_search;
extern boolean ask_quit, jump, pass_go, show_skull, use_color;
extern char *nick_name, *fruit, *color_str;
extern boolean msg_cleared;

boolean save_ready = 0;

/* 拡張子の前は base_name。-p で変わる */
#define SAVE_FILE ".SAV"
#define BACK_FILE ".BAK"
#define TEMP_FILE ".TMP"

static char base_name[9] = "ROGUE2";

/* 先頭: 目印 4、版 2、空き 2、本体の長さ 4、CRC32 4。
 * 版 1 は CRC が本体だけで、シードが無い。読めるが、書くのは今の版だけ。
 * 版 2 は CRC に版の 2 バイトも入る (版が化けて版 1 と読み違えないように)。
 * 本体の最初の 4 バイトがシード (check_file() が取り出す) */
#define SAVE_MAGIC   "RG2S"
#define SAVE_VERSION 2
#define HEAD_LEN     16
#define MAX_BODY     60000L
#define MAX_LIST     999	/* 1 つの列に入る怪物や物の数 */

/* 範囲を外れた値を書こうとした。試験では止めて知らせる */
#if !defined( SAVE_RANGE_ERROR )
#define SAVE_RANGE_ERROR(line) ((void) 0)
#endif

enum { IO_COUNT, IO_WRITE, IO_READ };

static int io_mode;
static int io_version;		/* 読んでいる、または書いている版 */
static FILE *io_fp;
static boolean io_bad;		/* 読めない、書けない、範囲外 */
static long io_len;		/* 書いた長さ、または読み残した長さ */
static unsigned long io_crc;

/* 攻撃力の文字列。書いたものと同じ文字列がここか mon_tab[] にある */
static char *damages[] = {
    "1d1", "1d2", "1d3", "1d4", "2d3", "3d4", "4d5"
};

static unsigned long
crc_add(unsigned long crc, const unsigned char *p, int n)
{
    static const unsigned long tab[16] = {
	0x00000000UL, 0x1db71064UL, 0x3b6e20c8UL, 0x26d930acUL,
	0x76dc4190UL, 0x6b6b51f4UL, 0x4db26158UL, 0x5005713cUL,
	0xedb88320UL, 0xf00f9344UL, 0xd6d6a3e8UL, 0xcb61b38cUL,
	0x9b64c2b0UL, 0x86d3d2d4UL, 0xa00ae278UL, 0xbdbdf21cUL
    };

    while (n-- > 0) {
	crc ^= *p++;
	crc = (crc >> 4) ^ tab[crc & 15];
	crc = (crc >> 4) ^ tab[crc & 15];
    }
    return crc;
}

static void
io_bytes(unsigned char *buf, int n)
{
    if (io_mode == IO_READ) {
	if (io_bad || io_len < n || fread(buf, 1, n, io_fp) != n) {
	    io_bad = 1;
	    memset(buf, 0, n);
	    return;
	}
	io_len -= n;
	return;
    }
    if (io_mode == IO_WRITE) {
	if (!io_bad && fwrite(buf, 1, n, io_fp) != n) {
	    io_bad = 1;
	}
    }
    io_crc = crc_add(io_crc, buf, n);
    io_len += n;
}

/* 整数 1 つ。返り値は必ず lo〜hi に入る */
static long
io_num(long v, int size, long lo, long hi, int line)
{
    unsigned char b[4];
    unsigned long u;
    int i;

    if (io_mode != IO_READ) {
	if (v < lo || v > hi) {
	    SAVE_RANGE_ERROR(line);
	    v = (v < lo) ? lo : hi;
	}
	u = (unsigned long) v;
	for (i = size - 1; i >= 0; i--) {
	    b[i] = u & 0xff;
	    u >>= 8;
	}
	io_bytes(b, size);
	return v;
    }
    io_bytes(b, size);
    u = 0;
    for (i = 0; i < size; i++) {
	u = (u << 8) | b[i];
    }
    v = (long) u;
    if (lo < 0 && (b[0] & 0x80)) {
	v = (long) (u | (~0UL << (size * 8 - 1)));
    }
    if (io_bad || v < lo || v > hi) {
	io_bad = 1;
	return lo;
    }
    return v;
}

#define IO1(v, lo, hi) ((v) = io_num((long) (v), 1, (lo), (hi), __LINE__))
#define IO2(v, lo, hi) ((v) = io_num((long) (v), 2, (lo), (hi), __LINE__))
#define IO4(v, lo, hi) ((v) = io_num((long) (v), 4, (lo), (hi), __LINE__))
#define IO_FLAG(v)     IO1(v, 0, 1)
#define IO_SHORT(v)    IO2(v, -32768L, 32767L)
#define IO_USHORT(v)   IO2(v, 0L, 65535L)

/* 文字列。size は buf の大きさ */
static void
io_str(char *buf, int size)
{
    int n, i;

    n = (io_mode == IO_READ) ? 0 : strlen(buf);
    IO1(n, 0, size - 1);
    if (n > 0) {
	io_bytes((unsigned char *) buf, n);
    }
    if (io_mode == IO_READ) {
	buf[n] = '\0';
	for (i = 0; i < n; i++) {
	    if ((unsigned char) buf[i] < ' ' || buf[i] == 0x7f) {
		io_bad = 1;
		buf[0] = '\0';
		return;
	    }
	}
    }
}

/* 指している先を差し替える文字列 (名前など)。読んだものは keep に置く */
static void
io_ptr(char **p, char *keep, int size)
{
    if (io_mode != IO_READ) {
	/* 今の *p が keep を指していることもある */
	str_copy(keep, size, *p);
    }
    io_str(keep, size);
    *p = keep;
}

static void
io_damage(char **p)
{
    char s[12];
    int i;

    if (io_mode != IO_READ) {
	str_copy(s, sizeof(s), *p);
    }
    io_str(s, sizeof(s));
    if (io_mode != IO_READ) {
	return;
    }
    for (i = 0; i < sizeof(damages) / sizeof(damages[0]); i++) {
	if (!strcmp(damages[i], s)) {
	    *p = damages[i];
	    return;
	}
    }
    for (i = 0; i < MONSTERS; i++) {
	if (!strcmp(mon_tab[i].m_damage, s)) {
	    *p = mon_tab[i].m_damage;
	    return;
	}
    }
    io_bad = 1;
}

/* 物の種類の数。知らない種類は 0 */
static int
kinds_of(unsigned short what)
{
    switch (what) {
    case ARMOR:
	return ARMORS;
    case WEAPON:
	return WEAPONS;
    case SCROL:
	return SCROLS;
    case POTION:
	return POTIONS;
    case WAND:
	return WANDS;
    case RING:
	return RINGS;
    case FOOD:
	return 2;		/* RATION, FRUIT */
    case GOLD:
    case AMULET:
	return 32767;		/* which_kind は使わない */
    }
    return 0;
}

enum { ON_FLOOR, IN_PACK, IS_MONSTER };

static void
io_object(object *obj, int where)
{
    int kinds;

    IO4(obj->m_flags, 0L, 0x7fffffffL);
    io_damage(&obj->damage);
    IO_SHORT(obj->quantity);
    if (where == IS_MONSTER) {
	IO2(obj->m_char, 'A', 'Z');	/* m_names[] の添字 */
    } else if (where == IN_PACK) {
	IO2(obj->ichar, 'a', 'z');
    } else {
	IO2(obj->ichar, 0, 255);
    }
    IO_SHORT(obj->kill_exp);
    IO_SHORT(obj->is_protected);
    IO_SHORT(obj->is_cursed);
    IO_SHORT(obj->class);
    IO_SHORT(obj->identified);
    if (where == IS_MONSTER) {
	IO2(obj->disguise, 0, 255);
	IO_USHORT(obj->drop_percent);
	IO2(obj->trail_char, 0, 255);
	/* 目標は無ければ NO_ROOM (-1) */
	IO2(obj->trow, NO_ROOM, ROGUE_LINES - 1);
	IO2(obj->tcol, NO_ROOM, ROGUE_COLUMNS - 1);
    } else {
	IO_USHORT(obj->what_is);
	kinds = kinds_of(obj->what_is);
	if (kinds == 0) {
	    if (io_mode != IO_READ) {
		SAVE_RANGE_ERROR(__LINE__);
	    }
	    io_bad = 1;
	    kinds = 1;
	}
	IO2(obj->which_kind, 0, kinds - 1);	/* id_xxx[] の添字 */
	IO_SHORT(obj->d_enchant);
	IO_SHORT(obj->trow);
	IO_SHORT(obj->tcol);
    }
    IO_SHORT(obj->o_row);
    IO_SHORT(obj->o_col);
    IO_SHORT(obj->o);
    if (where == IN_PACK) {
	IO_SHORT(obj->row);
	IO_SHORT(obj->col);
    } else {
	IO2(obj->row, MIN_ROW, ROGUE_LINES - 2);
	IO2(obj->col, 0, ROGUE_COLUMNS - 1);
    }
    IO_SHORT(obj->quiver);
    IO_SHORT(obj->hit_enchant);
    IO_SHORT(obj->picked_up);
    IO2(obj->in_use_flags, 0, (where == IN_PACK) ? BEING_USED : 0);
}

static void
io_list(object *list, int where)
{
    object *obj;
    int n = 0, i;

    if (io_mode != IO_READ) {
	for (obj = list->next_object; obj; obj = obj->next_object) {
	    n++;
	}
    }
    IO2(n, 0, (where == IN_PACK) ? 26 : MAX_LIST);
    for (i = 0; i < n && !io_bad; i++) {
	if (io_mode == IO_READ) {
	    /* 先につないでおく (途中でだめなら、そのまま終わる) */
	    list->next_object = alloc_object();
	    list->next_object->next_object = 0;
	}
	list = list->next_object;
	io_object(list, where);
    }
}

/* 使っている印から、装備の番地を付け直す。二重に使っていればだめ */
static void
wear_again(void)
{
    object *obj;
    unsigned short what;
    fighter *r = &rogue;

    r->armor = r->weapon = r->left_ring = r->right_ring = 0;
    for (obj = r->pack.next_object; obj; obj = obj->next_object) {
	what = obj->what_is;
	switch (obj->in_use_flags) {
	case NOT_USED:
	    break;
	case BEING_WORN:
	    io_bad |= (r->armor != 0 || what != ARMOR);
	    r->armor = obj;
	    break;
	case BEING_WIELDED:
	    io_bad |= (r->weapon != 0 || what == ARMOR || what == RING);
	    r->weapon = obj;
	    break;
	case ON_LEFT_HAND:
	    io_bad |= (r->left_ring != 0 || what != RING);
	    r->left_ring = obj;
	    break;
	case ON_RIGHT_HAND:
	    io_bad |= (r->right_ring != 0 || what != RING);
	    r->right_ring = obj;
	    break;
	default:
	    io_bad = 1;
	    break;
	}
    }
}

static void
io_ids(struct id *tab, int n, int title_size)
{
    int i;

    for (i = 0; i < n; i++) {
	IO_SHORT(tab[i].value);
	IO2(tab[i].id_status, 0, IDENTIFIED | CALLED);
	if (title_size) {
	    io_str(tab[i].title, title_size);
	}
    }
}

static void
io_map(void)
{
    int i, j, c;
    unsigned char row[ROGUE_COLUMNS];

    for (i = 0; i < ROGUE_LINES; i++) {
	for (j = 0; j < ROGUE_COLUMNS; j++) {
	    IO2(dungeon[i][j], 0, 01777);
	}
    }
    /* 画面の文字が、見えた所の地図になっている */
    for (i = MIN_ROW; i < ROGUE_LINES - 1; i++) {
	if (io_mode != IO_READ) {
	    for (j = 0; j < ROGUE_COLUMNS; j++) {
		c = mvinch_rogue(i, j);
		if (c < ' ' || c > '~') {
		    SAVE_RANGE_ERROR(__LINE__);
		    c = ' ';
		}
		row[j] = c;
	    }
	}
	io_bytes(row, ROGUE_COLUMNS);
	if (io_mode == IO_READ) {
	    for (j = 0; j < ROGUE_COLUMNS; j++) {
		if (row[j] < ' ' || row[j] > '~') {
		    io_bad = 1;
		    return;
		}
		mvaddch_rogue(i, j, row[j]);
	    }
	}
    }
}

static void
io_rooms(void)
{
    int i, j;
    room *r;
    door *d;

    for (i = 0; i < MAXROOMS; i++) {
	r = &rooms[i];
	IO1(r->top_row, 0, ROGUE_LINES - 1);
	IO1(r->bottom_row, 0, ROGUE_LINES - 1);
	IO1(r->left_col, 0, ROGUE_COLUMNS - 1);
	IO1(r->right_col, 0, ROGUE_COLUMNS - 1);
	IO2(r->is_room, 0, 037);
	for (j = 0; j < 4; j++) {
	    d = &r->doors[j];
	    IO2(d->oth_room, NO_ROOM, MAXROOMS - 1);
	    IO2(d->oth_row, 0, ROGUE_LINES - 1);
	    IO2(d->oth_col, 0, ROGUE_COLUMNS - 1);
	    IO2(d->door_row, 0, ROGUE_LINES - 1);
	    IO2(d->door_col, 0, ROGUE_COLUMNS - 1);
	}
    }
    for (i = 0; i < MAX_TRAPS; i++) {
	IO2(traps[i].trap_type, NO_TRAP, TRAPS - 1);
	IO2(traps[i].trap_row, 0, ROGUE_LINES - 1);
	IO2(traps[i].trap_col, 0, ROGUE_COLUMNS - 1);
    }
}

/*
 * 戸は必ずどれかの部屋の端にあり、cur_room は通路か、いる所の部屋。食い違うと
 * rooms[-1] を触るので、ここで断る。
 */
static void
check_rooms(void)
{
    int i, j, bad = 0;

    if (cur_room != PASSAGE &&
	(cur_room < 0 || cur_room != get_room_number(rogue.row, rogue.col))) {
	bad = 1;
    }
    for (i = 0; i < ROGUE_LINES; i++) {
	for (j = 0; j < ROGUE_COLUMNS; j++) {
	    if ((dungeon[i][j] & DOOR) && get_room_number(i, j) == NO_ROOM) {
		bad = 1;
	    }
	}
    }
    if (bad) {
	if (io_mode == IO_READ) {
	    io_bad = 1;
	} else {
	    SAVE_RANGE_ERROR(__LINE__);
	}
    }
}

/* 保存するもの全部。書くときも読むときもここを通るので、順番は必ず合う */
static void
io_all(void)
{
    static char keep_name[32], keep_fruit[32], keep_color[32];
    int i;

    if (io_version >= 2) {
	IO4(game_seed, 0L, 0x7fffffffL);
    }
    IO2(cur_level, 1, LAST_DUNGEON);
    IO2(max_level, 1, LAST_DUNGEON);
    io_str(hunger_str, 8);	/* message.c の hunger_str[8] */
    io_str(login_name, 30);	/* init.c の login_name[30] */
    io_ptr(&nick_name, keep_name, sizeof(keep_name));
    io_ptr(&fruit, keep_fruit, sizeof(keep_fruit));
    io_ptr(&color_str, keep_color, sizeof(keep_color));
    IO_FLAG(ask_quit);
    IO_FLAG(jump);
    IO_FLAG(pass_go);
    IO_FLAG(show_skull);
    IO_FLAG(use_color);

    IO2(party_room, NO_ROOM, MAXROOMS - 1);
    IO_SHORT(party_counter);
    IO_SHORT(foods);
    IO2(cur_room, PASSAGE, MAXROOMS - 1);
    IO_FLAG(detect_monster);
    IO_FLAG(being_held);
    IO_FLAG(see_invisible);
    IO_FLAG(wizard);
    IO_SHORT(bear_trap);
    IO_SHORT(halluc);
    IO_SHORT(blind);
    IO_SHORT(confused);
    IO_SHORT(levitate);
    IO_SHORT(haste_self);
    IO_SHORT(m_moves);
    /* 上流では保存していなかったもの */
    IO_SHORT(extra_hp);
    IO_SHORT(less_hp);
    IO2(move_left_cou, 0, 1);
    IO_SHORT(heal_exp);
    IO_SHORT(heal_n);
    IO_SHORT(heal_c);
    IO_FLAG(heal_alt);
    IO_FLAG(reg_search);

    IO_SHORT(rogue.hp_current);
    IO_SHORT(rogue.hp_max);
    IO_SHORT(rogue.str_current);
    IO_SHORT(rogue.str_max);
    IO4(rogue.gold, 0L, 0x7fffffffL);
    IO2(rogue.exp, 1, MAX_EXP_LEVEL);	/* level_points[] の添字 */
    IO4(rogue.exp_points, 0L, 0x7fffffffL);
    IO2(rogue.row, MIN_ROW, ROGUE_LINES - 2);
    IO2(rogue.col, 0, ROGUE_COLUMNS - 1);
    IO2(rogue.fchar, ' ', '~');
    IO_SHORT(rogue.moves_left);

    io_list(&rogue.pack, IN_PACK);
    io_list(&level_objects, ON_FLOOR);
    io_list(&level_monsters, IS_MONSTER);

    io_ids(id_potions, POTIONS, 34);
    io_ids(id_scrolls, SCROLS, 34);
    io_ids(id_wands, WANDS, 34);
    io_ids(id_rings, RINGS, 34);
    io_ids(id_weapons, WEAPONS, 0);	/* 名前は変わらない */
    io_ids(id_armors, ARMORS, 0);
    for (i = 0; i < WANDS; i++) {
	IO_FLAG(is_wood[i]);
    }
    io_rooms();
    io_map();
    if (!io_bad) {
	check_rooms();
    }
}

static void
put_be(unsigned char *p, unsigned long v, int n)
{
    while (n-- > 0) {
	p[n] = v & 0xff;
	v >>= 8;
    }
}

static unsigned long
get_be(const unsigned char *p, int n)
{
    unsigned long v = 0;

    while (n-- > 0) {
	v = (v << 8) | *p++;
    }
    return v;
}

enum { F_OK, F_NONE, F_BROKEN, F_VERSION, F_ERROR };

/* -p の名前。英数字 8 文字まで、大文字。init.c で調べてある */
void
save_name(const char *name)
{
    str_copy(base_name, sizeof(base_name), name);
}

/* 今のセーブの名前 + 拡張子のフルパスを buf (MD_PATH_LEN) に作る */
static void
save_path(char *buf, const char *ext)
{
    char name[sizeof(base_name) + 4];

    str_copy(name, sizeof(name), base_name);
    str_cat(name, sizeof(name), ext);
    md_path(buf, name);
}

static unsigned long
crc_start(const unsigned char *head)
{
    unsigned long crc = 0xffffffffUL;

    return (get_be(head + 4, 2) >= 2) ? crc_add(crc, head + 4, 2) : crc;
}

/* ファイルを通しで読んで、目印と長さと CRC を確かめる。
 * F_OK なら *seed はシード。版 1 なら -1 */
static int
check_file(char *path, int *seed)
{
    unsigned char buf[256];
    unsigned long crc;
    long left;
    int n, version, ret = F_BROKEN;
    FILE *fp;

    *seed = -1;
    errno = 0;
    if ((fp = fopen(path, "rb")) == NULL) {
	return (errno == ENOENT) ? F_NONE : F_ERROR;
    }
    if (fread(buf, 1, HEAD_LEN, fp) == HEAD_LEN
	&& !memcmp(buf, SAVE_MAGIC, 4)) {
	left = (long) get_be(buf + 8, 4);
	version = (int) get_be(buf + 4, 2);
	crc = crc_start(buf);
	if (version < 1 || version > SAVE_VERSION) {
	    ret = F_VERSION;
	} else if (left > 0 && left <= MAX_BODY && get_be(buf + 6, 2) == 0) {
	    unsigned long want = get_be(buf + 12, 4);

	    while (left > 0) {
		n = (left > (long) sizeof(buf)) ? (int) sizeof(buf)
		    : (int) left;
		if (fread(buf, 1, n, fp) != n) {
		    break;
		}
		crc = crc_add(crc, buf, n);
		left -= n;
		if (version >= 2 && *seed < 0 && n >= 4) {
		    *seed = (int) (get_be(buf, 4) & 0x7fffffffUL);
		}
	    }
	    if (left == 0 && crc == want && fread(buf, 1, 1, fp) == 0) {
		ret = F_OK;
	    }
	}
    }
    if (ferror(fp)) {
	ret = F_ERROR;
    }
    fclose(fp);
    return ret;
}

/* 書けたら NULL、だめなら理由。だめなときは前のセーブに触っていない */
static char *
write_save(void)
{
    char tmp[MD_PATH_LEN], sav[MD_PATH_LEN], bak[MD_PATH_LEN];
    unsigned char head[HEAD_LEN];
    boolean failed;
    int seed;

    save_path(tmp, TEMP_FILE);
    save_path(sav, SAVE_FILE);
    save_path(bak, BACK_FILE);

    memset(head, 0, sizeof(head));
    memcpy(head, SAVE_MAGIC, 4);
    put_be(head + 4, SAVE_VERSION, 2);

    /* 先頭に書く長さと CRC を、空回しで求める */
    io_mode = IO_COUNT;
    io_version = SAVE_VERSION;
    io_bad = 0;
    io_len = 0;
    io_crc = crc_start(head);
    io_all();
    if (io_bad || io_len > MAX_BODY) {
	return "セーブできない状態です。";
    }
    put_be(head + 8, io_len, 4);
    put_be(head + 12, io_crc, 4);

    if ((io_fp = fopen(tmp, "wb")) == NULL) {
	return "セーブファイルを作れません。";
    }
    io_mode = IO_WRITE;
    io_len = 0;
    if (fwrite(head, 1, HEAD_LEN, io_fp) != HEAD_LEN) {
	io_bad = 1;
    }
    io_all();
    failed = io_bad;
    if (fclose(io_fp) != 0) {
	failed = 1;
    }
    io_fp = NULL;
    if (failed || check_file(tmp, &seed) != F_OK) {
	md_df(tmp);
	return "セーブファイルに書けません。ディスクがいっぱいかもしれません。";
    }

    /* Human68k の rename は、同じ名前があると失敗する。
     * どこで止まっても SAV、TMP、BAK のどれかが完全な形で残る */
    if (check_file(sav, &seed) != F_NONE) {
	md_df(bak);
	if (rename(sav, bak) != 0) {
	    md_df(tmp);
	    return "前のセーブファイルの名前を変えられません。";
	}
    }
    /* これが失敗しても、SAV が無いので次の起動は TMP から続けられる */
    (void) rename(tmp, sav);
    return NULL;
}

/* 起動したときに、続きがあるかを調べる。返すのは読むファイルの名前。
 * 無ければ NULL (新しいゲーム)。読めないものがあれば、消さずに終わる。
 *   SAV がある            … ふつうのセーブ
 *   無くて TMP が完全     … 書き終えて名前を変える前に止まった
 *   無くて BAK がある     … 復元して遊んでいる途中で電源が切れた
 * want_seed は -seed の数 (無ければ -1)。続きのシードと違えば、
 * ファイルには何もしないで終わる */
char *
find_save(int want_seed)
{
    static char path[MD_PATH_LEN];
    char tmp[MD_PATH_LEN];
    int state, seed;
    char *why;
    char buf[80];

    save_path(tmp, TEMP_FILE);
    save_path(path, SAVE_FILE);
    state = check_file(path, &seed);
    if (state == F_NONE) {
	state = check_file(tmp, &seed);
	if (state == F_OK) {
	    if (want_seed >= 0 && want_seed != seed) {
		strcpy(path, tmp);
		goto OTHER_SEED;
	    }
	    return (rename(tmp, path) == 0) ? path : strcpy(path, tmp);
	}
	if (state == F_VERSION) {
	    strcpy(path, tmp);
	} else {
	    /* 書きかけの TMP は使わない */
	    save_path(path, BACK_FILE);
	    state = check_file(path, &seed);
	}
    }
    switch (state) {
    case F_OK:
	if (want_seed < 0 || want_seed == seed) {
	    return path;
	}
    OTHER_SEED:
	if (seed < 0) {
	    vt_puts("続きのセーブは古い版で、シードがありません。"
		    "-seed を付けずに起動してください。\n  ");
	} else {
	    fmt_n(buf, sizeof(buf), "続きのセーブのシードは %d です"
		  " (-seed は %d)。\n  ", seed, want_seed);
	    vt_puts(buf);
	}
	vt_puts(path);
	vt_puts("\n新しく始めるときは、このファイルを消すか名前を変えてください。\n");
	md_exit(1);
    case F_NONE:
	return NULL;
    case F_VERSION:
	why = "別の版のセーブファイルです。";
	break;
    case F_ERROR:
	why = "セーブファイルを開けません。";
	break;
    default:
	why = "セーブファイルが壊れています。";
	break;
    }
    vt_puts(why);
    vt_puts("\n  ");
    vt_puts(path);
    vt_puts("\n新しく始めるときは、このファイルを消すか名前を変えてください。\n");
    md_exit(1);
}

/* 床の物や怪物が無いのに印だけある所は、印を消す */
static void
fix_map(void)
{
    int i, j;

    for (i = 0; i < ROGUE_LINES; i++) {
	for (j = 0; j < ROGUE_COLUMNS; j++) {
	    if ((dungeon[i][j] & OBJECT) && !object_at(&level_objects, i, j)) {
		dungeon[i][j] &= ~OBJECT;
	    }
	    if ((dungeon[i][j] & MONSTER)
		&& !object_at(&level_monsters, i, j)) {
		dungeon[i][j] &= ~MONSTER;
	    }
	}
    }
}

void
restore(char *fname)
{
    char sav[MD_PATH_LEN], other[MD_PATH_LEN];
    unsigned char head[HEAD_LEN];

    /* 目印と CRC は find_save() で確かめてある */
    if ((io_fp = fopen(fname, "rb")) == NULL) {
#if defined( JAPAN )
	clean_up("ファイルがオープンできませんでした。");
#else /* not JAPAN */
	clean_up("Cannot open file");
#endif /* not JAPAN */
    }
    io_mode = IO_READ;
    io_bad = (fread(head, 1, HEAD_LEN, io_fp) != HEAD_LEN);
    io_version = (int) get_be(head + 4, 2);
    io_len = (long) get_be(head + 8, 4);
    io_all();
    fclose(io_fp);
    io_fp = NULL;
    wear_again();
    if (io_bad || io_len != 0) {
	clear();
	clean_up("セーブファイルの中身が正しくありません。ファイルは残してあります。");
    }
    if (io_version < 2) {
	fit_seed();		/* シードは init() で決めた値から探す */
    }
    fix_map();
    init_color_attr();		/* 復元した色の設定に合わせる */
    ring_stats(0);
    print_stats(STAT_ALL);

    /* 読み終えたので BAK に変える。BAK からも続けられるので、ここから先の
     * どこで電源が切れても失わない。変えられなくても続ける (SAV が残り、
     * 次に保存するときにもう一度変える) */
    save_path(sav, SAVE_FILE);
    if (!strcmp(fname, sav)) {
	save_path(other, TEMP_FILE);
	md_df(other);		/* 古い TMP が BAK より先に選ばれないように */
	save_path(other, BACK_FILE);
	md_df(other);
	(void) rename(sav, other);
    }
    save_ready = 1;		/* すぐに切れても保存する */
    msg_cleared = 1;
    message("前の続きから始めます。", 0);
}

/* 'S' */
void
save_game(void)
{
    char *why = write_save();

    if (why == NULL) {
	clean_up("セーブしました。次に起動すると続きから始まります。");
    }
    message(why, 0);
}

/* 切断、時間切れ、メモリー不足。play_level() の先頭からだけ呼ぶ */
void
leave_game(void)
{
    char *why;
    char buf[160];

    why = low_memory ? "メモリーが足りないため終わります。"
	: "30 分のあいだ操作が無かったので終わります。";
    str_copy(buf, sizeof(buf), why);
    if (save_ready) {
	why = write_save();
	str_cat(buf, sizeof(buf), why ? why : "セーブしました。");
    }
    clean_up(buf);
}

/* 死んだとき、勝ったとき、やめたとき。続きから生き返れないようにする */
void
erase_saves(void)
{
    char path[MD_PATH_LEN];

    save_path(path, SAVE_FILE);
    md_df(path);
    save_path(path, TEMP_FILE);
    md_df(path);
    save_path(path, BACK_FILE);
    md_df(path);
}
//あ
