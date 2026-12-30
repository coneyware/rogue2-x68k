/*
 * margin.c -- 広い端末の余白に出す、持ち物と過去のメッセージ
 *
 * 上流には無いファイル。余白の場所と描き方は vt_curses.c が持つ (vt.h の「端末の大きさ」)。
 * ここの変数はゲームの一部ではない。セーブせず、ここからゲームの変数と乱数を変えることもない。
 */
#include <string.h>
#include "rogue.h"
#include "fmt.h"
#include "invent.h"
#include "margin.h"
#include "object.h"
#include "vt.h"

#define WIDE 18			/* 右の欄がこの桁数より狭ければ、短く書く */

extern boolean wizard;

static boolean is_prompt;

static void
add_signed(char *buf, int size, int n)
{
    fmt_cat(buf, size, (n < 0) ? "%d" : "+%d", n);
}

/* 狭い欄のための短い書き方。名前、個数、数字の順に並べ、width 桁に
 * 入らなければ名前の後ろを切る。何を見せてよいかは get_desc() と同じ */
static void
short_desc(object *obj, char *desc, int size, int width)
{
    char tail[32];
    char *name = "";
    struct id *id_table;
    short status;
    boolean known = wizard || obj->identified;
    int room;

    tail[0] = 0;
    if (obj->quantity > 1 && !(obj->what_is & (ARMOR | AMULET))) {
	fmt_n(tail, sizeof(tail), "x%d", obj->quantity);
    }
    if (obj->what_is & (ARMOR | SCROL | POTION | WAND | RING)) {
	id_table = get_id_table(obj) + obj->which_kind;
	status = id_table->id_status;
	name = id_table->title;
	if ((obj->what_is != ARMOR) && (wizard || status == IDENTIFIED ||
	    ((obj->what_is & (WAND | RING)) && obj->identified))) {
	    name = id_table->real;
	}
    }
    if (known) {
	switch (obj->what_is) {
	case WEAPON:
	    add_signed(tail, sizeof(tail), obj->hit_enchant);
	    str_cat(tail, sizeof(tail), ",");
	    add_signed(tail, sizeof(tail), obj->d_enchant);
	    break;
	case ARMOR:
	    add_signed(tail, sizeof(tail), obj->d_enchant);
	    fmt_cat(tail, sizeof(tail), "[%d]", get_armor_class(obj));
	    break;
	case WAND:
	    fmt_cat(tail, sizeof(tail), "[%d]", obj->class);
	    break;
	case RING:
	    if (obj->which_kind == DEXTERITY || obj->which_kind == ADD_STRENGTH) {
		add_signed(tail, sizeof(tail), obj->class);
	    }
	    break;
	}
    }
    room = width - (int) strlen(tail);
    if (room < 0) {
	room = 0;
    }
    str_copy(desc, room + 1, name);
    if (obj->what_is != ARMOR) {
	str_cat(desc, room + 1, name_of(obj));
    }
    str_cat(desc, size, tail);
}

/* 行の形は 'i' の一覧と同じ。欄が狭ければ短く書く。装備しているものは太字 */
void
margin_pack(void)
{
    object *obj, *head = rogue.pack.next_object;
    char line[84];		/* get_desc() は 68 バイトまで */
    int i, n = 0, lines = vt_side_lines(), cols = vt_side_cols();

    if (lines == 0) {
	return;
    }
    for (obj = head; obj; obj = obj->next_object) {
	n++;
    }
    for (i = 0, obj = head; obj && i < lines; i++, obj = obj->next_object) {
	if (i == lines - 1 && n > lines) {
	    fmt_n(line, sizeof(line), "ほか %d 個", n - i);
	    vt_side(i, line, 0);
	    return;
	}
	line[0] = obj->ichar;
	line[1] = ((obj->what_is & ARMOR) && obj->is_protected) ? '}' : ')';
	line[2] = ' ';
	if (cols < WIDE) {
	    short_desc(obj, line + 3, sizeof(line) - 3, cols - 3);
	} else {
	    get_desc(obj, line + 3, 0);
	}
	vt_side(i, line, (obj->in_use_flags & BEING_USED) != 0);
    }
    for (; i < lines; i++) {
	vt_side(i, "", 0);
    }
}

void
margin_prompt(boolean on)
{
    is_prompt = on;
}

void
margin_message(const char *msg)
{
    if (!is_prompt && msg[0]) {
	vt_log(msg);
    }
}
