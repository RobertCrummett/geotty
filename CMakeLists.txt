# geotty -- a terminal-native scientific raster viewer.
#
# One static library holds every layer; the executables are thin entry points.
# Windows is the only supported platform for now, and the platform layer is
# the only place that changes when that stops being true.

cmake_minimum_required(VERSION 3.20)
project(geotty C)

if(NOT WIN32)
    message(FATAL_ERROR
        "geotty currently targets Windows only. "
        "Add a platform/<os> implementation before configuring elsewhere.")
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

# A binary that can be copied somewhere and run.
#
# The default links the C runtime as a DLL, which is right while working: the
# build is smaller, it shares the runtime with everything else on the machine,
# and the machine is this one.  An executable put on a PATH and forgotten
# about is the other case -- it meets machines without the Visual C++
# redistributable, and a missing VCRUNTIME140.dll is a dialog box rather than
# a message from geotty.  /MT copies what it needs into the image instead.
#
# Off by default so the build everybody runs while working is the build the
# checks measure.  `build.ps1 -Standalone` turns it on.
option(GTY_STATIC_CRT "Link the C runtime statically (MSVC /MT)" OFF)
if(GTY_STATIC_CRT)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

# Executables land directly in the build directory for every generator, so the
# same paths work whether Ninja or Visual Studio produced them.
foreach(cfg "" _DEBUG _RELEASE _RELWITHDEBINFO _MINSIZEREL)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY${cfg} "${CMAKE_BINARY_DIR}")
endforeach()

add_library(gty_core STATIC
    src/util/util.c
    src/util/deflate.c
    src/util/inflate.c
    src/util/lzw.c
    src/util/jpeg.c
    src/util/lerc.c
    src/util/packbits.c
    src/util/zstd.c
    src/util/log.c
    src/util/base64.c
    src/util/png.c
    src/geo/frame.c
    src/geo/geo.c
    src/geo/proj.c
    src/data/raster.c
    src/data/vector.c
    src/data/drill.c
    src/data/meta.c
    src/data/shp.c
    src/data/las.c
    src/data/gdf.c
    src/data/vecbuild.c
    src/data/geojson.c
    src/data/wkt.c
    src/data/xml.c
    src/data/kml.c
    src/data/gpx.c
    src/data/sqlite.c
    src/data/gpkg.c
    src/data/xyz.c
    src/data/ers.c
    src/data/flat.c
    src/data/envi.c
    src/data/esri.c
    src/data/hgt.c
    src/data/surfer.c
    src/data/gdb.c
    src/data/grd.c
    src/data/geotiff.c
    src/data/native.c
    src/data/cf.c
    src/data/cftime.c
    src/data/netcdf.c
    src/data/hdf5.c
    src/data/tiff.c
    src/data/tilecache.c
    src/render/cet.c
    src/render/colormap.c
    src/render/hillshade.c
    src/render/overlay.c
    src/render/render.c
    src/render/vecdraw.c
    src/ui/view.c
    src/terminal/term.c
    src/terminal/input.c
    src/terminal/gfx.c
    src/terminal/gfx_text.c
    src/terminal/gfx_sixel.c
    src/terminal/gfx_iterm.c
    src/app/app.c
    src/app/help.c
    src/app/words.c
    src/app/draw.c
    src/app/session.c
    src/app/buffer.c
    src/platform/windows/plat_win.c
)

target_include_directories(gty_core PUBLIC src)
target_compile_definitions(gty_core PUBLIC _WIN32_WINNT=0x0A00)

option(GTY_ASAN "Build with the address sanitizer" OFF)

if(MSVC)
    # /W4 with the two warnings that only fire on deliberate choices: unused
    # parameters (interface uniformity) and the CRT deprecation notices.
    #
    # /we4013 turns "undefined; assuming extern returning int" into an error,
    # which is what gcc has always called it.  Twice in one day a test used a
    # function without including its header, MSVC took the implicit
    # declaration, three hundred thousand checks passed, the address
    # sanitizer was clean -- and the gcc build in check.ps1 was the only
    # thing that said no.  A pointer-returning function called through an
    # int-returning declaration is one calling convention away from
    # returning half an address, so this is worth failing on rather than
    # discovering at the end of the gate.
    #
    # It belongs on the first build rather than the second because the first
    # is the one anybody runs while working.
    target_compile_options(gty_core PUBLIC
        /W4 /wd4100 /wd4996 /we4013 /utf-8 /permissive-)
    target_compile_definitions(gty_core PUBLIC _CRT_SECURE_NO_WARNINGS)
    # shell32 is for CommandLineToArgvW, which recovers the real (UTF-16)
    # command line the C runtime has already mangled into the code page.
    target_link_libraries(gty_core PUBLIC shell32)
    if(GTY_ASAN)
        target_compile_options(gty_core PUBLIC /fsanitize=address /Zi)
        target_link_options(gty_core PUBLIC /INCREMENTAL:NO)
    endif()
else()
    # -Wno-missing-field-initializers for the same reason as
    # -Wno-unused-parameter above it: it fires only on a deliberate choice.
    # gty_help_topic ends in `hidden`, and help.h says of it that it is
    # "omitted from every ordinary topic, which C zero-fills, so adding one
    # costs nothing anywhere else".  Twenty-nine of the thirty topics take
    # that offer, so the warning fired twenty-nine times and buried the
    # twenty-three that meant something -- including a dead function, a
    # guard that could not fail, and an `else` that did not cover the line
    # indented under it.  A warning nobody can read past is a warning
    # nobody reads.
    target_compile_options(gty_core PUBLIC
        -Wall -Wextra -Wshadow -Wvla
        -Wno-unused-parameter -Wno-missing-field-initializers)
    target_link_libraries(gty_core PUBLIC m)
    if(GTY_ASAN)
        target_compile_options(gty_core PUBLIC -fsanitize=address,undefined)
        target_link_options(gty_core PUBLIC -fsanitize=address,undefined)
    endif()
endif()

# geotty: the viewer.  mkraster/gtybench: development tools.
add_executable(geotty       src/main.c)
add_executable(mkraster tools/mkraster.c)
add_executable(gtybench  tools/gtybench.c)
add_executable(termcheck tools/termcheck.c)
add_executable(passthru  tools/passthru.c)
# Raises a console control event in another process, so the viewer's interrupt
# handling can be driven from a script.  Windows only, and links nothing of
# ours -- it is three Win32 calls and a usage message.
add_executable(interrupt tools/interrupt.c)
add_executable(tests
    tests/test_main.c
    tests/test_core.c
    tests/test_interaction.c
    tests/test_proj.c
    tests/test_inflate.c
    tests/test_deflate.c
    tests/test_lzw.c
    tests/test_jpeg.c
    tests/test_zstd.c
    tests/test_lerc.c
    tests/test_gdb.c
    tests/test_tiff.c
    tests/test_ers.c
    tests/test_grd.c
    tests/test_flat.c
    tests/test_netcdf.c
    tests/test_hdf5.c
    tests/test_vector.c
    tests/test_looking.c
    tests/test_meta.c
    tests/test_las.c
    tests/test_gdf.c
    tests/test_geojson.c
    tests/test_gpkg.c
    tests/test_stress.c
)

foreach(target geotty mkraster gtybench termcheck passthru tests)
    target_link_libraries(${target} PRIVATE gty_core)
endforeach()

enable_testing()
add_test(NAME unit COMMAND tests)
