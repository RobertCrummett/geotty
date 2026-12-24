/* pcheck -- forward and inverse for one PROJ string, for comparison with
   cs2cs.  A scratch harness, not part of the program. */
#include "geo/proj.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv)
{
    gty_proj p;
    double  lon, lat, x, y, blon, blat;

    if (argc < 4) {
        fprintf(stderr, "usage: pcheck \"+proj=...\" LON LAT\n");
        return 2;
    }
    if (gty_proj_from_proj4(&p, argv[1], NULL) != 0) {
        printf("UNSUPPORTED\n");
        return 1;
    }
    lon = atof(argv[2]);
    lat = atof(argv[3]);
    if (gty_proj_from_lonlat(&p, lon, lat, &x, &y) != 0) {
        printf("FORWARD-FAILED\n");
        return 1;
    }
    if (gty_proj_to_lonlat(&p, x, y, &blon, &blat) != 0) {
        printf("%.6f %.6f INVERSE-FAILED\n", x, y);
        return 1;
    }
    printf("%.6f %.6f %.9f %.9f\n", x, y, blon, blat);
    return 0;
}
