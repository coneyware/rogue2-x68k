# vt_curses.c の試験。Linux の gcc と python3 で動く (X68000 は要らない)。make で全部
#   t_draw : 描画。VT100 の模擬 (vt100.py) の画面と比べる。80x24 のままと、大きさを変えながら (wide) の 2 通り。
#            本体の画面 (local) は、偽の本体の画面 (../fake_con.c) のマスと比べる
#   t_key  : キーの組み立て、切断、時間切れ、開始と終了
#   t_con  : 本体の画面のときの、キー、時間切れ、開始と終了
#   make same : telnet に送るバイト列が、本体の画面に対応する前の版と同じこと (git から取り出すので、all には入れない。
#               その版が履歴に無いリポジトリでは使えない)。前の版は 96〜99 桁の端末に右の欄を出さないので、
#               その幅にはしない (wide100)
# 偽の tty_io と VT100 の模擬は trogue の試験のものを使う (両方の試験で共有しているので、変えたら trogue も通す)
# char の符号は、つける場合とつけない場合の両方で通す
TROGUE := ../../../trogue
OUT    := ../../../../build/obj/rogue2-test-vt
VT     := ../../vt_curses.c

HOSTCC := gcc
SAN    := -fsanitize=address,undefined -fno-sanitize-recover=all
CFLAGS := -std=gnu99 -O1 -g $(SAN) -I../.. -I$(TROGUE) -I$(TROGUE)/test -I..
WARN   := -Wall -Wextra -Werror
# 実機のプログラムと同じ文字コード (小さすぎるときの案内の文)
SJIS   := -fexec-charset=CP932
HDRS   := ../../curses.h ../../vt.h $(TROGUE)/tty_io.h $(TROGUE)/test/fake_tty.h \
          ../../con_x68k.h ../fake_con.h
# 本体の画面を使っている間に呼ばれたら落とす (fake_con.c)
WRAPS  := tty_getb tty_hangup tty_write tty_flush tty_size
LINK    = $(HOSTCC) $(SAN) $(WRAPS:%=-Wl,--wrap=%)
CHARS  := signed unsigned
SEEDS  := 1 2 3 4 5
FRAMES := 2500

# make same で比べる相手。本体の画面に対応する前の版
BASE   := b3ee727

.PHONY: all clean draw key same
all: draw key

draw: $(CHARS:%=$(OUT)/t_draw-%)
	@t=--table; for c in $(CHARS); do for s in $(SEEDS); do for w in "" wide; do \
	  $(OUT)/t_draw-$$c $$s $(FRAMES) $$w > $(OUT)/draw.bin \
	  && PYTHONPATH=$(TROGUE)/test python3 -B check_draw.py $$t < $(OUT)/draw.bin || exit 1; t=; \
	done; for w in local local32; do \
	  $(OUT)/t_draw-$$c $$s $(FRAMES) $$w > $(OUT)/draw.bin \
	  && PYTHONPATH=$(TROGUE)/test python3 -B check_draw.py --local < $(OUT)/draw.bin || exit 1; \
	done; done; done; rm -f $(OUT)/draw.bin

key: $(CHARS:%=$(OUT)/t_key-%) $(CHARS:%=$(OUT)/t_con-%)
	@for c in $(CHARS); do $(OUT)/t_key-$$c && $(OUT)/t_con-$$c || exit 1; done

# telnet の端末に送るバイト列が、BASE の版と 1 バイトも違わないこと。BASE は git から取り出す
same: $(CHARS:%=$(OUT)/t_draw-%) $(CHARS:%=$(OUT)/base-%)
	@for c in $(CHARS); do for s in $(SEEDS); do for w in "" wide100; do \
	  $(OUT)/base-$$c $$s $(FRAMES) $$w > $(OUT)/same-base.bin \
	  && $(OUT)/t_draw-$$c $$s $(FRAMES) $$w > $(OUT)/same-now.bin \
	  && cmp $(OUT)/same-base.bin $(OUT)/same-now.bin \
	  && echo "same: $$c 種 $$s $$w `wc -c < $(OUT)/same-now.bin` バイト一致" || exit 1; \
	done; done; done

$(OUT)/base.c: Makefile | $(OUT)
	@git cat-file -e $(BASE):src/rogue2/vt_curses.c 2>/dev/null \
	  || { echo 'make same: 比べる版 $(BASE) がこのリポジトリの履歴に無いので、使えない'; exit 1; }
	git show $(BASE):src/rogue2/vt_curses.c > $@

define RULES
$(OUT)/vt_curses-$(1).o: $(VT) $(HDRS) | $(OUT)
	$(HOSTCC) $(CFLAGS) $(WARN) $(SJIS) -f$(1)-char -c -o $$@ $$<
$(OUT)/fake_tty-$(1).o: $(TROGUE)/test/fake_tty.c $(HDRS) | $(OUT)
	$(HOSTCC) $(CFLAGS) $(WARN) -f$(1)-char -c -o $$@ $$<
$(OUT)/fake_con-$(1).o: ../fake_con.c $(HDRS) | $(OUT)
	$(HOSTCC) $(CFLAGS) $(WARN) -f$(1)-char -c -o $$@ $$<
$(OUT)/t_%-$(1).o: t_%.c $(HDRS) | $(OUT)
	$(HOSTCC) $(CFLAGS) $(WARN) -f$(1)-char -c -o $$@ $$<
$(OUT)/t_%-$(1): $(OUT)/t_%-$(1).o $(OUT)/vt_curses-$(1).o $(OUT)/fake_tty-$(1).o $(OUT)/fake_con-$(1).o
	$(LINK) -o $$@ $$^
$(OUT)/base-$(1).o: $(OUT)/base.c $(HDRS)
	$(HOSTCC) $(CFLAGS) $(WARN) $(SJIS) -f$(1)-char -c -o $$@ $$<
$(OUT)/base-$(1): $(OUT)/t_draw-$(1).o $(OUT)/base-$(1).o $(OUT)/fake_tty-$(1).o $(OUT)/fake_con-$(1).o
	$(LINK) -o $$@ $$^
endef
$(foreach c,$(CHARS),$(eval $(call RULES,$(c))))
.SECONDARY:

$(OUT):
	mkdir -p $@
clean:
	rm -rf $(OUT)
