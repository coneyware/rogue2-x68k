#!/usr/bin/env python3
# 実機に置く一式を temp/rogue2/ に作り、temp/ROGUE2.ZIP にまとめる (make -C src/rogue2 dist)
#   - メッセージと文書を cp932 にする。中身は変えない (mesg_J のヘルプ 2 行だけ、無くしたキーを消す)
#   - 名前は Human68k が見分ける 8.3 に合わせる。DOC/ と DOC/ROGUE_S/ は上流の doc/ と同じ分け方
import os, shutil, sys, unicodedata, zipfile

here = os.path.dirname(os.path.abspath(__file__))
top = os.path.join(here, "..", "..")
up = os.path.join(top, "vendor", "rogue2")
out = os.path.join(top, "temp", "rogue2")

def read(path):
    data = open(path, "rb").read()
    for enc in ("utf-8", "euc_jp"):
        try:
            return data.decode(enc)
        except UnicodeDecodeError:
            pass
    sys.exit("文字コードが分からない: " + path)

def write(name, text, nl):
    path = os.path.join(out, name)
    stem, _, ext = os.path.basename(name).partition(".")
    if len(stem) > 8 or len(ext) > 3 or name.upper() != name or os.path.exists(path):
        sys.exit("名前が 8.3 に合わないか、重なっている: " + name)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    text = text.replace("\r\n", "\n").replace("\n", nl)
    open(path, "wb").write(text.encode("cp932"))

def width(s):
    return sum(2 if unicodedata.east_asian_width(c) in "WFA" else 1 for c in s)

def blank(text, cut):
    if text.count(cut) != 1:
        sys.exit("mesg_J のヘルプに見つからない: " + cut)
    return text.replace(cut, " " * width(cut))

shutil.rmtree(out, ignore_errors=True)
os.makedirs(out)
shutil.copy(os.path.join(top, "build", "rogue2.x"), os.path.join(out, "ROGUE2.X"))

mesg = read(os.path.join(up, "mesg_J"))
mesg = blank(mesg, "<CTRL>D  画面をファイルに書き出す")
mesg = blank(mesg, "!  シェルコマンドを実行する")
write("MESG_J", mesg, "\n")
write("README.TXT", read(os.path.join(here, "README.md")), "\r\n")

docs = {
    "README.md": "ORIGIN.TXT",      # 出どころ (こちらで書いたもの)
    "README": "README", "COPYING": "COPYING", "AUTHORS": "AUTHORS", "NEWS": "NEWS",
    "INSTALL": "INSTALL", "MANIFEST": "MANIFEST", "man/rogue.man": "ROGUE.MAN",
    "doc/rogue.doc": "ROGUE.DOC",   # 直下の rogue.doc と同じ中身
    "doc/options.doc": "OPTIONS.DOC", "doc/rogue.txt": "ROGUE.TXT", "doc/rogue.jax": "ROGUE.JAX",
    "doc/rogue-man.txt": "MAN.TXT", "doc/rogue-man.jax": "MAN.JAX",
    "doc/rogue-guide.txt": "GUIDE.TXT", "doc/rogue-guide.jax": "GUIDE.JAX",
}
for src, dst in docs.items():
    write("DOC/" + dst, read(os.path.join(up, src)), "\r\n")
for f in sorted(os.listdir(os.path.join(up, "doc", "rogue_s"))):
    write("DOC/ROGUE_S/" + f.upper(), read(os.path.join(up, "doc", "rogue_s", f)), "\r\n")

# 広げると ROGUE2 というディレクトリが 1 つできる形にする
with zipfile.ZipFile(os.path.join(top, "temp", "ROGUE2.ZIP"), "w", zipfile.ZIP_DEFLATED) as z:
    for d, dirs, files in os.walk(out):
        dirs.sort()
        for f in sorted(files):
            path = os.path.join(d, f)
            z.write(path, "ROGUE2/" + os.path.relpath(path, out).replace(os.sep, "/"))
