# X68000 版 ローグ・クローン II
#   make        build/rogue2.x を作る (elf2x68k の m68k-xelf-gcc が要る)
#   make test   画面・キーとゲーム丸ごとの試験 (gcc と python3 で動く。X68000 は要らない。数分かかる)
#   make dist   X68000 に置く一式を temp/rogue2/ と temp/ROGUE2.ZIP に作る
.PHONY: all test dist clean
all:
	$(MAKE) -C src/rogue2
test:
	$(MAKE) -C src/rogue2/test/vt
	$(MAKE) -C src/rogue2/test/game
dist:
	$(MAKE) -C src/rogue2 dist
clean:
	rm -rf build temp
