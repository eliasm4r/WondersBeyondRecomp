# The better graphics: the same HLSL as Direct3D, taken out of gx_effects_shader.h. Every shader has a normal and a high form.
macro(wp_add_effects_shaders)
    set(WP_FX_HEADER "${CMAKE_CURRENT_SOURCE_DIR}/src/gpu/gx_effects_shader.h")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${WP_FX_HEADER}")
    file(READ "${WP_FX_HEADER}" fx_source)
    string(FIND "${fx_source}" "R\"HLSL(" fx_begin)
    string(FIND "${fx_source}" ")HLSL\"" fx_end)
    math(EXPR fx_begin "${fx_begin} + 7")
    math(EXPR fx_length "${fx_end} - ${fx_begin}")
    string(SUBSTRING "${fx_source}" ${fx_begin} ${fx_length} fx_source)
    set(fx_file "${WP_VK_OUTPUT}/effects.hlsl")
    set(fx_before "")
    if(EXISTS "${fx_file}")
        file(READ "${fx_file}" fx_before)
    endif()
    if(NOT "${fx_before}" STREQUAL "${fx_source}")
        file(WRITE "${fx_file}" "${fx_source}")
    endif()
    set(fx_entries "grass_vertex|vertex" "mote_vertex|vertex" "stone_vertex|vertex" "leaf_grow|geometry")
    foreach(name depth light open exposure stone height relief bounce air_soften grass mote shade soften air cloud scene down up final water solid_falls behind)
        list(APPEND fx_entries "${name}_main|fragment")
    endforeach()
    set(fx_arrays "")
    set(fx_table "")
    foreach(entry IN LISTS fx_entries)
        string(REPLACE "|" ";" parts "${entry}")
        list(GET parts 0 fx_name)
        list(GET parts 1 fx_stage)
        foreach(high 0 1)
            set(shader_header "${WP_VK_OUTPUT}/vk_fx_${fx_name}_${high}.inc")
            string(APPEND fx_arrays "const uint32_t fx_${fx_name}_${high}[] =\n#include \"vk_fx_${fx_name}_${high}.inc\"\n    ;\n")
            if(WP_VK_PREBUILT)
                configure_file("${WP_VK_PREBUILT}/vk_fx_${fx_name}_${high}.inc" "${shader_header}" COPYONLY)
                continue()
            endif()
            # The leaves grow out of the game's own draws, whose two descriptor sets come first.
            set(fx_sets "")
            if(fx_stage STREQUAL "geometry")
                set(fx_sets -fresource-set-binding b0 2 0)
            endif()
            add_custom_command(OUTPUT "${shader_header}"
                COMMAND "${WP_GLSLC}" -x hlsl -fshader-stage=${fx_stage} -fentry-point=${fx_name} -DHIGH=${high} --target-env=vulkan1.0 -O -mfmt=c
                        -ftexture-binding-base 0 -fsampler-binding-base 32 -fcbuffer-binding-base 40 ${fx_sets} "${fx_file}" -o "${shader_header}"
                DEPENDS "${fx_file}"
                VERBATIM)
            list(APPEND WP_VK_HEADERS "${shader_header}")
        endforeach()
        string(APPEND fx_table "    {\"${fx_name}\", {{fx_${fx_name}_0, sizeof fx_${fx_name}_0}, {fx_${fx_name}_1, sizeof fx_${fx_name}_1}}},\n")
    endforeach()
    file(CONFIGURE OUTPUT "${WP_VK_OUTPUT}/effects_shaders.inc" CONTENT "${fx_arrays}const EffectsCode kEffectsCode[] = {\n${fx_table}};\n" @ONLY)
endmacro()

# The Vulkan renderer and its shaders, compiled with WP_GLSLC or taken ready-made from WP_VK_PREBUILT.
function(wp_add_vulkan_renderer)
    set(WP_VK_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/src/gpu/vk_shaders")
    set(WP_VK_OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/vk_shaders")
    file(MAKE_DIRECTORY "${WP_VK_OUTPUT}")
    set(WP_VK_SHADERS
        "fullscreen.vert|vk_fullscreen_vert|"
        "present.frag|vk_present_frag|"
        "present.frag|vk_present_smooth_frag|-DWP_SMOOTH"
        "overlay.frag|vk_overlay_frag|"
        "clear.frag|vk_clear_frag|"
        "copy.frag|vk_copy_frag|"
        "tev.vert|vk_tev_vert|"
        "run.vert|vk_run_vert|"
        "tev.vert|vk_tev_sun_vert|-DWP_SUN"
        "run.vert|vk_run_sun_vert|-DWP_SUN"
        "tev.frag|vk_tev_frag|"
        "tev.frag|vk_tev_early_frag|-DWP_EARLY"
        "tev.frag|vk_tev_single_frag|-DWP_SINGLE_OUTPUT"
        "tev.frag|vk_tev_early_single_frag|-DWP_EARLY|-DWP_SINGLE_OUTPUT")
    set(WP_VK_SIZED
        "tev.vert|vk_tev_vert|kTevVertexSized|"
        "run.vert|vk_run_vert|kRunVertexSized|"
        "tev.frag|vk_tev_frag|kTevSized|"
        "tev.frag|vk_tev_early_frag|kTevEarlySized|-DWP_EARLY"
        "tev.frag|vk_tev_single_frag|kTevSingleSized|-DWP_SINGLE_OUTPUT"
        "tev.frag|vk_tev_early_single_frag|kTevEarlySingleSized|-DWP_EARLY|-DWP_SINGLE_OUTPUT")
    set(WP_VK_SIZED_HEADER "")
    foreach(entry IN LISTS WP_VK_SIZED)
        string(REPLACE "|" ";" parts "${entry}")
        list(GET parts 0 shader_source)
        list(GET parts 1 shader_name)
        list(GET parts 2 array_name)
        list(SUBLIST parts 3 -1 shader_defines)
        list(FILTER shader_defines EXCLUDE REGEX "^$")
        set(sizes "")
        foreach(size RANGE 0 7)
            set(sized_entry "${shader_source}|${shader_name}_io${size}|-DTEX_IO=${size}")
            foreach(define IN LISTS shader_defines)
                string(APPEND sized_entry "|${define}")
            endforeach()
            list(APPEND WP_VK_SHADERS "${sized_entry}")
            string(APPEND WP_VK_SIZED_HEADER "const uint32_t ${array_name}${size}[] =
#include \"${shader_name}_io${size}.inc\"
    ;
")
            string(APPEND sizes "{${array_name}${size}, sizeof ${array_name}${size}}, ")
        endforeach()
        string(APPEND WP_VK_SIZED_HEADER "const ShaderCode ${array_name}[8] = {${sizes}};
")
    endforeach()
    file(CONFIGURE OUTPUT "${WP_VK_OUTPUT}/vk_sized_shaders.inc" CONTENT "${WP_VK_SIZED_HEADER}" @ONLY)
    set(WP_VK_HEADERS)
    foreach(entry IN LISTS WP_VK_SHADERS)
        string(REPLACE "|" ";" parts "${entry}")
        list(GET parts 0 shader_source)
        list(GET parts 1 shader_name)
        list(LENGTH parts part_count)
        set(shader_defines)
        if(part_count GREATER 2)
            list(SUBLIST parts 2 -1 shader_defines)
        endif()
        set(shader_header "${WP_VK_OUTPUT}/${shader_name}.inc")
        if(WP_VK_PREBUILT)
            configure_file("${WP_VK_PREBUILT}/${shader_name}.inc" "${shader_header}" COPYONLY)
            continue()
        endif()
        add_custom_command(OUTPUT "${shader_header}"
            COMMAND "${WP_GLSLC}" --target-env=vulkan1.0 -O -mfmt=c ${shader_defines} "${WP_VK_SOURCE}/${shader_source}" -o "${shader_header}"
            DEPENDS "${WP_VK_SOURCE}/${shader_source}"
            VERBATIM)
        list(APPEND WP_VK_HEADERS "${shader_header}")
    endforeach()
    if(NOT WP_SWITCH)
        wp_add_effects_shaders()
        target_compile_definitions(wp_engine PRIVATE WP_VK_EFFECTS)
    endif()
    add_custom_target(wp_vk_shaders DEPENDS ${WP_VK_HEADERS})
    add_dependencies(wp_engine wp_vk_shaders)
    target_sources(wp_engine PRIVATE src/gpu/gx_render_vk.cpp src/gpu/gx_render_select.cpp)
    target_include_directories(wp_engine PRIVATE "${WP_VK_OUTPUT}")
    target_compile_definitions(wp_engine PUBLIC WP_VULKAN)
endfunction()
