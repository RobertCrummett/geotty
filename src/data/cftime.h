/* cftime.h -- what "days since 1800-01-01" means as a date.
 *
 * Written from chapter 4.4 of the CF Metadata Conventions 1.11 and from
 * UDUNITS' names for the units of time.
 */
#ifndef GTY_CFTIME_H
#define GTY_CFTIME_H

#include <stddef.h>

/* Whether `units` is a unit of time and a moment to count from. */
int gty_cf_is_time(const char *units);

/* `v` of `units` in `calendar` ("" for the usual one) as "2001-01-01", or as
   "2001-01-01T06:30" when it is not midnight, with seconds when there are
   any.  `eps` is how far `v` may be from what was meant, for a number that
   was kept as a float32.  Returns 0 and leaves `out` alone when the units,
   the calendar or the date is not one this understands. */
int gty_cf_time(double v, double eps, const char *units, const char *calendar,
                char *out, size_t outsz);

#endif /* GTY_CFTIME_H */
