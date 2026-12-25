/* sqlite.h -- the tables of an SQLite 3 database file, read and nothing else.
 *
 * Not SQL.  There is no query here, no index, no join and no write: a table
 * is found by name, its columns are named, and its rows are walked in rowid
 * order.  That is all a GeoPackage asks of the container it lives in, and it
 * is a few hundred lines where the library is a hundred and fifty thousand.
 *
 * Written from the published description of the file, "Database File Format"
 * (sqlite.org/fileformat2.html): sections 1.3 the header, 1.5 the table
 * b-tree and its overflow chains, 2.1 the record, 2.6 the schema table, and
 * 4 the write-ahead log.
 */
#ifndef GTY_SQLITE_H
#define GTY_SQLITE_H

#include <stddef.h>
#include <stdint.h>

typedef struct gty_sqlite gty_sqlite;

enum { GTY_SQ_NULL, GTY_SQ_INT, GTY_SQ_REAL, GTY_SQ_TEXT, GTY_SQ_BLOB };

typedef struct {
    int            type;
    int64_t        i;           /* GTY_SQ_INT  */
    double         d;           /* GTY_SQ_REAL, and GTY_SQ_INT as a double */
    const uint8_t *p;           /* text and blobs: inside the row, not */
    size_t         n;           /* terminated, gone when the callback returns */
} gty_sqvalue;

typedef struct {
    char   name[128];
    char   type[24];            /* first word of the declared type, in capitals */
    int    rowid;               /* INTEGER PRIMARY KEY: the value is the rowid */
    int    stored;              /* 0 for a generated column the row leaves out */
    double def;                 /* a numeric DEFAULT, or NaN */
} gty_sqcolumn;

typedef struct {
    gty_sqcolumn *col;
    int           ncol;
    int64_t       root;         /* 0 for a view, which has no rows of its own */
    int           without_rowid;
} gty_sqtable;

/* A row: the values of the table's columns, in the table's order.  Return
   nonzero to stop the scan. */
typedef int (*gty_sqrow)(void *ctx, int64_t rowid, const gty_sqvalue *v);

/* Opens a database, and its write-ahead log when it has one.  On failure
   returns NULL with the reason in err, without the file's name. */
gty_sqlite *gty_sqlite_open(const char *path, char *err, int errsz);
void        gty_sqlite_close(gty_sqlite *db);

/* The table or view of this name, ASCII case ignored as SQLite does.
   Returns 0, or -1 when there is none or its definition cannot be parsed. */
int  gty_sqlite_table(gty_sqlite *db, const char *name, gty_sqtable *t);
void gty_sqlite_table_free(gty_sqtable *t);
int  gty_sqlite_column(const gty_sqtable *t, const char *name);

/* Every row of a table.  Returns -1 when the first page is not a table.  A
   damaged page further in is passed over and counted, because the rows on
   the sound ones are real. */
int  gty_sqlite_scan(gty_sqlite *db, const gty_sqtable *t, gty_sqrow fn,
                     void *ctx);

/* Pages the last scan could not use, or not all of. */
int64_t gty_sqlite_damaged(const gty_sqlite *db);
/* Pages the header counts and the file does not hold: one cut short. */
int64_t gty_sqlite_missing(const gty_sqlite *db);
/* Pages taken from the write-ahead log instead of the database. */
int64_t gty_sqlite_wal_pages(const gty_sqlite *db);

/* 1 when the two names are the same to SQLite. */
int  gty_sqlite_same(const char *a, const char *b);

#endif /* GTY_SQLITE_H */
