#if !defined( __MACHDEP_H__ )
#define __MACHDEP_H__

/* telnet: signal と curses の有無を合わせるマクロは外した。詳しくは machdep.c */

#define MD_PATH_LEN 160		/* md_path の buf の大きさ */

extern int md_iskanji(int c);
extern void md_set_home(const char *argv0);
extern char *md_path(char *buf, const char *name);
extern void md_gct(struct rogue_time *rt_buf);
extern boolean md_df(char *fname);
extern char *md_gln(void);
extern char *md_malloc(int n);
extern int md_gseed(void);
extern void md_exit(int status) __attribute__((noreturn));

#endif /* not __MACHDEP_H__ */
//あ
