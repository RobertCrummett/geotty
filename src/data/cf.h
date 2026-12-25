/* cf.h -- what a file of named arrays means as a map.
 *
 * NetCDF classic and HDF5 have nothing in common as bytes and everything in
 * common as contents: dimensions, variables laid over them, attributes, and
 * the CF and COARDS conventions that say which variable is a longitude.  So
 * each of the two readers fills in the small model below and stops there,
 * and cf.c -- one copy of it -- decides which variables are pictures, where
 * they are, and what their numbers are worth.
 *
 * Written from the CF Metadata Conventions 1.11, the COARDS conventions, and
 * GMT's description of the grids it writes, the one-dimensional layout it
 * used before COARDS included.
 */
#ifndef GTY_CF_H
#define GTY_CF_H

#include <stdint.h>

#include "data/raster.h"
#include "platform/platform.h"

typedef enum {
    GTY_NC_NONE = 0,
    GTY_NC_I8,  GTY_NC_U8,
    GTY_NC_I16, GTY_NC_U16,
    GTY_NC_I32, GTY_NC_U32,
    GTY_NC_I64, GTY_NC_U64,
    GTY_NC_F32, GTY_NC_F64,
    GTY_NC_CHAR
} gty_nc_type;

/* Eight is twice what anything on a map has been seen to need: time, level,
   an ensemble member, and the two that are drawn.  A variable with more is
   named and refused by the reader that met it. */
#define GTY_NC_MAXDIMS 8

/* How much of an attribute is kept.  What was cut says so: a projection is
   read out of a long one, and half of a projection is not one. */
#define GTY_NC_MAXNUMS 256
#define GTY_NC_MAXTEXT 65536

typedef struct {
    char       *name;
    gty_nc_type type;
    int         n;                          /* how many numbers are kept    */
    int64_t     total;                      /* and how many there were      */
    double     *num;
    char       *text;                       /* NULL unless it is text       */
    int         cut;                        /* only the start of the text   */
    uint32_t    order;                      /* among its fellows, where the
                                               file gives them in another   */
} gty_nc_att;

typedef struct {
    char   *name;
    int64_t len;
    int     coord;                          /* variable giving its positions,
                                               or -1                        */
} gty_nc_dim;

typedef struct {
    char       *name;
    gty_nc_type type;
    int         ndims;
    int         dim[GTY_NC_MAXDIMS];        /* slowest first                */
    int         natts;
    gty_nc_att *att;
    /* Why its samples cannot be had, or "" when they can.  A file of ten
       variables is worth opening for the nine. */
    char        why[128];
    /* How they are kept, for :info, where that varies: ", chunks 64x64". */
    char        stored[80];
    /* What it says, where it is text and there is little of it, and what it
       is when it is neither text nor numbers: "records".  Both NULL as a
       rule.  `said` is the model's to free. */
    char       *said;
    const char *what;
    /* Bytes that have to be unpacked to have one sample, for a caller that
       wants a few of many variables. */
    uint32_t    lump;
    void       *priv;                       /* the reader's; it frees it    */
} gty_nc_var;

typedef struct gty_nc gty_nc;
struct gty_nc {
    gty_file   *f;
    char        kind[64];                   /* "NetCDF classic (CDF-1)"     */
    int         netcdf;                     /* netCDF's default fills apply */
    int         ndims, nvars;
    gty_nc_dim *dim;
    gty_nc_var *var;
    /* The file's own attributes and its groups', the second kind with the
       path of the group before the name: "what/date". */
    int         natts;
    gty_nc_att *att;
    void       *priv;
    /* A box of one variable, as stored, as doubles, last dimension fastest.
       Called from several threads at once.  Returns 0 on success. */
    int       (*read)(gty_nc *nc, const gty_nc_var *v, const int64_t *start,
                      const int64_t *count, double *dst);
    void      (*close)(gty_nc *nc);         /* frees priv, and each var's   */
};

int gty_nc_type_size(gty_nc_type t);

/* `n` samples of type `t`, `stride` bytes apart, as doubles. */
void gty_nc_decode(gty_nc_type t, int big, const uint8_t *src, size_t stride,
                   int64_t n, double *dst);

/* A box of an array laid out in the file with nothing between its samples but
   other samples: `step` is the bytes from one index to the next along each
   dimension, and `at` where index zero of all of them is.  The caller has
   checked that the box is inside the array. */
int gty_nc_read_box(gty_file *f, uint64_t at, gty_nc_type type, int big, int nd,
                    const uint64_t *step, const int64_t *start,
                    const int64_t *count, double *dst);

const gty_nc_att *gty_nc_find_att(const gty_nc_var *v, const char *name);

void gty_nc_free_atts(gty_nc_att *a, int n);

/* Frees the model and closes its file. */
void gty_nc_free(gty_nc *nc);

/* Makes a raster of it, or says why not.  Owns `nc` from here on, whichever
   way it goes. */
gty_raster *gty_cf_open(gty_nc *nc, const char *path, char *err, int errsz);

#endif /* GTY_CF_H */
