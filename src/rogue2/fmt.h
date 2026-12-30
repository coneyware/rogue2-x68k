/*
 * fmt.h -- telnet: sprintf の代わり
 *
 * newlib の printf 系は約 45KB あるので使わない。
 * 書式は %d %ld %s %c %% と、桁数、0 埋め、-、* だけ。
 */
#if !defined( __FMT_H__ )
#define __FMT_H__

/* buf の大きさ size を越えない分だけ書き、必ず 0 で終える。
 * 漢字の途中で切れるときは、その漢字ごと落とす。返り値は書いた長さ。 */
extern int fmt_n(char *buf, int size, const char *fmt, ...);
/* buf に既にある文字列の後ろに書き足す。size は buf 全体の大きさ */
extern int fmt_cat(char *buf, int size, const char *fmt, ...);
/* s を大きさ size の buf に写す / 書き足す。切り方は fmt_n と同じ。
 * str_copy は buf と s が重なっていてもよい */
extern void str_copy(char *buf, int size, const char *s);
extern void str_cat(char *buf, int size, const char *s);

#endif /* not __FMT_H__ */
