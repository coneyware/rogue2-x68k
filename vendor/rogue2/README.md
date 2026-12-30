# ローグ・クローン II 日本語版（原本）

`src/rogue2/`（X68000 版）の元。**この README.md 以外は無改変。**

| 項目 | 内容 |
|---|---|
| 入手元 | <https://github.com/suzukiiichiro/Rogue2.Official> |
| 版 | コミット `895a468ab632c7ba05d88b706ac1db478dffbbe8`（2026-04-21） |
| 系譜 | Timothy Stoehr「Rogue Clone」→ 太田純「ローグ・クローン2 日本語版1.3」→ 伊藤康史「データ分離版ローグ・クローンII」→ FUNABARA Masao「rogueclone2s」→ Naohiro Aota「rogueclone2s-utf8」→ 鈴木維一郎 |
| 条件 | 利用・改変・再配布は自由。(1) 利益目的で販売しない (2) すべてのドキュメントを付ける (3) 配布先にさらに制限を加えない。ソース先頭の注釈を取り除かない（`COPYING`、各ソースの先頭） |

git で管理されていたファイルのうち、生成物だけ入れていない
（`autom4te.cache/`、`config.log`、`config.status`、`stamp-h1`、`src/.deps/`、実行ファイル `rogue`、`.DS_Store`）。

`MANIFEST` に名前がある `ChangeLog`、`ChangeLog-0`、`TODO` は、この版より前（2020-04-15 の `569e916`）に元のほうで消されていて、ここにも無い。

`doc/rogue.txt` と `doc/rogue.jax`（KATO Noriaki 氏による Vim 版の説明書）には、MIT License と書かれている。

文字コードはまちまち（`COPYING` は EUC-JP、`mesg_J` とソースは UTF-8）。
X68000 版での変更は `src/rogue2/` 側にある。ここのファイルは直接直さない。
