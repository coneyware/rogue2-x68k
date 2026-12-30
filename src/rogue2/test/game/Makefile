# ゲーム丸ごとの試験。Linux の gcc と python3 で動く (X68000 は要らない)
#   make         ふだんの試験 (数分)。N=300 のように乱数のゲームの数を変えられる
#   make build   組み立てるだけ
# 1 件だけ動かすときは、run.py が失敗のときに出すコマンドをそのまま使う
TOP    := ../..
TROGUE := ../../../trogue
OUT    := ../../../../build/obj/rogue2-test-game
GAME   := $(filter-out vt_curses.c con_x68k.c,$(notdir $(wildcard $(TOP)/*.c)))

HOSTCC := gcc
SAN    := -fsanitize=address,undefined -fno-sanitize-recover=all
CFLAGS := -std=gnu99 -O1 -g -fPIE -fno-omit-frame-pointer $(SAN) -funsigned-char \
          -DJAPAN -DTOPSCO -DCOLOR -I$(TOP) -I$(TROGUE) -I$(TROGUE)/test -I..
SJIS   := -fexec-charset=CP932
WRAPS  := make_level put_player tty_getb addstr mvaddstr addch mvaddch move leave_game restore byebye killed_by win md_gseed md_malloc \
          fopen fwrite fclose rename unlink message message_prompt get_input_line rgetchar wait_for_ack vt_log tty_hangup \
          tty_write tty_flush tty_size
OBJS   := $(GAME:%.c=$(OUT)/g_%.o) $(OUT)/vt_curses.o $(OUT)/fake_tty.o $(OUT)/fake_con.o $(OUT)/t_game.o
HDRS   := $(wildcard $(TOP)/*.h) $(TROGUE)/test/fake_tty.h ../fake_con.h Makefile
N      := 300
J      := $(shell nproc)

.PHONY: all build
all: build
	python3 -B run.py $(OUT) -n $(N) -j $(J)
build: $(OUT)/t_game $(OUT)/syms $(OUT)/mesg_J

$(OUT)/t_game: $(OBJS)
	$(HOSTCC) $(SAN) -pie -o $@ $^ $(WRAPS:%=-Wl,--wrap=%)

# 命令を待つ所だけ、試験の側で受ける
$(OUT)/g_play.o: $(TOP)/play.c $(HDRS) | $(OUT)
	{ echo 'extern int play_rgetchar(void);'; echo '#line 1 "$(TOP)/play.c"'; \
	  sed '/^play_level(void)/,/^}/s/rgetchar()/play_rgetchar()/' $<; } > $(OUT)/play_t.c
	$(HOSTCC) $(CFLAGS) $(SJIS) -c -o $@ $(OUT)/play_t.c
# 保存しない並べ替えの種を、試験から見えるようにする
$(OUT)/g_throw.o: $(TOP)/throw.c $(HDRS) | $(OUT)
	$(HOSTCC) $(CFLAGS) $(SJIS) -c -o $@ $<
	objcopy --redefine-sym $$(nm $@ | sed -n 's/.* d \(pos\.[0-9]*\)$$/\1/p')=t_pos --globalize-symbol=t_pos $@
$(OUT)/g_main.o: CFLAGS += -Dmain=rogue_main
# 範囲の外の値を保存しようとしたら、すぐ止める
$(OUT)/g_save.o: CFLAGS += -D'SAVE_RANGE_ERROR(l)=(say_num("SAVE RANGE save.c:",l),say("\n"),abort())' \
  -include $(TROGUE)/test/fake_tty.h -include stdlib.h
$(OUT)/g_%.o: $(TOP)/%.c $(HDRS) | $(OUT)
	$(HOSTCC) $(CFLAGS) $(SJIS) -c -o $@ $<
$(OUT)/vt_curses.o: $(TOP)/vt_curses.c $(HDRS) | $(OUT)
	$(HOSTCC) $(CFLAGS) -c -o $@ $<
$(OUT)/fake_tty.o: $(TROGUE)/test/fake_tty.c $(HDRS) | $(OUT)
	$(HOSTCC) $(CFLAGS) -c -o $@ $<
$(OUT)/fake_con.o: ../fake_con.c $(HDRS) | $(OUT)
	$(HOSTCC) $(CFLAGS) -Wall -Wextra -c -o $@ $<
$(OUT)/t_game.o: t_game.c $(HDRS) | $(OUT)
	$(HOSTCC) $(CFLAGS) -Wall -Wextra -c -o $@ $<

# ゲームの全変数 (static を含む) の番地と大きさ。g_*.o にある名前だけ
$(OUT)/syms: $(OUT)/t_game
	nm $(GAME:%.c=$(OUT)/g_%.o) | sed -n 's/^[0-9a-f]* [bBdD] //p' | grep -v '^\.\|^__\|^_num' | sort -u > $(OUT)/names
	nm -S $< | awk 'NR==FNR{w[$$1]=1;next} NF==4 && $$3 ~ /[bBdD]/ && ($$4 in w){print $$1,$$2,$$4}' $(OUT)/names - > $@
$(OUT)/mesg_J: ../../../../vendor/rogue2/mesg_J | $(OUT)
	iconv -f UTF-8 -t CP932 $< > $@

$(OUT):
	mkdir -p $@
