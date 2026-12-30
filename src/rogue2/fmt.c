/*
 * fmt.c -- telnet: sprintf の代わり (書式の決まりは fmt.h)
 */
#include <stdarg.h>
#include <string.h>

#include "rogue.h"
#include "machdep.h"
#include "fmt.h"

/* 大きさ size の buf に入る長さを返す。漢字を割らない */
static int
fit(const char *s, int size)
{
    int i = 0, w;

    while (s[i]) {
	w = (md_iskanji(s[i]) && s[i + 1]) ? 2 : 1;
	if (i + w >= size) {
	    break;
	}
	i += w;
    }
    return i;
}

void
str_copy(char *buf, int size, const char *s)
{
    int n;

    if (size <= 0) {
	return;
    }
    n = fit(s, size);
    memmove(buf, s, n);
    buf[n] = '\0';
}

void
str_cat(char *buf, int size, const char *s)
{
    int n = strlen(buf);

    str_copy(buf + n, size - n, s);
}

/* 大きさ size の buf の n 文字目に c を書く。次の位置を返す */
static int
put(char *buf, int size, int n, int c)
{
    if (n < size - 1) {
	buf[n] = c;
    }
    return n + 1;
}

static int
format(char *buf, int size, const char *fmt, va_list ap)
{
    int n = 0, width, left, zero, is_long, len, neg, i;
    unsigned long u;
    long v;
    const char *s;
    char num[24];

    if (size <= 0) {
	return 0;
    }
    for (; *fmt; fmt++) {
	if (md_iskanji(*fmt) && fmt[1]) {	/* 2 バイト目に % は来ないが、念のため */
	    n = put(buf, size, n, *fmt++);
	    n = put(buf, size, n, *fmt);
	    continue;
	}
	if (*fmt != '%') {
	    n = put(buf, size, n, *fmt);
	    continue;
	}
	fmt++;
	left = zero = is_long = width = 0;
	for (; *fmt == '-' || *fmt == '0'; fmt++) {
	    if (*fmt == '-') {
		left = 1;
	    } else {
		zero = 1;
	    }
	}
	if (*fmt == '*') {
	    width = va_arg(ap, int);
	    if (width < 0) {
		left = 1;
		width = -width;
	    }
	    fmt++;
	} else {
	    while (*fmt >= '0' && *fmt <= '9') {
		if (width < 1000) {
		    width = width * 10 + (*fmt - '0');
		}
		fmt++;
	    }
	}
	if (*fmt == 'l') {
	    is_long = 1;
	    fmt++;
	}
	neg = 0;
	switch (*fmt) {
	case 'd':
	    v = is_long ? va_arg(ap, long) : va_arg(ap, int);
	    neg = (v < 0);
	    u = neg ? 0UL - (unsigned long) v : (unsigned long) v;
	    i = sizeof(num) - 1;
	    num[i] = '\0';
	    do {
		num[--i] = '0' + (int) (u % 10);
	    } while ((u /= 10) != 0);
	    if (neg && !(zero && !left)) {
		num[--i] = '-';
		neg = 0;
	    }
	    s = &num[i];
	    break;
	case 's':
	    s = va_arg(ap, const char *);
	    if (s == NULL) {
		s = "";
	    }
	    zero = 0;
	    break;
	case 'c':
	    num[0] = va_arg(ap, int);
	    num[1] = '\0';
	    s = num;
	    zero = 0;
	    break;
	case '%':
	    s = "%";
	    zero = 0;
	    break;
	default:
	    /* 知らない書式。引数の形が分からないので、ここで打ち切る */
	    goto done;
	}
	len = strlen(s) + neg;
	if (neg) {
	    n = put(buf, size, n, '-');
	}
	if (!left) {
	    for (; width > len; width--) {
		n = put(buf, size, n, zero ? '0' : ' ');
	    }
	}
	for (; *s; s++) {
	    n = put(buf, size, n, *s);
	}
	for (; width > len; width--) {
	    n = put(buf, size, n, ' ');
	}
    }
  done:
    if (n < size) {
	buf[n] = '\0';
    } else {
	/* あふれた。最後が漢字の 1 バイト目だけなら落とす */
	buf[size - 1] = '\0';
	for (i = 0; buf[i]; i++) {
	    if (md_iskanji(buf[i])) {
		if (!buf[i + 1]) {
		    buf[i] = '\0';
		    break;
		}
		i++;
	    }
	}
	n = i;
    }
    return n;
}

int
fmt_n(char *buf, int size, const char *fmt, ...)
{
    va_list ap;
    int n;

    va_start(ap, fmt);
    n = format(buf, size, fmt, ap);
    va_end(ap);
    return n;
}

int
fmt_cat(char *buf, int size, const char *fmt, ...)
{
    va_list ap;
    int n = strlen(buf);

    va_start(ap, fmt);
    n += format(buf + n, size - n, fmt, ap);
    va_end(ap);
    return n;
}
