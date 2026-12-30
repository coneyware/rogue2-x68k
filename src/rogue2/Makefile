# rogue2: ローグ・クローン II (日本語版) を telnet (VT100) と本体の画面で遊ぶ版
include ../common.mk

# socket は使わない
LDLIBS :=
# 端末とのやりとり (tty_io.c) は ../trogue、telnetd の端末ドライバ TST との境目 (tstdump.h) は ../tst のものを使う
# char は符号なしにする。漢字 (Shift-JIS) のバイトを添字や比較に使う所があるため
CFLAGS += -std=gnu99 -funsigned-char -DJAPAN -DTOPSCO -DCOLOR -I. -I../tst -I../trogue
vpath tty_io.c ../trogue

$(TARGET): $(OBJDIR)/tty_io.o
-include $(OBJDIR)/tty_io.d

# 実機に置く一式 (rogue2.x、cp932 の mesg_J、文書) を temp/rogue2/ に作り、temp/ROGUE2.ZIP にまとめる
.PHONY: dist
dist: all
	python3 dist.py
