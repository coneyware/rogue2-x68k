/* fake_tty.c -- fake_tty.h を参照 */
#define _DEFAULT_SOURCE
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include "../tty_io.h"
#include "fake_tty.h"

long fake_now = 1000;
int fake_open_rc, fake_cols = 80, fake_rows = 24;
long fake_hang_at = -1;
int fake_hang_mode;
const char *fake_endless;
int fake_endless_len;
void (*fake_idle) (void);
void (*fake_sized) (int cols, int rows);
int n_open, n_getb, n_hangup, n_flush, n_write;
static int close_here;
int *n_close = &close_here;
char *fake_out;
long fake_out_len;
static long out_cap;

#define IN_MAX 65536
static unsigned char in_byte[IN_MAX];
static long in_time[IN_MAX];
static int in_head, in_tail;
static long noise_pos;
static int ticks_only;

void
fake_bytes (long delay, const char *s, int len)
{
  long t = in_tail > in_head && in_time[in_tail - 1] > fake_now ? in_time[in_tail - 1] : fake_now;

  if (in_head == in_tail)
    in_head = in_tail = 0;
  while (len-- > 0)
    {
      if (in_tail >= IN_MAX)
        {
          say ("fake_tty: script too long\n");
          _exit (2);
        }
      in_time[in_tail] = t + delay;
      in_byte[in_tail++] = (unsigned char) *s++;
    }
}

void
fake_str (long delay, const char *s)
{
  fake_bytes (delay, s, (int) strlen (s));
}

int
fake_left (void)
{
  return in_tail - in_head;
}

#define SIZE_MAX_N 256
static struct { long at; int cols, rows; } sizes[SIZE_MAX_N];
static int n_sizes, size_next;
static int seen_cols, seen_rows;        /* 本物が TST から控えた値にあたる */
static unsigned long seen_news = 1;     /* 同じく、大きさの知らせを受けた回数 */

void
fake_resize (long delay, int cols, int rows)
{
  if (size_next == n_sizes)
    size_next = n_sizes = 0;
  if (n_sizes >= SIZE_MAX_N)
    {
      say ("fake_tty: too many sizes\n");
      _exit (2);
    }
  sizes[n_sizes].at = fake_now + delay;
  sizes[n_sizes].cols = cols;
  sizes[n_sizes++].rows = rows;
}

static void
see_size (void)
{
  for (; size_next < n_sizes && sizes[size_next].at <= fake_now; size_next++)
    {
      fake_cols = sizes[size_next].cols;
      fake_rows = sizes[size_next].rows;
      seen_news++;
      if (fake_sized)
        fake_sized (fake_cols, fake_rows);
    }
  /* 本物の keep_size と同じく、片方だけ 0 なら両方 0 */
  seen_cols = fake_cols >= 1 && fake_rows >= 1 ? fake_cols : 0;
  seen_rows = fake_cols >= 1 && fake_rows >= 1 ? fake_rows : 0;
}

unsigned long
tty_size (int *cols, int *rows)
{
  *cols = seen_cols;
  *rows = seen_rows;
  return seen_news;
}

static int
hung (void)
{
  return fake_hang_at >= 0 && fake_now >= fake_hang_at;
}

int
tty_open (int *cols, int *rows)
{
  n_open++;
  see_size ();
  tty_size (cols, rows);
  return fake_open_rc;
}

void
tty_close (void)
{
  ++*n_close;
}

void
tty_write (const char *buf, int len)
{
  n_write++;
  if (fake_out_len + len > out_cap)
    {
      out_cap = (fake_out_len + len) * 2;
      fake_out = realloc (fake_out, (size_t) out_cap);
    }
  memcpy (fake_out + fake_out_len, buf, (size_t) len);
  fake_out_len += len;
}

void
tty_flush (void)
{
  n_flush++;
}

int
tty_getb (void)
{
  static const char noise[] = "\rexit\r";

  n_getb++;
  ticks_only = 0;
  if (in_head < in_tail && in_time[in_head] <= fake_now)
    return in_byte[in_head++];
  if (hung () && fake_hang_mode == HANG_NOISE)
    return noise[noise_pos++ % 6];
  if (in_head == in_tail && fake_endless)
    return (unsigned char) fake_endless[noise_pos++ % fake_endless_len];
  fake_now++;
  if (fake_idle)
    fake_idle ();
  return TTY_NONE;
}

int
tty_hangup (void)
{
  n_hangup++;
  if (hung ())
    return 1;
  see_size ();
  return 0;
}

long
tty_ticks (void)
{
  if (++ticks_only > 50)
    {
      ticks_only = 0;
      fake_now++;
    }
  return fake_now;
}

/* ---- 試験の道具 ---- */

static int in_case, case_fails, cases, bad_cases;

void
say (const char *s)
{
  if (write (2, s, strlen (s)) < 0)
    _exit (2);
}

void
say_num (const char *s, long n)
{
  char b[24];
  int i = 23, neg = n < 0;

  if (neg)
    n = -n;
  b[i] = 0;
  do
    b[--i] = (char) ('0' + n % 10);
  while ((n /= 10) > 0);
  if (neg)
    b[--i] = '-';
  say (s);
  say (b + i);
}

void
check_at (int ok, const char *what, const char *file, int line)
{
  if (ok)
    return;
  case_fails++;
  say ("  NG ");
  say (file);
  say_num (":", line);
  say (": ");
  say (what);
  say ("\n");
}

void
run_case (const char *name, void (*fn) (void))
{
  int st;
  pid_t pid;

  cases++;
  pid = fork ();
  if (pid == 0)
    {
      in_case = 1;
      alarm (20);               /* 抜けられない待ちがあれば、ここで落ちる */
      fn ();
      _exit (case_fails ? 1 : 0);
    }
  if (pid < 0 || waitpid (pid, &st, 0) != pid)
    _exit (2);
  if (!WIFEXITED (st) || WEXITSTATUS (st) != 0)
    {
      bad_cases++;
      say ("NG ");
      say (name);
      if (WIFSIGNALED (st))
        say_num (" signal ", WTERMSIG (st));
      say ("\n");
    }
}

int
finish (const char *name)
{
  if (cases > 0)
    {
      say (name);
      say_num (": ", cases);
      say_num (" cases, ", bad_cases);
      say (" failed\n");
    }
  return bad_cases || case_fails;
}
