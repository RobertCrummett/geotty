/* words.c -- one short answer to a word.
 *
 * A topic is about a part of the program and has a name somebody chose.  A
 * reader has a word: the extension of the file in front of them, or what
 * their last program called the thing.  Until these existed `:h shapefile`
 * answered `"shapefile" is in 3 topics`, one of them three hundred lines
 * long, which is a search result and not an answer.
 *
 * What an entry is, and tools/wordcheck.py holds it to most of this:
 *
 *   - it fits a screen: what the thing is, something to type, and the one or
 *     two facts that surprise people.  Reasons and measurements are in docs/.
 *   - it answers to the extension, the format's names, and what other
 *     programs call it.
 *   - it ends by pointing at a topic when there is more.
 *
 * An entry is not in the index, which is a list of things to read.  :h words
 * lists them, and :info names the one for the file that is open.
 */
#include "app/help.h"

static const gty_help_word WORDS[] = {
{{"tiff", 2, "TIFF, BigTIFF and GeoTIFF: .tif",
"The usual container for a grid or an image.  Tiled or in strips, either\n"
"byte order, integers to 64 bits and floats, uncompressed or Deflate,\n"
"LZW, PackBits, JPEG, ZSTD or LERC.\n"
"\n"
"    geotty survey.tif\n"
"    :band 2                      another band, when there are several\n"
"\n"
"A cloud-optimized GeoTIFF is one with overviews inside; it opens the\n"
"same way from disk, and not from a URL.  A large file without overviews\n"
"is slow zoomed out  (:h overview).\n"
"\n"
"A palette or YCbCr image, and WebP or JPEG 2000 inside a TIFF, are\n"
"refused with the command that converts them.\n"},
"geotiff tif gtiff bigtiff cog"},

{{"gty", 2, "geotty's own grid: .gty",
"A fixed header, a table of levels and tiled samples, with nothing to\n"
"decode.  The test data is made of it.  Nothing else writes it, and\n"
"geotty does not convert to it.\n"
"\n"
"    geotty survey.gty\n"
"\n"
"mkraster, built beside geotty, makes them at any size.  The layout is\n"
"written down in docs/FORMAT.md.\n"},
"mkraster"},

{{"ers", 2, "ER Mapper: .ers and its data file",
"A text header, and beside it a file of bare samples with the same name\n"
"and no .ers.  Open the header; copy both.  Radiometric surveys often\n"
"come this way, a channel to a band, and :info gives the names.\n"
"\n"
"    geotty survey.ers\n"
"    :band thorium                a channel by name\n"
"\n"
"The same extension names an ER Mapper algorithm, which holds no samples\n"
"and is refused as what it is.  The format has no overviews, so a large\n"
"one is slow zoomed out  (:h overview).\n"},
"ermapper"},

{{"gdb", 2, "Geosoft database: .gdb",
"A survey before it was gridded: flight lines, and a channel for each\n"
"thing measured.  geotty averages the readings into cells to draw it, a\n"
"quick look and not a gridding to contour.  :info lists the channels and\n"
"the cell size.\n"
"\n"
"    geotty survey.gdb\n"
"    :band mag                    a channel by name, or part of one\n"
"\n"
"Array channels, a spectrum say, are left out.  An Esri file geodatabase\n"
"is also called .gdb, is a directory, and is not read  (:h convert).\n"
"\n"
"The format is not published.  docs/GDB.md says what is certain.\n"},
"montaj"},

{{"grd", 2, "Geosoft grid: .grd",
"A gridded survey, usually compressed.  The coordinate system is in the\n"
".gi beside it and the description in the .xml, so copy all three.\n"
"\n"
"    geotty survey.grd\n"
"\n"
"Three programs use this extension and geotty tells them apart by what is\n"
"inside: Geosoft's, Surfer's  (:h surfer),  and GMT's, which is NetCDF\n"
"(:h netcdf).\n"
"\n"
"Only grids of 4-byte floats are read; the others are refused by name.\n"
"docs/GRD.md says what is certain.\n"},
"ggf"},

{{"geosoft", 2, "Geosoft files: .gdb and .grd",
"A .gdb is a survey along its flight lines  (:h gdb),  and a .grd the\n"
"grid made from it  (:h grd).  Both are read directly.\n"
"\n"
"    geotty survey.gdb\n"
"    geotty survey.grd\n"
"\n"
"The .gi beside a file holds its coordinate system and the .xml its\n"
"description  (:h metadata).\n"},
"oasis"},

{{"netcdf", 2, "NetCDF: .nc, and GMT's .grd",
"Gridded variables with their coordinates, units and missing values:\n"
"weather, climate, ocean and satellite products.  Every kind is read,\n"
"NetCDF-4 included.  Each variable is a band, and so is each step of its\n"
"time or level.\n"
"\n"
"    geotty sst.nc\n"
"    :info                        their names\n"
"    :band NAME                   one of them; Ctrl-N the next\n"
"\n"
"Variables on another grid than the one shown are counted in :info.  A\n"
"satellite swath, whose positions are arrays, is drawn without\n"
"coordinates and :info says why.\n"},
"nc nc4 cdf"},

{{"hdf5", 2, "HDF5: .h5 and .he5",
"Arrays in named groups.  Those that share a shape are the bands of one\n"
"picture, named by group and variable.\n"
"\n"
"    geotty scene.h5\n"
"    :info                        their names\n"
"    :band NAME                   one of them; Ctrl-N the next\n"
"\n"
"It is placed on the ground only if it follows NetCDF's conventions;\n"
"plain HDF5 and HDF-EOS open without coordinates.  Deflate and shuffle\n"
"are read, and szip, LZF and Blosc refused with the command that repacks\n"
"them.  HDF4 is another format  (:h convert).\n"},
"h5 he5 hdf"},

{{"envi", 2, "ENVI: .hdr and its data file",
"A text header beside bare samples, one band or hundreds.  Open either\n"
"half; keep both.\n"
"\n"
"    geotty scene.hdr\n"
"    :band 40                     one band of many\n"
"\n"
"Band names, gains, nodata and the map position come from the header.\n"
"Complex samples and ENVI's own compression are refused.\n"
"\n"
"A .hdr may be Esri's instead  (:h esri).  geotty reads it and sees.\n"},
"hdr bsq bip hyperspectral"},

{{"esri", 2, "Esri grids: .asc, .flt and .bil",
"The ASCII grid is text: six lines of header and the numbers.  A .flt or\n"
"a .bil is bare samples with a .hdr beside it; open either half.\n"
"\n"
"    geotty dem.asc\n"
"    geotty dem.flt\n"
"\n"
"The coordinate system is in the .prj beside it, if anybody kept it\n"
"(:h prj).\n"
"\n"
"For points, lines and polygons see  :h shapefile.  A file geodatabase is\n"
"not read  (:h convert).\n"},
"bil flt asc aaigrid arcinfo gridfloat"},

{{"hgt", 2, "SRTM elevation tiles: .hgt",
"One degree of elevation in meters, 1201 or 3601 samples on a side.  The\n"
"file has no header.  Its place is its name, N37W122.hgt, so a renamed\n"
"tile opens without a position.\n"
"\n"
"    geotty N37W122.hgt\n"
"    :hillshade                   as shaded relief\n"
"\n"
"Several tiles are drawn together as layers  (:h layers).\n"},
"srtm"},

{{"surfer", 2, "Surfer grids: .grd",
"Golden Software's grids, version 6, version 7 and text.  Blanked cells\n"
"are nodata.\n"
"\n"
"    geotty surfer.grd\n"
"\n"
"Only a .prj beside it can say which coordinate system it is in.  Geosoft\n"
"uses the same extension  (:h grd);  the contents decide.\n"},
"dsaa dsbb dsrb golden"},

{{"shapefile", 2, "Shapefile: .shp",
"Points, lines or polygons.  The .dbf beside it holds the columns and the\n"
".prj the coordinate system, so copy all of them.\n"
"\n"
"    geotty flight.shp\n"
"    geotty --cmd \"band 2\" flight.shp\n"
"\n"
"A numeric column is a band: it colors the shapes.  Point at a shape and\n"
"the status line gives its text columns  (:h feature).  A polygon is\n"
"drawn as its outline.\n"},
"shp dbf shx"},

{{"geopackage", 2, "GeoPackage: .gpkg",
"A database with a layer to a table.  The name alone opens the first\n"
"layer, a colon and a name another, and a colon alone lists them.\n"
"\n"
"    geotty survey.gpkg\n"
"    geotty survey.gpkg:stations\n"
"\n"
"Changes another program has not yet merged are read too, so a layer\n"
"being edited in QGIS is current  (:h live).  Raster tiles in one are not\n"
"read  (:h convert).\n"},
"gpkg sqlite"},

{{"geojson", 2, "GeoJSON: .geojson and .json",
"Points, lines and polygons as text, in longitude and latitude unless the\n"
"file says otherwise.  One object, or one to a line.\n"
"\n"
"    geotty wells.geojson\n"
"    ogr2ogr -f GeoJSON /vsistdout/ wells.tab | geotty -\n"
"\n"
"Numbers in a feature's properties are bands, and its text is given when\n"
"you point at it  (:h feature).  TopoJSON and an ArcGIS server's own JSON\n"
"are refused with the command that converts them.\n"},
"json geojsonl ndjson"},

{{"kml", 2, "KML and KMZ",
"What Google Earth saves: points, lines, polygons and tracks, always in\n"
"longitude and latitude.  A KMZ is a zip with a KML in it and opens as it\n"
"is.\n"
"\n"
"    geotty places.kml\n"
"\n"
"Styles and pictures are not drawn.  A network link is not followed, and\n"
":info counts them, since a file of nothing but links looks empty.\n"},
"kmz"},

{{"gpx", 2, "GPX: tracks from a GPS",
"Waypoints are points; routes and tracks are lines, broken where the\n"
"receiver lost the sky.  Elevation, speed and whatever else a point\n"
"carries as a number are bands.\n"
"\n"
"    geotty track.gpx\n"
"    :band ele                    colored by elevation\n"},
"gps garmin waypoint"},

{{"las", 2, "LAS point clouds: .las",
"Laser-scanned points, colored by elevation first.  Intensity, class,\n"
"return, time and color are bands.\n"
"\n"
"    geotty cloud.las\n"
"    :band class                  ground, vegetation, building ...\n"
"\n"
"Past two million points it takes every Nth, and :info says which.  LAZ\n"
"is LAS compressed and is not read:\n"
"\n"
"    laszip -i cloud.laz -o cloud.las\n"
"\n"
"A well log is also called .las.  It has a depth and no place on a map,\n"
"and is refused as what it is.\n"},
"laz lidar pointcloud"},

{{"gdf", 2, "ASEG-GDF2: .dfn and .dat",
"The Australian standard for survey lines: a .dfn that describes the\n"
"columns and a .dat that holds them.  Open either half; keep both.\n"
"\n"
"    geotty lines.dfn\n"
"    :band k                      a column by name\n"
"\n"
"Coordinates are found by the names of the columns, and readings are\n"
"joined along each line.  An array column, a spectrum or a decay, is one\n"
"band an element.\n"},
"aseg gdf2 dfn"},

{{"csv", 2, "Tables of readings: .csv, .xyz, .txt",
"Commas, tabs, semicolons, bars or spaces, with a header or without.\n"
"Which columns are the position is worked out from the numbers, helped by\n"
"the names; :info says what was decided.  Every other numeric column is a\n"
"band.\n"
"\n"
"    geotty survey.csv\n"
"    :swapxy                      if the survey is lying on its side\n"
"\n"
"A column that holds still for a run of readings is the line number, and\n"
"the readings are joined along it.  A column of shapes is read as well\n"
"(:h wkt).  A spreadsheet has to be saved as CSV first.\n"
"\n"
"How the columns are chosen is in docs/FORMATS.md.\n"},
"xyz txt tsv delimited spreadsheet"},

{{"wkt", 2, "WKT: shapes written as text",
"POINT (3 4), LINESTRING and the rest, in a column of a table.  It is how\n"
"PostGIS and ogr2ogr write shapes to a pipe.\n"
"\n"
"    ogr2ogr -f CSV -lco GEOMETRY=AS_WKT /vsistdout/ in.tab | geotty -\n"
"\n"
"A PostGIS prefix, SRID=26911; names the coordinate system.  Curves are\n"
"left out and counted.  Binary WKB is not read.\n"
"\n"
"A coordinate system is also written as WKT, in a .prj  (:h prj).\n"},
"wkb postgis"},

{{"convert", 2, "Formats geotty does not read",
"GDAL converts most things, into a file or down a pipe.  Grids and\n"
"images, such as JPEG 2000, ECW, MrSID, GRIB and HDF4:\n"
"\n"
"    gdal_translate -of GTiff in.jp2 out.tif\n"
"    gdal_translate -q -of GTiff in.jp2 /vsistdout/ | geotty -\n"
"\n"
"Points, lines and polygons, such as MapInfo, GML, DXF and an Esri\n"
"geodatabase:\n"
"\n"
"    ogr2ogr -f GPKG out.gpkg in.tab\n"
"\n"
"The refusal names the command with your file in it, where one helps.\n"
"geotty never converts anything itself  (:h limits).\n"},
"converter unsupported jp2 jpeg2000 ecw mrsid sid grib grib2 hdf4 tab mapinfo gml geodatabase topojson mbtiles dxf"},

{{"prj", 2, ".prj and .gi: the coordinate system beside a file",
"A shapefile, an Esri or Surfer grid and a GDF2 survey keep their\n"
"coordinate system in a .prj, and a Geosoft grid keeps it in a .gi.\n"
"Without that file the data is drawn and has no latitude or longitude.\n"
"\n"
"    geotty --print crs flight.shp\n"
"\n"
"prints what was found.  If the .prj is lost and you know the system, GDAL\n"
"writes another from its number  (:h epsg):\n"
"\n"
"    gdalsrsinfo -o wkt_esri EPSG:32750 > flight.prj\n"},
"gi projection_file"},

{{"epsg", 2, "EPSG codes: coordinate systems by number",
"4326 is WGS 84 in degrees, 26911 is NAD83 UTM zone 11N.  :info gives the\n"
"code of a dataset when the file states one.\n"
"\n"
"    geotty --print crs flight.shp\n"
"\n"
"geotty shows a position in degrees for the systems it can compute, and\n"
"names the others  (:h crs).  When a file has lost its system, put it\n"
"back: with a .prj  (:h prj),  or in a copy of a GeoTIFF:\n"
"\n"
"    gdal_translate -a_srs EPSG:26911 in.tif out.tif\n"},
"srid srs"},

{{"nodata", 2, "Nodata: where there is no reading",
"A cell with no measurement.  It is drawn as background, reads --, and is\n"
"left out of every range and percentile.  The file says which value\n"
"stands for it, NaN always does, and :info gives it.\n"
"\n"
"    geotty --print info survey.tif\n"
"\n"
"Geosoft calls it a dummy and Surfer a blank.  If a survey is all one\n"
"color, look for a nodata value the file forgot to declare, then press a,\n"
"which stretches the colors to what is in view  (:h display).\n"},
"nan missing blank"},

{{"band", 2, "Bands, channels, fields and columns",
"One word here for all of them: whichever number of a dataset is being\n"
"drawn.  An image's bands, a survey's channels, a shapefile's numeric\n"
"columns, and each time step of a NetCDF variable.\n"
"\n"
"    :band 3                      by number\n"
"    :band mag                    by name, or part of one\n"
"    Ctrl-N  Ctrl-P               next, and back\n"
"    P                            all of them here, as a curve\n"
"\n"
":info lists them with their names and units.  Three at once make a\n"
"picture  (:h imagery).\n"},
"channel field"},

{{"overview", 2, "Overviews: why a large file is slow or quick",
"Smaller copies of a grid, kept in the file or in a .ovr beside it.  With\n"
"them a zoomed-out view reads a little; without them it reads everything.\n"
"They are also called a pyramid, and :info counts the levels.\n"
"\n"
"    gdaladdo -r average survey.tif 2 4 8 16\n"
"\n"
"adds them, in the file itself.  Use -ro to put them in a .ovr instead\n"
"and leave the file alone.\n"},
"ovr decimated"},

{{"unit", 2, "Units: nT, mGal, ppm, meters",
"When a file names the unit of a band it is shown after the value and at\n"
"the end of the color bar, and listed in :info.  geotty never converts or\n"
"guesses one; many files leave it out.\n"
"\n"
"    geotty --print info survey.tif\n"
"\n"
"--print value is the bare number, for a script.  The unit of the\n"
"coordinates is the coordinate system's  (:h crs).\n"},
"uom"},

{{"time", 2, "Time: a dataset with many dates",
"Each step of a NetCDF variable is a band, so stepping through the bands\n"
"steps through time, and the band's name says when, in UTC.\n"
"\n"
"    :band 2013-01-02T06          a date, or enough of one\n"
"    Ctrl-N  Ctrl-P               next, and back\n"
"    P                            every step here, as a curve\n"
"\n"
"To compare two dates side by side, open the file twice, or blink between\n"
"two files  (:h blink).\n"},
"date timestep animation"},

{{"feature", 2, "Shapes: what is under the cursor",
"A point, line or polygon, and the columns that describe it.  Numbers are\n"
"bands and give the color.  Text, a name or a rock type, is on the status\n"
"line when you point at the shape.\n"
"\n"
"    geotty --print feature flight.shp\n"
"\n"
":info gives all of it on one line.  A polygon is drawn as its outline\n"
"and answers near that outline, not inside it.\n"},
"shape polygon polyline point"},

{{"extent", 2, "Extent: the ground a dataset covers",
"West, east, south and north, in the dataset's own coordinates.\n"
"\n"
"    geotty --print extent survey.tif\n"
"    geotty --print region survey.tif\n"
"\n"
"The first is the order gdalwarp -te takes and the second is a GMT -R\n"
"option, for the whole dataset.  To print a part, select it first\n"
"(:h region).\n"},
"footprint"},

{{"elevation", 2, "Elevation and terrain",
"Any grid of heights: SRTM, a GeoTIFF, an Esri grid.  Shade it, trace it,\n"
"or both.\n"
"\n"
"    geotty --cmd hillshade survey.tif\n"
"    geotty --cmd \"contour auto\" survey.tif\n"
"\n"
"Under a survey, it goes in as a layer  (:h layers).\n"},
"terrain topography relief"},

{{"colorbar", 2, "The color bar",
"The ramp at the edge of the picture, with the value at each end and the\n"
"band's unit when the file names one.\n"
"\n"
"    :bar                         on or off\n"
"    :range 0 500                 set the ends by hand\n"
"    a                            set them from what is in view\n"
"\n"
":cmap changes the colors  (:h display).\n"},
"legend key_to_colors"},

{{"histogram", 2, "Histogram and statistics",
"How the values in view are spread, with their least, greatest and mean.\n"
"A selection narrows it to the box.\n"
"\n"
"    :hist\n"
"\n"
"One hot reading that flattens a color ramp shows here first; a cuts it\n"
"off  (:h display).\n"},
"distribution statistics stats"},

{{"stdin", 2, "Standard input: reading from a pipe",
"- in place of a file reads what another program writes.  The format is\n"
"recognized as it is for a file.\n"
"\n"
"    gdal_translate -q -of GTiff in.jp2 /vsistdout/ | geotty -\n"
"\n"
"It is held in memory, to 1024 MB.  A format that needs a second file\n"
"beside it cannot find one.  More pipelines are in  :h shell.\n"},
"pipe piping pipeline stream"},

{{"clipboard", 2, "Copying text out",
"In a panel, v starts a selection, the usual keys extend it, and y copies\n"
"it to the system clipboard.  yy copies a line.\n"
"\n"
"    I  then  v j j y\n"
"\n"
"Only text already on the screen is copied  (:h inspect).  To give a\n"
"value to another program, use --print  (:h options).\n"},
"copy yank paste"},

{{"screenshot", 2, "Saving a picture",
"What is on the screen, as a PNG.\n"
"\n"
"    :w fig.png\n"
"    geotty --render fig.png survey.tif\n"
"\n"
"The second needs no terminal, so it works from a script.  :w with any\n"
"other name saves a session  (:h session).\n"},
"png image picture"},

{{"blink", 2, "Comparing two datasets",
"Blink shows them in turn, on the same ground, so what differs moves.  A\n"
"swipe is a curtain between them, and a difference subtracts one.\n"
"\n"
"    geotty --cmd blink 2019.tif 2024.tif\n"
"    :swipe                       drag the edge with the mouse\n"
"    :diff                        the first minus the second\n"
"\n"
"See also  :h datasets\n"},
"flicker compare"},

{{"wiggle", 2, "Wiggles: readings drawn as curves",
"Each survey line becomes a curve, standing off its own track by the\n"
"value: stacked profiles, for finding a bad line or a spike.\n"
"\n"
"    W\n"
"    :wiggle 20                   taller, or shorter\n"
"\n"
"The scale and the rest is in  :h traces\n"},
"profile_lines stacked"},

};

const gty_help_word *gty_help_words(int *n)
{
    if (n) *n = (int)(sizeof WORDS / sizeof WORDS[0]);
    return WORDS;
}
