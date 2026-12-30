#if !defined( __LEVEL_H__ )
#define __LEVEL_H__

/* telnet: 階を作る段。begin_part() に渡す */
enum {
    PART_START,			/* 新しいゲーム (見た目と最初の持ち物) */
    PART_PARTY,			/* パーティーのある階 */
    PART_MAP,			/* 部屋と通路 */
    PART_OBJECTS,
    PART_STAIRS,
    PART_TRAPS,
    PART_MONSTERS,
    PART_AMULET,
    PART_PLAYER,		/* 開始位置 */
    PART_PLAY			/* 遊んでいる間 */
};

extern int game_seed;
extern void begin_part(int part);
extern int party_level(int level);
extern void fit_seed(void);
extern void make_level(void);
extern void make_room(short rn, short r1, short r2, short r3);
extern int connect_rooms(short room1, short room2);
extern void clear_level(void);
extern void put_door(room *rm, short dir, short *row, short *col);
extern void draw_simple_passage(short row1, short col1, short row2, short col2,
				short dir);
extern int same_row(int room1, int room2);
extern int same_col(int room1, int room2);
extern void add_mazes(void);
extern void fill_out_level(void);
extern void fill_it(int rn, boolean do_rec_de);
extern void recursive_deadend(short rn, short *offsets, short srow,
			      short scol);
extern boolean mask_room(short rn, short *row, short *col,
			 unsigned short mask);
extern void make_maze(short r, short c, short tr, short br, short lc,
		      short rc);
extern void hide_boxed_passage(short row1, short col1, short row2, short col2,
			       short n);
extern void put_player(short nr);
extern int drop_check(void);
extern int check_up(void);
extern void add_exp(int e, boolean promotion);
extern int get_exp_level(long e);
extern int hp_raise(void);
extern void show_average_hp(void);
extern void mix_random_rooms(void);

#endif /* not __LEVEL_H__ */
//あ
