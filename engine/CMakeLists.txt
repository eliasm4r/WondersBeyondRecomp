add_library(wp_engine STATIC
    src/core/runtime.cpp
    src/core/fast_clock.cpp
    src/core/fpu.cpp
    src/core/fiber.cpp
    src/core/big_stack.cpp
    src/core/dol.cpp
    src/core/boot.cpp
    src/core/frame_pacing.cpp
    src/core/hle.cpp
    src/core/stall_watch.cpp
    src/core/host_stacks.cpp
    src/core/threads.cpp
    src/core/interrupts.cpp
    src/core/modules.cpp
    src/core/format.cpp
    src/core/log.cpp
    src/core/written.cpp
    src/gpu/gx.cpp
    src/gpu/gx_lighting.cpp
    src/gpu/custom_textures.cpp
    src/gpu/disc_textures.cpp
    src/gpu/gx_state.cpp
    src/gpu/gx_render_common.cpp
    src/audio/dsp.cpp
    src/audio/audio.cpp
    src/audio/hle_audio.cpp
    src/audio/dsp_roms.cpp
    src/ios/ios.cpp
    src/ios/ipc.cpp
    src/ios/nand.cpp
    src/ios/disc.cpp
    src/input/bluetooth.cpp
    src/input/wiimote.cpp
    src/input/attraction.cpp
    src/input/input.cpp
    src/input/keymap.cpp
    src/input/padmap.cpp
    src/input/free_camera.cpp
    src/input/touch.cpp
    src/input/si.cpp
    src/core/exi.cpp
    src/core/hollywood.cpp
    src/core/io.cpp
    src/platform/performance_hints.cpp
    src/platform/png.cpp
    src/platform/online.cpp
    src/platform/presence.cpp
    src/platform/relay.cpp
    src/platform/save_backup.cpp
    src/platform/cloud_sync.cpp
    src/platform/save_cloud.cpp
    src/platform/screenshot.cpp
    src/platform/settings.cpp
    src/platform/play_time.cpp
    src/platform/auto_setup.cpp
    src/platform/perf.cpp
    src/platform/photo_mode.cpp
    src/platform/sky.cpp
    src/platform/perf_overlay.cpp
    src/platform/ghosts.cpp
    src/platform/chat.cpp
    src/platform/text_entry.cpp
    src/platform/coop_sign.cpp
    src/platform/hint.cpp
    src/platform/system_stats.cpp
    src/platform/ui_text.cpp
    src/platform/color.cpp
    src/platform/control_names.cpp
    src/platform/options.cpp
    src/platform/options_window.cpp
    src/platform/achievements.cpp
    src/platform/update_check.cpp
    src/platform/hd_textures.cpp
)
if(WP_SWITCH)
    target_sources(wp_engine PRIVATE src/platform/no_discord.cpp)
    if(WP_SWITCH_DIAGNOSTICS)
        target_sources(wp_engine PRIVATE src/platform/switch_diagnostics.cpp)
    endif()
else()
    target_sources(wp_engine PRIVATE src/platform/discord.cpp)
endif()
if(WIN32)
    target_link_libraries(wp_engine PUBLIC ws2_32)
    target_link_libraries(wp_engine PUBLIC bcrypt)
endif()
option(WP_OPENGL "Draw with OpenGL instead of Direct3D 11 on Windows" OFF)
option(WP_METAL "Draw with Metal instead of OpenGL on macOS" ON)
if(WIN32 AND NOT WP_OPENGL)
    target_sources(wp_engine PRIVATE src/gpu/gx_render.cpp src/platform/video.cpp)
endif()
if(WIN32 AND WP_OPENGL)
    target_compile_definitions(wp_engine PUBLIC WP_OPENGL)
endif()
include(cmake/vulkan.cmake)
target_sources(wp_engine PRIVATE src/platform/options_render_stb.cpp src/platform/menu_art.cpp src/platform/canvas.cpp src/platform/embedded_fonts.cpp)
set(WP_FONT_DIR "${CMAKE_SOURCE_DIR}/third_party/fonts/nunito")
set_source_files_properties(src/platform/embedded_fonts.cpp PROPERTIES
    COMPILE_DEFINITIONS "WP_FONT_DIR=\"${WP_FONT_DIR}\""
    OBJECT_DEPENDS "${WP_FONT_DIR}/Nunito-ExtraBold.ttf;${WP_FONT_DIR}/Nunito-Black.ttf")
set(WP_SWITCH_SHADER_EXPERIMENT "OFF" CACHE STRING "Switch 1 shader experiment: OFF, WARM, or GENERIC")
set_property(CACHE WP_SWITCH_SHADER_EXPERIMENT PROPERTY STRINGS OFF WARM GENERIC)
if(NOT WP_SWITCH_SHADER_EXPERIMENT STREQUAL "OFF")
    if(NOT WP_SWITCH OR NINTENDO_SWITCH2 OR NOT WP_SWITCH_DIAGNOSTICS)
        message(FATAL_ERROR "The shader experiment requires Switch 1 diagnostics")
    endif()
    if(NOT WP_SWITCH_SHADER_EXPERIMENT MATCHES "^(WARM|GENERIC)$")
        message(FATAL_ERROR "WP_SWITCH_SHADER_EXPERIMENT must be OFF, WARM, or GENERIC")
    endif()
    set_source_files_properties(src/gpu/gx_render_gl.cpp PROPERTIES
        COMPILE_DEFINITIONS "WP_SWITCH_SHADER_EXPERIMENT;WP_SWITCH_SHADER_${WP_SWITCH_SHADER_EXPERIMENT}")
endif()
if(WP_SWITCH AND NOT NINTENDO_SWITCH2)
    # 0x92220008 is the graphics chip at 460.8 MHz with the memory unchanged, one of the modes the system offers to games.
    set(WP_SWITCH_GPU_CONFIGURATION "0x92220008u" CACHE STRING "Performance configuration to ask the system for in handheld use; OFF for the system's own, 307.2 MHz")
    target_sources(wp_engine PRIVATE src/platform/switch_clocks.cpp)
    if(WP_SWITCH_GPU_CONFIGURATION)
        set_property(SOURCE src/platform/switch_clocks.cpp APPEND PROPERTY COMPILE_DEFINITIONS WP_SWITCH_GPU_CONFIGURATION=${WP_SWITCH_GPU_CONFIGURATION})
    endif()
endif()
option(WP_SWITCH_PERF_DIAGNOSTICS "Profile Switch 1 thread and graphics wait times without visual probes" OFF)
option(WP_SWITCH_PERF_PROBES "Retain visual probes in the Switch 1 performance diagnostic" OFF)
if(WP_SWITCH_PERF_PROBES AND NOT WP_SWITCH_PERF_DIAGNOSTICS)
    message(FATAL_ERROR "WP_SWITCH_PERF_PROBES requires WP_SWITCH_PERF_DIAGNOSTICS")
endif()
if(WP_SWITCH_PERF_DIAGNOSTICS)
    if(NOT WP_SWITCH OR NINTENDO_SWITCH2 OR NOT WP_SWITCH_DIAGNOSTICS)
        message(FATAL_ERROR "Switch performance diagnostics require Switch 1 diagnostics")
    endif()
    option(WP_SWITCH_PROFILE_BOOST "Switch the system CPU boost on and off every 30 seconds while profiling" OFF)
    if(WP_SWITCH_PROFILE_BOOST)
        set_property(SOURCE src/platform/switch_profiler.cpp APPEND PROPERTY COMPILE_DEFINITIONS WP_SWITCH_PROFILE_BOOST)
    endif()
    set(WP_SWITCH_PROFILE_NAME "profile" CACHE STRING "Suffix of the log and sample files of a performance diagnostic")
    target_sources(wp_engine PRIVATE src/platform/switch_profiler.cpp)
    set_property(SOURCE src/gpu/gx.cpp src/gpu/gx_render_gl.cpp src/core/interrupts.cpp src/platform/switch_profiler.cpp src/platform/video_switch.cpp
        APPEND PROPERTY COMPILE_DEFINITIONS WP_SWITCH_PERF_DIAGNOSTICS)
    set_property(SOURCE src/platform/switch_profiler.cpp APPEND PROPERTY
        COMPILE_DEFINITIONS "WP_SWITCH_PROFILE_SAMPLES=\"logs/samples-${WP_SWITCH_PROFILE_NAME}.bin\"")
    if(WP_SWITCH_PERF_PROBES)
        set_property(SOURCE src/gpu/gx_render_gl.cpp APPEND PROPERTY COMPILE_DEFINITIONS WP_SWITCH_PERF_PROBES)
    endif()
endif()
if(WP_TRAINING STREQUAL "collect")
    target_sources(wp_engine PRIVATE src/platform/switch_training.cpp)
    set_property(SOURCE src/platform/switch_training.cpp APPEND PROPERTY COMPILE_DEFINITIONS "WP_TRAINING_FILE=\"logs/training-${WP_SWITCH_PROFILE_NAME}.bin\"")
    target_compile_definitions(wp_engine PUBLIC WP_TRAINING)
endif()
# Four values at a time.
if(NOT MSVC)
    set_property(SOURCE src/audio/hle_audio.cpp APPEND PROPERTY COMPILE_OPTIONS -O3)
endif()
option(WP_SWITCH2_SAMPLER "Switch 2: record where the game and graphics threads are during play" OFF)
if(WP_SWITCH2_SAMPLER)
    if(NOT NINTENDO_SWITCH2)
        message(FATAL_ERROR "WP_SWITCH2_SAMPLER is for Switch 2 builds")
    endif()
    target_sources(wp_engine PRIVATE src/platform/switch_profiler.cpp)
    set_property(SOURCE src/gpu/gx.cpp src/core/interrupts.cpp src/platform/switch_profiler.cpp APPEND PROPERTY COMPILE_DEFINITIONS WP_SWITCH2_SAMPLER)
    set_property(SOURCE src/platform/switch_profiler.cpp APPEND PROPERTY COMPILE_DEFINITIONS "WP_SWITCH_PROFILE_SAMPLES=\"logs/samples.bin\"")
endif()
if(WP_SWITCH)
    # Position-independent code otherwise keeps every function replaceable from outside, which rules out inlining it even
    # within its own file. Nothing is replaced here: the program is one file.
    target_compile_options(wp_engine PRIVATE -fno-semantic-interposition $<$<COMPILE_LANGUAGE:CXX>:-fvisibility=hidden>)
endif()
target_include_directories(wp_engine SYSTEM PRIVATE "${CMAKE_SOURCE_DIR}/third_party/stb")
target_include_directories(wp_engine PUBLIC include)
set_source_files_properties(src/platform/presence.cpp src/platform/update_check.cpp src/platform/video.cpp
    src/platform/video_headless.cpp src/platform/video_sdl.cpp PROPERTIES
    COMPILE_DEFINITIONS "WP_BUILD=\"${WP_BUILD}\";WP_VERSION=\"${WP_VERSION}\"")
target_compile_definitions(wp_engine PRIVATE
    WP_DSP_IROM_PATH="${CMAKE_SOURCE_DIR}/third_party/dolphin/Data/Sys/GC/dsp_rom.bin"
    WP_DSP_COEF_PATH="${CMAKE_SOURCE_DIR}/third_party/dolphin/Data/Sys/GC/dsp_coef.bin")
set_source_files_properties(src/audio/dsp_roms.cpp PROPERTIES OBJECT_DEPENDS "${CMAKE_SOURCE_DIR}/third_party/dolphin/Data/Sys/GC/dsp_rom.bin;${CMAKE_SOURCE_DIR}/third_party/dolphin/Data/Sys/GC/dsp_coef.bin")
target_link_libraries(wp_engine PUBLIC wp_dolphin_dsp)
if(WIN32)
    target_link_libraries(wp_engine PUBLIC gdi32 user32 d3d11 d3dcompiler dxgi ole32 windowscodecs dwmapi winmm pdh advapi32 winhttp shell32)
else()
    find_package(Threads REQUIRED)
    target_link_libraries(wp_engine PUBLIC Threads::Threads)
    if(ANDROID)
        target_link_libraries(wp_engine PUBLIC log)
    endif()
endif()
option(WP_ASM_FIBERS "Switch guest threads with the built-in assembly routine instead of ucontext" OFF)
if(WP_ASM_FIBERS OR WP_SWITCH)
    target_compile_definitions(wp_engine PRIVATE WP_ASM_FIBERS)
endif()
if(WP_TRACE_CALLS)
    target_compile_definitions(wp_engine PUBLIC WP_TRACE)
endif()
target_compile_options(wp_engine PRIVATE -Wall -Wextra)

if(WP_SWITCH)
    set(SDL3_FOUND FALSE)
elseif(WIN32)
    set(WP_SDL3_DIR "${CMAKE_SOURCE_DIR}/build/deps/SDL3-3.4.16/x86_64-w64-mingw32" CACHE PATH "SDL3 development files for gamepad support")
    find_package(SDL3 CONFIG QUIET GLOBAL PATHS "${WP_SDL3_DIR}/lib/cmake/SDL3" NO_DEFAULT_PATH)
else()
    find_package(SDL3 3.4 CONFIG QUIET GLOBAL)
    option(WP_FETCH_SDL3 "Download and build SDL3 when the system has none" ON)
    if(NOT SDL3_FOUND AND WP_FETCH_SDL3)
        include(FetchContent)
        set(SDL_SHARED OFF CACHE BOOL "" FORCE)
        set(SDL_STATIC ON CACHE BOOL "" FORCE)
        set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
        FetchContent_Declare(sdl3
            URL https://github.com/libsdl-org/SDL/releases/download/release-3.4.16/SDL3-3.4.16.tar.gz
            URL_HASH SHA256=7322236cd12090c3eb40b9728be4d49c76f66ad17d04369584d4ecad5cf77c68
            DOWNLOAD_EXTRACT_TIMESTAMP ON)
        FetchContent_MakeAvailable(sdl3)
        set(SDL3_FOUND TRUE)
        set(WP_SDL_PACKAGES "Debian and Ubuntu: sudo apt install libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxtst-dev libxkbcommon-dev libwayland-dev wayland-protocols libdecor-0-dev libegl-dev libgl-dev libpulse-dev libasound2-dev libudev-dev libdbus-1-dev\nFedora: sudo dnf install libX11-devel libXext-devel libXrandr-devel libXcursor-devel libXi-devel libXScrnSaver-devel libXtst-devel libxkbcommon-devel wayland-devel wayland-protocols-devel libdecor-devel mesa-libEGL-devel mesa-libGL-devel pulseaudio-libs-devel alsa-lib-devel systemd-devel dbus-devel\nArch: sudo pacman -S --needed sdl3")
        foreach(WP_SDL_FEATURE X11 WAYLAND PULSEAUDIO PIPEWIRE ALSA)
            get_directory_property(WP_HAVE_${WP_SDL_FEATURE} DIRECTORY "${sdl3_SOURCE_DIR}" DEFINITION HAVE_${WP_SDL_FEATURE})
        endforeach()
        if(NOT APPLE AND NOT ANDROID AND NOT WP_HAVE_X11 AND NOT WP_HAVE_WAYLAND)
            message(FATAL_ERROR "SDL3 found no X11 or Wayland development files, so the game could not open a window. Install them and build again:\n${WP_SDL_PACKAGES}")
        endif()
        if(NOT APPLE AND NOT ANDROID AND NOT WP_HAVE_PULSEAUDIO AND NOT WP_HAVE_PIPEWIRE AND NOT WP_HAVE_ALSA)
            message(FATAL_ERROR "SDL3 found no PulseAudio, PipeWire or ALSA development files, so the game would have no sound. Install them and build again:\n${WP_SDL_PACKAGES}")
        endif()
    endif()
    option(WP_REQUIRE_SDL3 "Stop when SDL3 is missing instead of building the game without a window" OFF)
    if(NOT SDL3_FOUND AND WP_REQUIRE_SDL3)
        message(FATAL_ERROR "SDL3 was not found. Install the SDL3 development package of your distribution, or allow the download of SDL3 (WP_FETCH_SDL3).")
    endif()
endif()
if(SDL3_FOUND)
    target_sources(wp_engine PRIVATE src/input/gamepad.cpp src/input/real_wiimote.cpp)
    if(TARGET SDL3::SDL3)
        target_link_libraries(wp_engine PUBLIC SDL3::SDL3)
    else()
        target_link_libraries(wp_engine PUBLIC SDL3::SDL3-static)
    endif()
elseif(WP_SWITCH)
    target_sources(wp_engine PRIVATE src/input/gamepad_switch.cpp src/input/no_real_wiimote.cpp)
else()
    target_sources(wp_engine PRIVATE src/input/no_gamepad.cpp src/input/no_real_wiimote.cpp)
endif()
if(NOT WIN32 OR WP_OPENGL)
    if(WP_SWITCH)
        target_sources(wp_engine PRIVATE src/gpu/gx_render_gl.cpp src/gpu/tev_source.cpp src/platform/video_switch.cpp)
        if(NOT NINTENDO_SWITCH2)
            target_sources(wp_engine PRIVATE src/gpu/fast_source.cpp)
            set(WP_SHADER_KEYS "${CMAKE_SOURCE_DIR}/switch/shader_keys.bin")
            set_property(SOURCE src/gpu/gx_render_gl.cpp APPEND PROPERTY COMPILE_DEFINITIONS "WP_SHADER_KEYS=\"${WP_SHADER_KEYS}\"")
            set_property(SOURCE src/gpu/gx_render_gl.cpp APPEND PROPERTY OBJECT_DEPENDS "${WP_SHADER_KEYS}")
        endif()
        if(WP_SWITCH_RENDERER STREQUAL "deko3d")
            target_sources(wp_engine PRIVATE src/gpu/gl_deko.cpp src/gpu/deko_source.cpp)
            set_property(SOURCE src/gpu/gx_render_gl.cpp src/platform/video_switch.cpp APPEND PROPERTY COMPILE_DEFINITIONS WP_DEKO3D)
            set(WP_DEKO_SHADERS "${CMAKE_SOURCE_DIR}/switch/deko_shaders.bin")
            set_source_files_properties(src/gpu/gl_deko.cpp PROPERTIES
                COMPILE_DEFINITIONS "WP_DEKO_SHADERS=\"${WP_DEKO_SHADERS}\"" OBJECT_DEPENDS "${WP_DEKO_SHADERS}")
        else()
            target_sources(wp_engine PRIVATE src/platform/switch_egl_window.cpp)
        endif()
        if(NINTENDO_SWITCH2)
            # OunceVK headers must precede the Switch 1 Mesa headers.
            target_include_directories(wp_engine SYSTEM PRIVATE "$ENV{DEVKITPRO}/portlibs/switch2/include")
            target_sources(wp_engine PRIVATE src/platform/switch_display.cpp)
            # Its libEGL holds Vulkan, OpenGL and EGL. libvulkan would add a second driver.
            find_program(WP_GLSLC glslc HINTS "$ENV{ANDROID_NDK_ROOT}/shader-tools/linux-x86_64")
            if(NOT WP_GLSLC AND NOT WP_VK_PREBUILT)
                message(FATAL_ERROR "The Switch 2 build needs glslc for the Vulkan shaders: set WP_GLSLC to the program, for example the one of the Android NDK")
            endif()
            wp_add_vulkan_renderer()
            set(WP_PIPELINES_SEED "${CMAKE_SOURCE_DIR}/android/pipelines_seed_vk.bin")
            set_source_files_properties(src/gpu/gx_render_vk.cpp PROPERTIES
                COMPILE_DEFINITIONS "WP_PIPELINES_SEED=\"${WP_PIPELINES_SEED}\"" OBJECT_DEPENDS "${WP_PIPELINES_SEED}")
        else()
            target_include_directories(wp_engine SYSTEM PRIVATE "$ENV{DEVKITPRO}/portlibs/switch/include")
        endif()
        if(WP_SWITCH_RENDERER STREQUAL "deko3d")
            option(WP_DEKO_CHECKS "Let deko3d check every call and report mistakes (slower)" OFF)
            target_link_libraries(wp_engine PUBLIC uam $<IF:$<BOOL:${WP_DEKO_CHECKS}>,deko3dd,deko3d>)
            target_link_options(wp_engine PUBLIC -Wl,--wrap=nvGpuChannelGetErrorNotification)
        else()
            target_link_libraries(wp_engine PUBLIC EGL GLESv2 glapi drm_nouveau)
        endif()
    elseif(SDL3_FOUND AND APPLE AND WP_METAL)
        target_sources(wp_engine PRIVATE src/gpu/gx_render_metal.mm src/platform/video_sdl.cpp src/platform/titlebar_sdl.cpp)
        set_source_files_properties(src/gpu/gx_render_metal.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
        target_compile_definitions(wp_engine PRIVATE WP_METAL)
        target_link_libraries(wp_engine PUBLIC "-framework Metal" "-framework QuartzCore" "-framework Foundation")
        if(WP_DESKTOP_VULKAN)
            # MoltenVK, for the better graphics.
            wp_add_vulkan_renderer()
            target_include_directories(wp_engine PRIVATE "${WP_VULKAN_INCLUDE}")
            target_link_libraries(wp_engine PUBLIC "${WP_VULKAN_LIBRARY}")
        endif()
        if(NOT WIN32)
            target_compile_definitions(wp_engine PRIVATE WP_SDL_PLATFORM)
        endif()
    elseif(SDL3_FOUND)
        target_sources(wp_engine PRIVATE src/gpu/gx_render_gl.cpp src/gpu/tev_source.cpp src/platform/video_sdl.cpp src/platform/titlebar_sdl.cpp)
        if(ANDROID)
            find_program(WP_GLSLC glslc HINTS "${ANDROID_NDK}/shader-tools/${ANDROID_HOST_TAG}" "${CMAKE_ANDROID_NDK}/shader-tools/${ANDROID_HOST_TAG}")
        endif()
        if((WP_GLSLC OR WP_VK_PREBUILT) AND (ANDROID OR WP_DESKTOP_VULKAN))
            wp_add_vulkan_renderer()
            if(WP_DESKTOP_VULKAN)
                target_include_directories(wp_engine PRIVATE "${WP_VULKAN_INCLUDE}")
                target_link_libraries(wp_engine PUBLIC "${WP_VULKAN_LIBRARY}")
            else()
                target_link_libraries(wp_engine PUBLIC vulkan)
            endif()
        endif()
        if(NOT WIN32)
            target_compile_definitions(wp_engine PRIVATE WP_SDL_PLATFORM)
        endif()
    else()
        target_sources(wp_engine PRIVATE src/gpu/null_render.cpp src/platform/video_headless.cpp)
    endif()
endif()

if(NOT WP_TRAINING STREQUAL "OFF")
    # What the drawing thread spends its time in.
    set(WP_DRAWING src/gpu/gx.cpp src/gpu/gx_lighting.cpp src/gpu/gx_render_common.cpp src/gpu/gx_render_gl.cpp src/gpu/fast_source.cpp src/core/written.cpp)
    if(WP_SWITCH_RENDERER STREQUAL "deko3d")
        list(APPEND WP_DRAWING src/gpu/gl_deko.cpp)
    endif()
    wp_training(wp_engine ${WP_DRAWING})
endif()

add_library(wp_app INTERFACE)
target_sources(wp_app INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/src/app/main.cpp")
if(WP_SWITCH_PERF_DIAGNOSTICS)
    target_compile_definitions(wp_app INTERFACE "WP_SWITCH_PROFILE_LOG=\"logs/pokepark2-${WP_SWITCH_PROFILE_NAME}.log\"")
endif()
if(WIN32)
    target_link_options(wp_app INTERFACE -Wl,--stack,536870912)
endif()
