#if !defined( __SAVE_H__ )
#define __SAVE_H__

/* telnet: 保存と復元は作り直した。詳しくは save.c */
extern boolean save_ready;	/* 切断されたときに保存してよい */
extern void save_name(const char *name);
extern char *find_save(int want_seed);
extern void restore(char *fname);
extern void save_game(void);
extern void leave_game(void) __attribute__((noreturn));
extern void erase_saves(void);

#endif /* not __SAVE_H__ */
//あ
