# uam 1.1.0, devkitPro's shader compiler for deko3d, as a library for the Switch 1 build with deko3d. Taken from the
# SwitchWakerHD port, whose changes are listed in PATCHES.md. Only the parts for the console are kept here.
set(UAM_DIR ${CMAKE_CURRENT_SOURCE_DIR})
set(UAM_MESA ${UAM_DIR}/mesa-imported)
set(UAM_GEN ${UAM_DIR}/generated)

set(UAM_SOURCES
    ${UAM_DIR}/source/compiler_iface.cpp
    ${UAM_DIR}/source/glsl_frontend.cpp
    ${UAM_DIR}/source/mini-os.c
    ${UAM_DIR}/source/tgsi_support.cpp
    ${UAM_DIR}/uam_api.cpp
    ${UAM_GEN}/glsl/glsl_parser.cpp
    ${UAM_GEN}/glsl/glsl_lexer.cpp
    ${UAM_GEN}/glsl/glcpp/glcpp-parse.c
    ${UAM_GEN}/glsl/glcpp/glcpp-lex.c
    ${UAM_MESA}/glsl/glcpp/pp.c)

# The lists of files are those of the original meson build.
foreach(sub codegen tgsi util cso_cache glsl compiler program state_tracker main)
    file(READ ${UAM_MESA}/${sub}/meson.build UAM_LIST)
    string(REGEX MATCHALL "files\\(([^)]*)\\)" UAM_BLOCKS "${UAM_LIST}")
    foreach(block IN LISTS UAM_BLOCKS)
        string(REGEX MATCHALL "'[^']+'" UAM_NAMES "${block}")
        foreach(name IN LISTS UAM_NAMES)
            string(REPLACE "'" "" name "${name}")
            list(APPEND UAM_SOURCES ${UAM_MESA}/${sub}/${name})
        endforeach()
    endforeach()
endforeach()

add_library(uam STATIC ${UAM_SOURCES})
target_include_directories(uam SYSTEM PUBLIC ${UAM_DIR})
target_include_directories(uam PRIVATE ${UAM_DIR}/source ${UAM_MESA} ${UAM_GEN} ${UAM_GEN}/glsl ${UAM_GEN}/glsl/glcpp)
set_target_properties(uam PROPERTIES C_STANDARD 99 C_EXTENSIONS OFF CXX_STANDARD 11 CXX_EXTENSIONS OFF)
# NDEBUG always: Mesa's assertions would end the game.
target_compile_definitions(uam PRIVATE "PACKAGE_STRING=\"uam 1.1.0\"" DESKTOP _USE_MATH_DEFINES _GNU_SOURCE HAVE_POSIX_MEMALIGN NDEBUG)
target_compile_options(uam PRIVATE -ffunction-sections -fdata-sections -w -O2)
