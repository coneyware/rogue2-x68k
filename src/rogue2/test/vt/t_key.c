/*
 * t_key.c -- キーの組み立て、切断、時間切れ、開始と終了の試験
 */
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include "curses.h"
#include "vt.h"
#include "fake_tty.h"

static void
start (void)
{
  CHECK (initscr () == stdscr);
  refresh ();
  fake_out_len = 0;
}

struct one
{
  const char *in;
  int len;
  const char *want;             /* getch が順に返すもの */
};
#define IN(s) s, sizeof (s) - 1

/* ふだん。1 行ごとに、バイトがまとめて届いた場合と 1 つずつ遅れて届いた場合の両方を見る */
static const struct one game[] = {
  { IN ("\033[A\033[B\033[C\033[D"), "kjlh" },
  { IN ("\033OA\033OB\033OC\033OD"), "kjlh" },
  { IN ("\033[1;2A\033[1;5B\033[1;6C\033[1;3D"), "kjlh" },      /* 修飾つきも方向だけ拾う */
  { IN ("\033O5A\033[5D"), "kh" },
  { IN ("\033[99999999999999999999A\033[1;2;3;4;5A"), "kk" },
  { IN ("\033[H\033OH\033[1~\033[7~\033[F\033OF\033[4~\033[8~"), "" },
  { IN ("\033[2~\033[3~\033[5~\033[6~\033[15~\033[21~\033OP\033OQ\033[Z"), "" },
  { IN ("\033[[Aq\033[[Eq"), "qq" },                    /* Linux のコンソールの F1、F5 */
  { IN ("\033[[\rq"), "\rq" },
  { IN ("\033[?1;2cq\033[24;80Rq\033[<0;10;20Mq"), "qqq" },     /* 端末からの返事 */
  { IN ("\033[?5A\033[>1;2Dq"), "q" },                  /* 終わりの字は矢印だが、印が違う */
  { IN ("\033[200~q"), "q" },
  { IN ("\033"), "\033" },
  { IN ("\033q"), "\033q" },
  { IN ("\033\033"), "\033\033" },
  { IN ("\033\033[A"), "\033k" },
  { IN ("\033\r"), "\033\r" },
  { IN ("\033["), "" },
  { IN ("\033O"), "" },
  { IN ("\033[1;"), "" },
  { IN ("\033[1\rq"), "\rq" },                          /* 列の途中の制御コードは生かす */
  { IN ("\033[1\033[A"), "k" },
  { IN ("\033[1\x83Qq"), "q" },                         /* 列の途中の日本語は、組のまま捨てる */
  { IN ("\033\x83Qq"), "\033q" },
  { IN ("\033[1\177q"), "q" },
  { IN ("\r"), "\r" },
  { IN ("\r\n"), "\r" },
  { IN ("\r\0"), "\r" },
  { IN ("\r\n\r\n\r\0\r\r"), "\r\r\r\r\r" },
  { IN ("\n\n"), "\n\n" },
  { IN ("\r\n\n"), "\r\n" },
  { IN ("\0\0q"), "q" },
  { IN ("\177\010\020\022\003\032"), "\177\010\020\022\003\032" },
  { IN ("hQ? ~"), "hQ? ~" },
  { IN ("\x82\xa0q"), "q" },                            /* 日本語は 2 バイトとも捨てる */
  { IN ("\x83Q\x83\\\x95\\\xe0\xfcq"), "q" },           /* 後半が 'Q' や '\' に見える字 */
  { IN ("\x81\x40q\x81@\x81\x41z"), " q z" },          /* 全角の空白は半角と同じ */
  { IN ("\x81\x5bq\x81[Aq"), "qAq" },                   /* 0x5b は ESC の列の '[' ではない */
  { IN ("\xb1\xb2\x80\xa0\xfd\xffq"), "q" },            /* 半角カナと、文字でないバイト */
  { IN ("\x82\033[A"), "k" },                           /* 前半だけのあとの列は生かす */
  { IN ("\x82\rq"), "\rq" },
  { IN ("\x82\177"), "\177" }
};

static const struct one text[] = {
  { IN ("ab\177\010"), "ab\010\010" },
  { IN ("\x82\xa0\x83Q\x83\\"), "\x82\xa0\x83Q\x83\\" },
  { IN ("a\x81\x40z"), "a\x81\x40z" },                /* 文字入力中は全角のまま */
  { IN ("\x81\x5b\x81\x7e\x81\x80\x81\x7ez"), "\x81\x5b\x81\x7e\x81\x80\x81\x7ez" },
  { IN ("\xe0\xfc\xfc\x40"), "\xe0\xfc\xfc\x40" },
  { IN ("\xb1\xb2\xdf"), "\xb1\xb2\xdf" },
  { IN ("\x80\xa0\xfd\xffz"), "z" },
  { IN ("\x82\177a"), "\010a" },                        /* 組にならない前半は渡さない */
  { IN ("\x82\ra"), "\ra" },
  { IN ("\x82\033[Aa"), "a" },
  { IN ("\x82"), "" },
  { IN ("\033[A\033[B\033OC\033[D\033[H\033[3~z"), "z" },
  { IN ("\033"), "\033" },
  { IN ("\033x"), "\033x" },
  { IN ("\033\x83Q"), "\033\x83Q" },
  { IN ("\033[1\x83Qz"), "\x83Qz" },
  { IN ("\r\nz\r\0z"), "\rz\rz" }
};

static const struct one *cur;
static long cur_gap;
static int cur_text;

static void
key_case (void)
{
  const char *w;
  int i, c = 0;

  start ();
  vt_text_mode (cur_text);
  for (i = 0; i < cur->len; i++)
    fake_bytes (cur_gap, cur->in + i, 1);
  fake_str (100, "$");          /* 余分なキーが無ければ、最後にこれが来る */
  for (w = cur->want; *w; w++)
    if ((c = getch ()) != (*w & 0xff))
      break;
  if (*w || (c = getch ()) != '$')
    {
      say ("  入力");
      for (i = 0; i < cur->len; i++)
        say_num (" ", (unsigned char) cur->in[i]);
      say_num ("  間隔 ", cur_gap);
      say_num ("  返ったキー ", c);
      say ("\n");
      CHECK (!"違うキー");
    }
  CHECK (fake_left () == 0 && fake_out_len == 0 && !vt_dead ());
}

/* 列の続きが遅すぎれば ESC と別のキーになる */
static void
slow_escape (void)
{
  long t;

  start ();
  fake_str (0, "\033");
  fake_str (60, "[");
  t = fake_now;
  CHECK (getch () == 27);
  CHECK (fake_now - t >= 25 && fake_now - t <= 40);
  CHECK (getch () == '[');
}

/* 長すぎる列や、キーにならないバイトが続いても固まらない */
static void
long_seq (void)
{
  char b[1000];

  start ();
  memset (b, '1', sizeof (b));
  fake_str (0, "\033[");
  fake_bytes (0, b, 200);
  fake_str (0, "A");
  CHECK (getch () == 'k');
  fake_str (0, "\033[");
  fake_bytes (0, b, 300);
  fake_str (0, "z");
  CHECK (getch () == '1');      /* 256 バイトを越えた分は、ふつうのキーに戻る */
  while (fake_left () > 1)
    CHECK (getch () == '1');
  CHECK (getch () == 'z');
  memset (b, 0, sizeof (b));
  fake_bytes (0, b, 1000);
  fake_bytes (0, b, 1000);
  fake_str (0, "z");
  CHECK (getch () == 'z');
}

/* 途中でモードが変わったら、残した後半は捨てる。同じモードの入れ直しでは捨てない */
static void
mode_change (void)
{
  start ();
  vt_text_mode (1);
  fake_str (0, "\x83Q\x83Qz");
  CHECK (getch () == 0x83);
  vt_text_mode (1);
  CHECK (getch () == 'Q');
  CHECK (getch () == 0x83);
  vt_text_mode (0);
  CHECK (getch () == 'z');
}

/* getch は待つ前に描く */
static void
getch_draws (void)
{
  start ();
  mvaddch (3, 4, '@');
  fake_str (0, "a");
  CHECK (getch () == 'a' && fake_out_len > 0);
}

/* 切断のあと: ESC と SPACE を交互に、待たずに。描画もベルも待ちも、何も送らない */
static void
dead_checks (int why)
{
  long out = fake_out_len, t = fake_now;
  int calls = n_hangup, reads = n_getb, i, a, b;

  CHECK (vt_dead () == why);
  for (i = 0; i < 300; i++)
    {
      vt_text_mode (i & 1);
      a = getch ();
      b = getch ();
      CHECK ((a == 27 && b == ' ') || (a == ' ' && b == 27));
      mvaddch (5, i % 80, 'x');
      refresh ();
      wrefresh (curscr);
      vt_bell ();
      vt_sleep (1000);
    }
  CHECK (fake_now - t < 100);
  fake_hang_at = -1;            /* 戻らない */
  CHECK (getch () != ERR && vt_dead () == why);
  CHECK (n_hangup == calls && n_getb == reads && fake_out_len == out);
}

static void
hangup_while_waiting (int mode, int text_on)
{
  long t;
  int c;

  start ();
  vt_text_mode (text_on);
  fake_hang_mode = mode;
  fake_hang_at = t = fake_now + 1000;
  c = getch ();
  CHECK (c == 27);
  CHECK (fake_now >= t && fake_now <= t + 110);
  CHECK (n_hangup >= 9 && n_hangup <= 13);      /* 10 秒待って、1 秒に 1 回ほど */
  dead_checks (VT_HANGUP);
}

static void hang_noise (void) { hangup_while_waiting (HANG_NOISE, 0); }
static void hang_noise_text (void) { hangup_while_waiting (HANG_NOISE, 1); }
static void hang_quiet (void) { hangup_while_waiting (HANG_QUIET, 0); }
static void hang_quiet_text (void) { hangup_while_waiting (HANG_QUIET, 1); }

/* 途中まで読んだ所で切れても、CR と exit はキーにならない */
static const char *cur_part;

static void
hang_after_part (void)
{
  int i, c, mode;

  start ();
  mode = cur_text;
  vt_text_mode (mode);
  fake_str (0, cur_part);
  fake_hang_at = fake_now;
  for (i = 0; i < 20; i++)
    {
      c = getch ();
      CHECK (c == 27 || c == ' ' || (mode && i < 2 && strcmp (cur_part, "\x83Q\x83") == 0));
    }
  CHECK (vt_dead () == VT_HANGUP);
}

static void
idle_limit (void)
{
  long t;

  start ();
  fake_str (170000, "a");       /* 28 分ごとにキーがあれば切れない */
  fake_str (170000, "b");
  CHECK (getch () == 'a' && getch () == 'b' && !vt_dead ());
  t = fake_now;
  CHECK (getch () == 27);
  CHECK (fake_now - t >= 180000 && fake_now - t <= 180200);
  dead_checks (VT_IDLE);
  CHECK (fake_out_len == 0);
}

static int
has (const char *s)
{
  long i, n = (long) strlen (s);

  for (i = 0; i + n <= fake_out_len; i++)
    if (memcmp (fake_out + i, s, (size_t) n) == 0)
      return 1;
  return 0;
}

static void
end_sent (void)
{
  CHECK (has ("\033[m") && has ("\033[r") && has ("\033[?7h") && has ("\033[?25h") && has ("\033[24H"));
  CHECK (fake_out_len < 60 && memcmp (fake_out + fake_out_len - 2, "\r\n", 2) == 0);
  CHECK (n_flush > 0 && *n_close == 1);
}

/* endwin のあとは、何を呼んでも送らず、固まらない */
static void
after_end (void)
{
  long out = fake_out_len;
  int a, b;

  endwin ();
  mvaddstr (3, 3, "xyz");
  refresh ();
  wrefresh (curscr);
  vt_bell ();
  a = getch ();
  b = getch ();
  CHECK ((a == 27 && b == ' ') || (a == ' ' && b == 27));
  endwin ();
  CHECK (fake_out_len == out && *n_close == 1);
}

static void
end_twice (void)
{
  start ();
  endwin ();
  end_sent ();
  after_end ();
  fake_out_len = 0;
  vt_puts ("a\nb\n");
  CHECK (fake_out_len == 6 && memcmp (fake_out, "a\r\nb\r\n", 6) == 0);
  /* もう一度始められる */
  fake_out_len = 0;
  CHECK (initscr () == stdscr && n_open == 2);
  refresh ();
  CHECK (has ("\033[?7l") && has ("\033[2J") && !has ("xyz"));
  fake_str (0, "a");
  CHECK (getch () == 'a');
}

/* 時間切れなら相手はまだいるので、後始末と、終わりのことばは送る */
static void
end_after_idle (void)
{
  start ();
  getch ();
  CHECK (vt_dead () == VT_IDLE && fake_out_len == 0);
  endwin ();
  end_sent ();
  after_end ();
  fake_out_len = 0;
  vt_puts ("x\n");
  CHECK (fake_out_len == 3 && vt_dead () == VT_IDLE && initscr () == NULL && *vt_error ());
}

static void
silent_end (void)
{
  long out = fake_out_len;

  mvaddch (1, 1, 'x');
  endwin ();
  endwin ();
  vt_puts ("x\n");
  CHECK (fake_out_len == out && *n_close == 1 && vt_dead () == VT_HANGUP);
  CHECK (initscr () == NULL && n_open == 1 && *vt_error ());
  after_end ();
}

static void
end_after_hangup (void)
{
  start ();
  fake_hang_at = fake_now;
  getch ();
  silent_end ();
}

/* 時間切れのあとで切れた */
static void
end_idle_hangup (void)
{
  start ();
  getch ();
  CHECK (vt_dead () == VT_IDLE);
  fake_hang_at = fake_now;
  silent_end ();
}

/* 切れたことに、endwin で初めて気付いた */
static void
end_finds_hangup (void)
{
  start ();
  fake_hang_at = fake_now;
  silent_end ();
}

/* ---- 端末の大きさの変更 ---- */

#define ASK "\x92\x5b\x96\x96\x82\xf0 80x24 "          /* 案内の文の始め (cp932) */

static int n_resized;

static void
count_resize (void)
{
  n_resized++;
  vt_side (0, vt_side_lines () > 0 ? "SIDE" : "", 0);
}

/* 案内を描いた回数を数える */
static int n_small;

static void
note_small (void)
{
  n_small += has (ASK) && has ("\033[2J");
  fake_out_len = 0;
}

/* 小さい間のキーは捨て、戻ったら 1 秒ほどで描き直して、そのあとのキーから受け取る */
static void
small_and_back (void)
{
  long t;

  start ();
  vt_on_resize (count_resize);
  mvaddstr (3, 3, "GAME");
  fake_resize (500, 79, 24);
  fake_resize (3000, 100, 30);
  fake_str (1000, "abc\r\033[A\x83Q");      /* 小さい間 */
  fake_str (2500, "z");
  t = fake_now;
  CHECK (getch () == 'z' && fake_now - t >= 3500 && fake_now - t <= 3510);
  CHECK (n_resized == 2 && has (ASK) && has ("GAME") && has ("SIDE") && !vt_dead ());
  CHECK (LINES == 24 && COLS == 80 && (mvinch (3, 3) & A_CHARTEXT) == 'G');
}

/* 小さい間に描いても、案内の画面は変わらない。戻れば全部出る */
static void
small_draws_nothing (void)
{
  start ();
  fake_resize (0, 80, 23);
  vt_sleep (200);
  fake_str (150, "a");
  fake_resize (300, 80, 24);
  fake_str (300, "b");
  CHECK (getch () == 'b' && has (ASK));
  fake_resize (0, 20, 10);
  fake_resize (500, 80, 24);
  fake_str (300, "c");
  fake_str (400, "d");
  CHECK (getch () == 'd');
  mvaddstr (3, 3, "GAME");
  vt_log ("LOG");
  fake_out_len = 0;
  refresh ();
  CHECK (has ("GAME") && !has ("LOG"));
}

/* 大きさが変わってから描き直すまで 1 秒ほど。0 は変化なし */
static void
resize_delay (void)
{
  long t;

  start ();
  t = fake_now;
  fake_resize (250, 160, 50);
  fake_str (249, "a");
  fake_str (103, "b");
  CHECK (getch () == 'a' && fake_out_len == 0);
  CHECK (getch () == 'b' && has ("\033[2J") && fake_now - t <= 360);
  fake_out_len = 0;
  fake_resize (0, 0, 0);
  fake_resize (200, 160, 0);
  fake_resize (400, 0, 50);
  fake_str (600, "c");
  CHECK (getch () == 'c' && fake_out_len == 0);
}

/* 見ていない間に変わって戻ったら、同じ大きさでも 1 回だけ描き直す。案内を出している間も同じ */
static void
wiggle (void)
{
  int i;

  start ();
  vt_on_resize (count_resize);
  for (i = 0; i < 2; i++)
    {
      mvaddstr (3, 3, "GAME");
      refresh ();
      fake_out_len = 0;
      fake_resize (120, 60, 10);
      fake_resize (150, 80, 24);
      fake_str (400, "a");
      CHECK (getch () == 'a' && has ("\033[2J") && has ("GAME") && !has (ASK) && n_resized == i + 1);
      fake_out_len = 0;
      fake_str (400, "b");
      CHECK (getch () == 'b' && fake_out_len == 0);
    }
  fake_resize (0, 60, 10);
  fake_idle = note_small;
  fake_resize (220, 100, 30);
  fake_resize (250, 60, 10);
  fake_resize (600, 80, 24);
  fake_str (900, "c");
  CHECK (getch () == 'c' && n_small == 2);
}

/* 始めの知らせが遅れて届いただけなら、描き直さない。続けて 2 つ来ていれば、変わっている */
static void
late_size (void)
{
  fake_cols = fake_rows = 0;
  start ();
  fake_resize (0, 80, 24);
  fake_str (300, "a");
  CHECK (getch () == 'a' && fake_out_len == 0);
  fake_resize (0, 80, 24);
  fake_str (300, "b");
  CHECK (getch () == 'b' && has ("\033[2J"));
  endwin ();
  fake_cols = fake_rows = 0;
  start ();
  fake_resize (0, 100, 30);
  fake_resize (0, 80, 24);
  fake_str (300, "c");
  CHECK (getch () == 'c' && has ("\033[2J"));
}

/* 全角を半分渡した所で小さくなっても、後半は続けて渡す。待っている間なら、途中の文字は捨てる */
static void
small_in_text (void)
{
  start ();
  vt_text_mode (1);
  fake_str (0, "\x83Q");
  CHECK (getch () == 0x83);
  fake_resize (0, 40, 10);
  vt_sleep (200);
  CHECK (getch () == 'Q');
  fake_str (150, "\x83Q\x83");                /* 小さい間。前半だけが残る */
  fake_resize (300, 80, 24);
  fake_str (300, "\x82\xa0z");
  CHECK (getch () == 0x82 && getch () == 0xa0 && getch () == 'z' && !vt_dead ());
}

/* ESC の列を読んでいる間に大きさが変わった */
static void
small_in_seq (void)
{
  int i;

  start ();
  for (i = 0; i < 30; i++)
    {
      fake_resize (90 + i, 79, 24);
      fake_str (85, "\033");
      fake_str (10, "[");
      fake_str (10, "A");
      fake_resize (400, 80, 24);
      fake_str (420, "z");
      do
        n_resized = getch ();
      while (n_resized == 'k');         /* 小さくなったのに気付く前なら、矢印として受けてよい */
      CHECK (n_resized == 'z' && !vt_dead ());
    }
}

static void
small_hang_noise (void)
{
  start ();
  fake_resize (0, 30, 5);
  fake_hang_mode = HANG_NOISE;
  fake_hang_at = fake_now + 1000;
  CHECK (getch () == 27 && has (ASK));
  dead_checks (VT_HANGUP);
  silent_end ();
}

static void
small_hang_quiet (void)
{
  start ();
  fake_resize (0, 30, 5);
  fake_hang_mode = HANG_QUIET;
  fake_hang_at = fake_now + 1000;
  CHECK (getch () == 27 && has (ASK));
  dead_checks (VT_HANGUP);
  silent_end ();
}

/* 小さいまま 30 分。後始末は送るが、端末に無い行は指さない */
static int idle_cols, idle_rows;

static void
small_idle (void)
{
  long i, n;

  start ();
  vt_log ("LOG");
  vt_side (0, "SIDE", 1);
  fake_resize (0, idle_cols, idle_rows);
  CHECK (getch () == 27 && vt_dead () == VT_IDLE);
  dead_checks (VT_IDLE);
  fake_out_len = 0;
  endwin ();
  CHECK (has ("\033[m") && has ("\033[r") && has ("\033[?7h") && has ("\033[?25h") && has ("\033[2J"));
  CHECK (fake_out_len < 60 && memcmp (fake_out + fake_out_len - 5, "\033[H\r\n", 5) == 0);
  for (i = n = 0; i < fake_out_len; i++)
    n += fake_out[i] == ';';
  CHECK (n == 0 && *n_close == 1);              /* 行と桁を指す命令は無い */
  after_end ();
}

/* 切れたあとで大きさが変わっても、何も送らない */
static void
resize_after_dead (void)
{
  start ();
  fake_hang_at = fake_now;
  getch ();
  fake_resize (0, 160, 50);
  dead_checks (VT_HANGUP);
  silent_end ();
}

/* 終わる直前に大きさが変わった。覚えている画面は当てにならないので、全部消す */
static void
resize_then_end (void)
{
  start ();
  fake_resize (0, 160, 50);
  endwin ();
  CHECK (has ("\033[2J"));
  end_sent ();
  after_end ();
}

/* 変わって戻ったのを、終わるときに初めて見た。覚えている画面は当てにならない */
static void
wiggle_then_end (void)
{
  start ();
  fake_resize (0, 160, 50);
  fake_resize (0, 80, 24);
  endwin ();
  CHECK (has ("\033[2J"));
  end_sent ();
  after_end ();
}

static void
start_fails (int rc, int cols, int rows, const char *word)
{
  const char *e;

  fake_open_rc = rc;
  fake_cols = cols;
  fake_rows = rows;
  CHECK (*vt_error () == 0);
  CHECK (initscr () == NULL);
  e = vt_error ();
  CHECK (strstr (e, word) != NULL && strpbrk (e, "\r\n") == NULL);
  CHECK (fake_out_len == 0 && n_write == 0);
  CHECK (*n_close == (rc == 0));        /* 開けたあとの失敗なら、開けた分は戻す */
  endwin ();
  refresh ();
  CHECK (fake_out_len == 0 && *n_close == (rc == 0));
  vt_puts ("x\n");              /* 理由は出せる */
  CHECK (fake_out_len == 3);
}

static void no_telnet (void) { start_fails (-1, 0, 0, "telnet"); }
static void narrow (void) { start_fails (0, 79, 24, "80x24"); }
static void low (void) { start_fails (0, 80, 23, "80x24"); }

/* 片方だけ届いた大きさは、届いていないのと同じ (tty_open が両方 0 にする) */
static void
half_size (void)
{
  fake_cols = 40;
  fake_rows = 0;
  CHECK (initscr () == stdscr && *vt_error () == 0);
  endwin ();
  fake_cols = 0;
  fake_rows = 60;
  CHECK (initscr () == stdscr && *vt_error () == 0);
}

static void
size_ok (void)
{
  fake_cols = fake_rows = 0;    /* 大きさが届いていない */
  CHECK (initscr () == stdscr && LINES == 24 && COLS == 80 && *vt_error () == 0);
  CHECK (initscr () == stdscr && n_open == 1);  /* 二重に呼んでも、開くのは 1 回 */
  endwin ();
  fake_cols = 200;
  fake_rows = 60;
  CHECK (initscr () == stdscr && LINES == 24 && COLS == 80);
}

/* endwin を通らずに exit しても、後始末をして tty_close を呼ぶ。登録は 1 回だけ */
static void
exit_closes (void)
{
  int *shared = mmap (NULL, sizeof (int), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
  int st;

  if (fork () == 0)
    {
      n_close = shared;
      initscr ();
      endwin ();
      initscr ();
      *shared = 0;
      exit (0);
    }
  wait (&st);
  CHECK (st == 0 && *shared == 1);
}

/* 待つ前に送り切り、頼んだだけ待ち、待つ間に届いたキーを失わない */
static void
sleep_keeps_keys (void)
{
  long t;
  int f;

  start ();
  mvaddch (4, 4, '*');
  refresh ();
  f = n_flush;
  fake_str (10, "a");
  fake_str (10, "\033[");
  fake_str (5, "A\r\n");
  fake_str (60, "b");
  t = fake_now;
  vt_sleep (50);
  CHECK (fake_now - t >= 50 && fake_now - t <= 52 && n_flush == f + 1 && n_getb == 0 && fake_left () == 7);
  CHECK (getch () == 'a' && getch () == 'k' && getch () == '\r' && getch () == 'b');
  t = fake_now;
  vt_sleep (0);
  vt_sleep (-5);
  CHECK (fake_now - t <= 1);
}

/* 飛んでいる物の 1 歩。refresh した分を 1 度送り切ってから 80〜90 ミリ秒待つ。refresh していない分は
   送らず、キーも読まない。切断後は待たない */
static void
step_waits (void)
{
  long t;
  int f, n;

  start ();
  mvaddch (4, 4, '*');
  fake_str (0, "a");
  t = fake_now;
  f = n_flush;
  n = fake_out_len;
  vt_step ();
  CHECK (fake_now - t >= 9 && fake_now - t <= 11 && n_flush == f + 1 && fake_out_len == n && n_getb == 0);
  CHECK (getch () == 'a');
  fake_hang_at = fake_now;
  getch ();
  CHECK (vt_dead () == VT_HANGUP);
  t = fake_now;
  f = n_flush;
  vt_step ();
  CHECK (fake_now - t <= 1 && n_flush == f);
}

static void
bell (void)
{
  vt_bell ();
  CHECK (fake_out_len == 0);
  start ();
  vt_bell ();
  CHECK (fake_out_len == 1 && fake_out[0] == 7);
  fake_out_len = 0;
  vt_puts ("x");                /* 画面を使っている間は出さない */
  CHECK (fake_out_len == 0);
}

static void
puts_text (void)
{
  static char big[3001];

  vt_puts ("\n\x8a\xbf\r\nz");
  CHECK (fake_out_len == 7 && memcmp (fake_out, "\r\n\x8a\xbf\r\nz", 7) == 0);
  memset (big, 'x', 3000);
  fake_out_len = 0;
  vt_puts (big);
  CHECK (fake_out_len == 3000);
}

int
main (void)
{
  static const int gaps[] = { 0, 1, 20 };
  static const char *const parts[] = {
    "", "\033", "\033[", "\033[1", "\033[[", "\033O", "\x83", "\r", "\r\n", "\x83Q\x83"
  };
  unsigned i, g;

  for (g = 0; g < 3; g++)
    {
      cur_gap = gaps[g];
      cur_text = 0;
      for (i = 0; i < sizeof (game) / sizeof (game[0]); i++)
        {
          cur = &game[i];
          run_case ("game key", key_case);
        }
      cur_text = 1;
      for (i = 0; i < sizeof (text) / sizeof (text[0]); i++)
        {
          cur = &text[i];
          run_case ("text key", key_case);
        }
    }
  for (cur_text = 0; cur_text < 2; cur_text++)
    for (i = 0; i < sizeof (parts) / sizeof (parts[0]); i++)
      {
        cur_part = parts[i];
        run_case ("hang after part", hang_after_part);
      }
#define RUN(f) run_case (#f, f)
  RUN (slow_escape);
  RUN (long_seq);
  RUN (mode_change);
  RUN (getch_draws);
  RUN (hang_noise);
  RUN (hang_noise_text);
  RUN (hang_quiet);
  RUN (hang_quiet_text);
  RUN (idle_limit);
  RUN (end_twice);
  RUN (end_after_idle);
  RUN (end_after_hangup);
  RUN (end_idle_hangup);
  RUN (end_finds_hangup);
  RUN (small_and_back);
  RUN (small_draws_nothing);
  RUN (resize_delay);
  RUN (wiggle);
  RUN (late_size);
  RUN (small_in_text);
  RUN (small_in_seq);
  RUN (small_hang_noise);
  RUN (small_hang_quiet);
  for (i = 0; i < 6; i++)
    {
      static const int sizes[6][2] = { { 1, 1 }, { 1, 24 }, { 79, 24 }, { 80, 23 }, { 200, 1 }, { 31, 60 } };

      idle_cols = sizes[i][0];
      idle_rows = sizes[i][1];
      RUN (small_idle);
    }
  RUN (resize_after_dead);
  RUN (resize_then_end);
  RUN (wiggle_then_end);
  RUN (no_telnet);
  RUN (narrow);
  RUN (low);
  RUN (half_size);
  RUN (size_ok);
  RUN (exit_closes);
  RUN (sleep_keeps_keys);
  RUN (step_waits);
  RUN (bell);
  RUN (puts_text);
  return finish ("t_key");
}
