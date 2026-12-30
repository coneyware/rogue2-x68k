/* margin.h -- 広い端末の余白に出す、持ち物と過去のメッセージ (margin.c) */
#if !defined( __MARGIN_H__ )
#define __MARGIN_H__

/* 持ち物の欄を今の持ち物に合わせる。出すのは次の refresh()。
 * 持ち物をたどるので、play_level() の先頭と、そこのキー待ちからだけ呼ぶ
 * (死んだあとや、物を動かしている途中では、解放した物を読みかねない) */
extern void margin_pack(void);
/* 今出ているメッセージが問いかけかどうか */
extern void margin_prompt(boolean on);
/* 消えるメッセージを、過去のメッセージに加える。問いかけと空の文は加えない */
extern void margin_message(const char *msg);

#endif /* not __MARGIN_H__ */
