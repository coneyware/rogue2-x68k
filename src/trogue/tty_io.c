/*
 * tty_io.c -- 端末とのやりとりのうち、DOS と TST に触る部分 (仕様は tty_io.h)
 *
 * TST は telnetd の端末ドライバ (tstdump.h)。telnet のシェルの標準入出力はこれにつながっている。
 * 下の「資料」は読んで分かったこと、「実測」は実機の telnet で TST に届いた命令を見て確かめたこと。
 *
 * ---- ^C / ^S / ^P / ^N で止まらないようにする ----
 *
 * 資料:
 *   [H] open-human68k の spec (Human68k 3.02 の動作を調べた文書)
 *       https://github.com/LumosDhia/open-human68k  spec/30-char-io.md, 21-file-io.md, 40-misc-calls.md
 *   [P] puni の doscall.txt  https://github.com/kg68k/puni
 *
 *   - 入力の _INPOUT (0xff / 0xfe) は ^C も ^S も ^P も調べない ([H] 30 §3 $FF06、§4.2)。
 *     _KEYSNS と _GETC は ^C で中断する。
 *   - 出力の _WRITE は、ハンドルが cooked のときだけ 1 バイトごとに先読みして ^C (中断)、
 *     ^S (次のキーまで停止)、^P / ^N (プリンタ出力の入・切) を調べる。raw (装置情報のビット 5) なら
 *     ドライバを 1 回呼んで全部渡すだけで、先読みしない ([H] 30 §5.3、21 §3)。
 *     実測の「1 バイトごとに 8 5 8 5 …」は cooked の動きと合う。
 *   - ビット 5 は IOCTRL の 1 番で変えられる ([H] 21 §12、[P] $ff44 MD=1)。
 *
 * だから「_INPOUT で読み、fd 1 を raw にして書く」。ほかの方式を主にしない理由:
 *   - _INTVCS で _CTRLVC (0xfff1) を差し替える: 呼ばれたときには DOS コールは打ち切られていて、
 *     戻り番地もベクタの番地で上書きされている ([H] 30 §4.3)。rts では戻れず、書きかけの出力は消え、
 *     画面に ^C と改行が出る。_ERRJVC まで一緒に変わる。
 *   - _BREAKCK: 装置全体の設定なので、本体画面で並んで動くシェルにも効く。先読みは残るので、
 *     TST が 0x03 を 4 回見せたところで捨て、出力中に押された ^C が届かない。
 *     raw にできなかったときの予備としてだけ使う。
 *
 * raw のビットは FCB (開いたファイル 1 つに 1 個) にあり、シェルの 0 / 1 / 2 と共有している。
 * tty_close で必ず戻すこと。戻さずに終わると、シェルの出力が ^C / ^S で止まらなくなる
 * (予備の _BREAKCK まで使っていた場合は、本体画面も含めて ^C が効かなくなる)。
 *
 * ---- 入力 ----
 *
 * TST の先読み (5) と _INPOUT は「0 = 無い」なので、NUL が届くと取り置かれたまま、後のキーも
 * 読めなくなる。入力状態 (IOCTRL 6 番 → コマンド 6) は取り置きの有無で答えるので、
 * 「状態はある、_INPOUT は 0」なら取り置きは NUL と分かる。入力フラッシュ (7) で捨てて 0 を返す。
 * TST の 7 が捨てるのは取り置きの 1 バイトだけで、後に届いている分は残る。
 * コマンド 6 は入口でためた出力も送るので、待っている間に画面が途中で止まることも無い。
 *
 * 0xfe (先読みだけ) は使わない。0x03 を 4 回見せると TST が捨てるのと、NUL を見分けられないのは
 * 同じで、得が無い。0xff は先読みで見えたときだけ読むので、TST の入力 (4) の中で待つことも無い。
 */
#include <string.h>

#define __DOS_INLINE__
#include <x68k/dos.h>
#include <x68k/iocs.h>

#include "tstdump.h"
#include "tty_io.h"

#define DEV_CHAR     0x80       /* 装置情報: キャラクタデバイス */
#define DEV_RAW      0x20       /* 同じく raw */
#define DEV_IOCTRL   0x4000     /* 同じく IOCTRL 可 */

#define DAY_TICKS    8640000L   /* 1 日 (1/100 秒) */

/* _BREAKCK で切るキー。上位バイトがキー、下位バイトが 0 = 無効 / 1 = 有効 / 0xff = 調べる */
#define NKEYS        4
static const int brk_keys[NKEYS] = { 0x0100, 0x0200, 0x0300, 0x0500 };  /* ^C ^N ^P ^S */

static int opened;
static int raw_changed;         /* raw にした (tty_close で戻す) */
static int old_info;            /* 変える前の装置情報 (下位バイト) */
static int key_changed[NKEYS];  /* 無効にしたキー */
static int nul_ok;              /* 入力状態がコマンド 6 で来ると確かめた */
static int hung;                /* 切断を見た */
static unsigned long discs0;    /* 始めたときの切断回数 */
static int size_cols, size_rows;        /* 端末の大きさ。届いていなければ 0 */
static unsigned long size_news; /* TST が大きさの知らせ (NAWS) を受けた回数 */

/* ---- TST ---- */

/*
 * fd の先の TST からダンプを読む。読めて、マジックが合えば 1。
 * "TST" を開き直さずに fd を使うのは、telnet の接続中に本体画面から起動されたとき、
 * TST は telnet の中でも自分の入出力は CON、という取り違えをしないため
 */
static int
read_dump (int fd, struct tstdump *d)
{
  int info = _dos_ioctrlgt (fd);

  memset (d, 0, sizeof (*d));
  if (info < 0 || !(info & DEV_CHAR) || !(info & DEV_IOCTRL))
    return 0;
  return _dos_ioctrlrh (fd, (char *) d, sizeof (*d)) >= 0 && d->magic == TST_MAGIC;
}

/* DOS _KFLUSH を、フラッシュだけで入力しないモード (-1) で呼ぶ ([P] $ff0c)。dos.h に無いので自前 */
static void
flush_held (void)
{
  register int d0 __asm__ ("d0");

  __asm__ volatile ("move.w #-1,-(%%sp)\n\t"
                    ".short 0xff0c\n\t"
                    "addq.l #2,%%sp"
                    : "=d" (d0) : : "memory", "cc");
  (void) d0;
}

/* ---- 開始と終了 ---- */

/* raw にできなかったときの予備。効いているキーだけ切り、切ったものを覚える */
static void
keys_off (void)
{
  int i;

  for (i = 0; i < NKEYS; i++)
    if (_dos_breakck (brk_keys[i] | 0xff) == 1)
      {
        _dos_breakck (brk_keys[i]);
        key_changed[i] = 1;
      }
}

/* 片方だけ 0 は「まだ来ていない」か、おかしな値なので、両方 0 にする */
static void
keep_size (const struct tstdump *d)
{
  int ok = d->tn_cols >= 1 && d->tn_rows >= 1;

  size_cols = ok ? (int) d->tn_cols : 0;
  size_rows = ok ? (int) d->tn_rows : 0;
  size_news = d->tn_naws;
}

int
tty_open (int *cols, int *rows)
{
  struct tstdump d;
  int info;

  *cols = 0;
  *rows = 0;
  tty_close ();                 /* 二重に呼ばれても、戻す値を失わないように */

  if (!read_dump (0, &d) || !read_dump (1, &d))
    return -1;
  if (d.in_telnet != 1 || d.sock < 0)
    return -1;

  /*
   * 入力状態が本当にコマンド 6 で来るか、履歴で見る (最後の 1 つは今のダンプ読みの 3)。
   * 違うもの (5 など) だと「ある」が当てにならず、キーを NUL と間違えて捨てかねない
   */
  _dos_ioctrlis (0);
  if (!read_dump (1, &d))
    return -1;
  nul_ok = d.hist[(d.hist_pos - 2) & (TST_RING - 1)] == 6;

  keep_size (&d);
  tty_size (cols, rows);
  discs0 = d.discs;
  hung = 0;
  opened = 1;

  info = _dos_ioctrlgt (1);
  if (info >= 0 && !(info & DEV_RAW))
    {
      old_info = info & 0xff;
      raw_changed = 1;
      _dos_ioctrlst (1, old_info | DEV_RAW);
      info = _dos_ioctrlgt (1);
    }
  if (info < 0 || !(info & DEV_RAW))
    keys_off ();
  return 0;
}

void
tty_close (void)
{
  int i;

  if (!opened)
    return;
  opened = 0;
  for (i = 0; i < NKEYS; i++)
    if (key_changed[i])
      {
        _dos_breakck (brk_keys[i] | 1);
        key_changed[i] = 0;
      }
  if (raw_changed)
    {
      _dos_ioctrlst (1, old_info);
      raw_changed = 0;
    }
}

/* ---- 出力 ---- */

/* エラーや 0 バイトなら残りを捨てる (相手がいないかどうかは tty_hangup で見る) */
void
tty_write (const char *buf, int len)
{
  while (len > 0)
    {
      int n = _dos_write (1, buf, len);

      if (n <= 0 || n > len)
        return;
      buf += n;
      len -= n;
    }
}

/* TST はダンプ読みの入口で、ためた出力を送る。取り置いたキーには触らない。中身は要らないので 4 バイトだけ */
void
tty_flush (void)
{
  unsigned long magic;

  if (opened)
    _dos_ioctrlrh (1, (char *) &magic, sizeof (magic));
}

/* ---- 入力 ---- */

int
tty_getb (void)
{
  int st = nul_ok ? _dos_ioctrlis (0) : 1;      /* 0 = 無い、-1 = ある、ほか = 分からない */

  if (st != 0)
    {
      int c = _dos_inpout (0xff);

      if (c > 0)
        return c & 0xff;
      if (c == 0 && st == -1)
        {
          flush_held ();        /* 取り置きは NUL */
          return 0;
        }
    }
  _dos_change_pr ();
  return TTY_NONE;
}

/* ---- 切断 ---- */

/*
 * sl_last と discs は、入力側のコマンドが来たときに TST が書き換える。ダンプを読むだけでは変わらないので、
 * tty_getb を回しながら呼ぶこと。
 * ダンプが読めない・ソケットを忘れている・telnet モードでないときも 1 にする。そうなったら
 * キーはもう届かないので、待ち続けるより保存して終わるほうがよい
 */
int
tty_hangup (void)
{
  struct tstdump d;

  if (!hung)
    {
      if (!read_dump (1, &d) || d.sock < 0 || d.in_telnet != 1
          || d.sl_last < 0 || d.discs != discs0)
        hung = 1;
      else
        keep_size (&d);
    }
  return hung;
}

unsigned long
tty_size (int *cols, int *rows)
{
  *cols = size_cols;
  *rows = size_rows;
  return size_news;
}

/* ---- 時間 ---- */

/*
 * _ONTIME は d0 = その日の 1/100 秒 (0〜8639999)、d1 = 日数 (puni の iocscall.txt $7f)。
 * 最初に呼んだ日を 0 日目にする。続けて 248 日動かすと long があふれるが、気にしない
 */
long
tty_ticks (void)
{
  static int started, day0;
  static long last;
  struct iocs_time t = _iocs_ontime ();
  long now;

  if (!started)
    {
      started = 1;
      day0 = t.day;
    }
  now = (long) (t.day - day0) * DAY_TICKS + t.sec;
  if (now > last)
    last = now;
  return last;
}
