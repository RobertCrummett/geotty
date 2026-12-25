#include "data/cftime.h"

#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* What the calendar attribute says.  `standard`, which is also what is meant
   when nothing is said, is the Julian calendar up to 4 October 1582 and the
   Gregorian from the next day, the 15th: NCEP's climatologies count hours
   from 1800 back to year 1 and are two days out without it. */
typedef enum { STANDARD, PROLEPTIC, JULIAN, NOLEAP, ALLLEAP, DAYS360 } calendar;

static int same(const char *s, size_t n, const char *word)
{
    size_t i;

    for (i = 0; i < n; i++)
        if (!word[i] || tolower((unsigned char)s[i]) != word[i]) return 0;
    return !word[n];
}

static int find_calendar(const char *s, calendar *c)
{
    static const struct { const char *name; calendar c; } C[] = {
        { "", STANDARD }, { "standard", STANDARD }, { "gregorian", STANDARD },
        { "proleptic_gregorian", PROLEPTIC }, { "julian", JULIAN },
        { "noleap", NOLEAP }, { "365_day", NOLEAP }, { "all_leap", ALLLEAP },
        { "366_day", ALLLEAP }, { "360_day", DAYS360 },
        /* As the climate library at Columbia writes them. */
        { "365", NOLEAP }, { "366", ALLLEAP }, { "360", DAYS360 }
    };
    size_t i;

    for (i = 0; i < sizeof C / sizeof C[0]; i++)
        if (same(s, strlen(s), C[i].name)) { *c = C[i].c; return 1; }
    return 0;
}

static int leap(calendar c, int64_t y)
{
    if (c == NOLEAP)  return 0;
    if (c == ALLLEAP) return 1;
    if (y % 4 != 0)   return 0;
    return c == JULIAN || (c == STANDARD && y <= 1582) || y % 100 != 0 ||
           y % 400 == 0;
}

static int month_days(calendar c, int64_t y, int m)
{
    static const char N[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };

    if (c == DAYS360) return 30;
    return N[m - 1] + (m == 2 && leap(c, y));
}

static int64_t floor_div(int64_t a, int64_t b)
{
    return a / b - (a % b < 0);
}

/* A day as a number, one more for each day later.  Where they start from
   differs between calendars and is nobody's business. */
static int64_t day_number(calendar c, int64_t y, int m, int d)
{
    int64_t a = m > 2 ? y : y - 1, n;     /* a year that ends in February,
                                             so that the odd day is its last */

    if (c == DAYS360) return 360 * y + 30 * (m - 1) + d;
    n = (153 * ((m + 9) % 12) + 2) / 5 + d + 365 * a;
    if (c == NOLEAP)  return n;
    if (c == ALLLEAP) return n + a;
    n += floor_div(a, 4);
    if (c == JULIAN || (c == STANDARD && (y < 1582 || (y == 1582 &&
                        (m < 10 || (m == 10 && d < 15))))))
        return n - 2;
    return n - floor_div(a, 100) + floor_div(a, 400);
}

/* And back: the last month that starts no later. */
static void date_of(calendar c, int64_t n, int64_t *y, int *m, int *d)
{
    int64_t left;

    *y = (int64_t)floor((double)n / (c == DAYS360 ? 360.0 : c == NOLEAP ? 365.0
                                     : c == ALLLEAP ? 366.0 : 365.25)) - 2;
    while (day_number(c, *y + 1, 1, 1) <= n) ++*y;
    for (*m = 12; *m > 1 && day_number(c, *y, *m, 1) > n; --*m) {}
    left = n - day_number(c, *y, *m, 1);
    *d = (int)left + 1;
    /* The ten days that never were. */
    if (c == STANDARD && *y == 1582 && *m == 10 && *d > 4) *d += 10;
}

typedef struct {
    double  second;                        /* seconds in a unit, or 0        */
    int     months;                        /* months in one, or 0            */
    int64_t y;
    int     m, d;
    double  at;                            /* seconds into that day, in the
                                              zone the numbers are in        */
} since;

/* A number of at most `most` digits, the last of which is not before another. */
static int digits(const char **p, int most, int *out)
{
    int n = 0, v = 0;

    while (n < most && isdigit((unsigned char)**p)) {
        v = v * 10 + (*(*p)++ - '0');
        n++;
    }
    *out = v;
    return n > 0 && !isdigit((unsigned char)**p);
}

/* "6:00", "-06:00", "+0530" or "3", in seconds. */
static int read_zone(const char *p, double *out)
{
    int sign = *p == '-' ? -1 : 1, h, m = 0;

    if (*p == '+' || *p == '-') p++;
    if (!digits(&p, 4, &h)) return 0;
    if (h > 99) { m = h % 100; h /= 100; }
    else if (*p == ':') { p++; if (!digits(&p, 2, &m)) return 0; }
    if (*p || h > 14 || m > 59) return 0;
    *out = sign * (h * 3600.0 + m * 60.0);
    return 1;
}

static int read_units(const char *u, since *s)
{
    static const struct { const char *name; double second; int months; } U[] = {
        { "days", 86400, 0 },  { "day", 86400, 0 },  { "d", 86400, 0 },
        { "hours", 3600, 0 },  { "hour", 3600, 0 },  { "hr", 3600, 0 },
        { "hrs", 3600, 0 },    { "h", 3600, 0 },
        { "minutes", 60, 0 },  { "minute", 60, 0 },  { "min", 60, 0 },
        { "mins", 60, 0 },
        { "seconds", 1, 0 },   { "second", 1, 0 },   { "sec", 1, 0 },
        { "secs", 1, 0 },      { "s", 1, 0 },
        { "milliseconds", 1e-3, 0 }, { "millisecond", 1e-3, 0 },
        { "msec", 1e-3, 0 },   { "msecs", 1e-3, 0 }, { "ms", 1e-3, 0 },
        { "microseconds", 1e-6, 0 }, { "microsecond", 1e-6, 0 },
        { "nanoseconds", 1e-9, 0 },
        { "weeks", 604800, 0 }, { "week", 604800, 0 },
        { "months", 0, 1 },    { "month", 0, 1 },
        { "years", 0, 12 },    { "year", 0, 12 },    { "yr", 0, 12 },
        { "yrs", 0, 12 }
    };
    const char *p = u + strspn(u, " "), *e;
    size_t      n = strcspn(p, " "), i;
    int         y, k, neg = 0;
    double      sec = 0.0, zone = 0.0;

    memset(s, 0, sizeof *s);
    for (i = 0; i < sizeof U / sizeof U[0]; i++)
        if (same(p, n, U[i].name)) break;
    if (i == sizeof U / sizeof U[0]) return 0;
    s->second = U[i].second;
    s->months = U[i].months;
    p += n;
    p += strspn(p, " ");
    if (!same(p, strcspn(p, " "), "since")) return 0;
    p += 5;
    p += strspn(p, " ");

    if (*p == '-') { neg = 1; p++; }
    if (!digits(&p, 6, &y) || *p++ != '-' || !digits(&p, 2, &s->m) ||
        *p++ != '-' || !digits(&p, 2, &s->d))
        return 0;
    s->y = neg ? -y : y;

    p += *p == 'T' || *p == 't' ? 1 : (int)strspn(p, " ");
    if (isdigit((unsigned char)*p)) {
        int h;

        if (!digits(&p, 2, &h) || h > 24) return 0;
        s->at = h * 3600.0;
        if (*p == ':') {
            p++;
            if (!digits(&p, 2, &k) || k > 59) return 0;
            s->at += k * 60.0;
            if (*p == ':') {
                double by = 1.0;

                p++;
                if (!digits(&p, 2, &k) || k > 60) return 0;
                sec = k;
                if (*p == '.')
                    for (p++; isdigit((unsigned char)*p); p++)
                        sec += (*p - '0') * (by /= 10.0);
            }
        }
    }
    p += strspn(p, " ");
    e = p + strlen(p);
    while (e > p && e[-1] == ' ') e--;
    n = (size_t)(e - p);
    if (n && !same(p, n, "z") && !same(p, n, "utc") && !same(p, n, "gmt")) {
        char z[8];

        if (n >= sizeof z) return 0;
        memcpy(z, p, n);
        z[n] = 0;
        if (!read_zone(z, &zone)) return 0;
    }
    s->at += sec - zone;
    return 1;
}

int gty_cf_is_time(const char *units)
{
    since s;

    return read_units(units, &s);
}

int gty_cf_time(double v, double eps, const char *units, const char *cal,
                char *out, size_t outsz)
{
    since    s;
    calendar c;
    int64_t  y, day;
    int      m, d, ms, at, step;
    double   whole, sec, tol;
    char     t[48] = "";
    int      k = 0;

    if (!read_units(units, &s) || !find_calendar(cal, &c)) return 0;
    if (s.m < 1 || s.m > 12 || s.d < 1 || s.d > month_days(c, s.y, s.m)) return 0;
    if (!isfinite(v) || fabs(v) > 1e19) return 0;

    /* UDUNITS makes a month a twelfth of 365.2422 days, which puts "1 month
       since January" on the 31st at half past ten and is what nobody who
       wrote a month meant.  So here months are the calendar's: a whole
       number of them is counted off, and part of one is left as the number
       it was -- except where every month is thirty days and there is no
       question. */
    if (s.months && c == DAYS360) {
        s.second = s.months * 30 * 86400.0;
    } else if (s.months) {
        int64_t n;

        if (v != floor(v) || fabs(v) > 1e6) return 0;
        n   = s.y * 12 + s.m - 1 + (int64_t)v * s.months;
        s.y = floor_div(n, 12);
        s.m = (int)(n - 12 * s.y) + 1;
        if (s.d > month_days(c, s.y, s.m)) return 0;
        v = 0.0;
        s.second = 86400.0;
    }

    /* The days apart from the rest, so that a microsecond this year is not
       lost under the seconds since the year 1. */
    whole = floor(v * (s.second / 86400.0));
    if (fabs(whole) > 1e9) return 0;
    sec = (v - whole * (86400.0 / s.second)) * s.second + s.at;
    whole += floor(sec / 86400.0);
    sec   -= floor(sec / 86400.0) * 86400.0;

    /* A time in days or hours is seldom a whole number of seconds once it
       has been written down, and one kept as a float32 is minutes out.  The
       roundest time it could have been is taken for the one that was. */
    tol = (fabs(v) * 4.5e-16 + eps) * s.second + 2e-3;
    for (step = 3600; step >= 1; step /= 60) {
        double nearest = floor(sec / step + 0.5) * step;

        if (fabs(sec - nearest) <= tol) { sec = nearest; break; }
    }
    if (sec >= 86400.0) { sec -= 86400.0; whole += 1.0; }
    at = (int)sec;
    ms = (int)((sec - at) * 1000.0 + 0.5);
    day = day_number(c, s.y, s.m, s.d) + (int64_t)whole;
    date_of(c, day, &y, &m, &d);

    /* Before year 1 there are two ways of counting and the file does not
       say which.  A file that itself counts from a year 0, as climatologies
       do, has said. */
    if (y > 999999 || y < 0 || (y == 0 && s.y != 0)) return 0;
    if (at || ms) k = snprintf(t, sizeof t, "T%02d:%02d", at / 3600, at / 60 % 60);
    if (at % 60 || ms) k += snprintf(t + k, sizeof t - (size_t)k, ":%02d", at % 60);
    if (ms) snprintf(t + k, sizeof t - (size_t)k, ".%03d", ms);
    snprintf(out, outsz, "%04lld-%02d-%02d%s", (long long)y, m, d, t);
    return 1;
}
