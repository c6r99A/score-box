cmake_minimum_required(VERSION 3.16)
project(score_box_tests C)
enable_testing()

get_filename_component(PRODUCT_ROOT "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
if(NOT MOSAICO_IDEA_SDK_ROOT)
    set(MOSAICO_IDEA_SDK_ROOT "${PRODUCT_ROOT}/third_party/mosaico-idea-sdk")
    if(NOT EXISTS "${MOSAICO_IDEA_SDK_ROOT}/tools/validate_product_manifest.py")
        get_filename_component(MOSAICO_IDEA_SDK_ROOT "${PRODUCT_ROOT}/../.." ABSOLUTE)
    endif()
endif()
if(NOT EXISTS "${MOSAICO_IDEA_SDK_ROOT}/tools/validate_product_manifest.py")
    message(FATAL_ERROR "Set MOSAICO_IDEA_SDK_ROOT to the selected framework checkout")
endif()

find_package(Python3 COMPONENTS Interpreter REQUIRED)
execute_process(
    COMMAND "${Python3_EXECUTABLE}"
        "${MOSAICO_IDEA_SDK_ROOT}/tools/validate_product_manifest.py"
        "${PRODUCT_ROOT}/product.json" --require-480-profile --strict-fonts
        --emit-cmake "${CMAKE_CURRENT_BINARY_DIR}/mosaico-product-manifest.cmake"
    RESULT_VARIABLE manifest_result)
if(NOT manifest_result EQUAL 0)
    message(FATAL_ERROR "Product manifest validation failed")
endif()

set(CORE "${MOSAICO_IDEA_SDK_ROOT}/components/mosaico_core")
include("${MOSAICO_IDEA_SDK_ROOT}/cmake/mosaico_host_components.cmake")
# MinGW has no standard aligned_alloc(); the SDK zlib host branch calls it, so
# back it with plain malloc exactly as the reference product does.
target_sources(mosaico_sdk_host_zlib PRIVATE host_compat.c)
target_include_directories(mosaico_sdk_host_zlib PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(mosaico_sdk_host_zlib PRIVATE aligned_alloc=mb_aligned_alloc)
target_compile_options(mosaico_sdk_host_zlib PRIVATE -include ${CMAKE_CURRENT_SOURCE_DIR}/host_compat.h)

set(FIXTURES "${CMAKE_CURRENT_SOURCE_DIR}/fixtures")

# Pure model: parsing, merging, goal diffing, polling cadence, burn-in guard.
add_executable(score_logic_test
    test_parse.c
    "${PRODUCT_ROOT}/main/score_model.c"
    "${PRODUCT_ROOT}/main/score_parse.c")
set_property(TARGET score_logic_test PROPERTY C_STANDARD 11)
target_compile_options(score_logic_test PRIVATE -Wall -Wextra -Werror -UNDEBUG)
target_compile_definitions(score_logic_test PRIVATE
    SCORE_TEST_FIXTURES="${FIXTURES}")
target_include_directories(score_logic_test PRIVATE "${PRODUCT_ROOT}/main")
add_test(NAME score_logic COMMAND score_logic_test)

# Renderer + app integration: real frames, guard behaviour, goal alert.
add_executable(score_view_test
    test_view.c
    "${PRODUCT_ROOT}/main/score_app.c"
    "${PRODUCT_ROOT}/main/score_render.c"
    "${PRODUCT_ROOT}/main/score8_render.c"
    "${PRODUCT_ROOT}/main/score8_board.c"
    "${PRODUCT_ROOT}/main/score8_cn_font.c"
    "${PRODUCT_ROOT}/main/score_model.c"
    "${PRODUCT_ROOT}/main/score_parse.c"
    "${PRODUCT_ROOT}/main/score_net.c"
    "${PRODUCT_ROOT}/main/score_alert.c"
    "${PRODUCT_ROOT}/main/score_led.c"
    "${PRODUCT_ROOT}/main/png_decode.c")
set_property(TARGET score_view_test PROPERTY C_STANDARD 11)
target_compile_options(score_view_test PRIVATE -Wall -Wextra -Werror -UNDEBUG)
target_compile_definitions(score_view_test PRIVATE
    SC_LED_HOST=1
    SCORE_TEST_FIXTURES="${FIXTURES}"
    SCORE_TEST_OUT="${CMAKE_CURRENT_BINARY_DIR}")
target_include_directories(score_view_test PRIVATE
    "${PRODUCT_ROOT}/main"
    "${CORE}/include"
    "${MOSAICO_IDEA_SDK_ROOT}/components/mosaico_gfx/include"
    "${MOSAICO_IDEA_SDK_ROOT}/components/mosaico_canvas_font/include"
    "${MOSAICO_IDEA_SDK_ROOT}/components/mosaico_fonts/include"
    "${MOSAICO_IDEA_SDK_ROOT}/components/mosaico_zlib/include"
    "${MOSAICO_IDEA_SDK_ROOT}/components/mosaico_board/include")
target_link_libraries(score_view_test PRIVATE
    mosaico::gfx
    mosaico::canvas_font)
add_test(NAME score_view COMMAND score_view_test)

add_executable(score_led_unit_test
    test_led_clock.c
    "${PRODUCT_ROOT}/main/score_led.c")
set_property(TARGET score_led_unit_test PROPERTY C_STANDARD 11)
target_compile_options(score_led_unit_test PRIVATE -Wall -Wextra -Werror -UNDEBUG)
target_compile_definitions(score_led_unit_test PRIVATE SC_LED_HOST=1)
target_include_directories(score_led_unit_test PRIVATE "${PRODUCT_ROOT}/main")
add_test(NAME score_led_unit COMMAND score_led_unit_test)

add_executable(score_recovery_auth_test
    test_recovery_auth.c
    "${PRODUCT_ROOT}/main/score_recovery_auth.c")
set_property(TARGET score_recovery_auth_test PROPERTY C_STANDARD 11)
target_compile_options(score_recovery_auth_test PRIVATE -Wall -Wextra -Werror -UNDEBUG)
target_include_directories(score_recovery_auth_test PRIVATE "${PRODUCT_ROOT}/main")
add_test(NAME score_recovery_auth COMMAND score_recovery_auth_test)
# The host build reads club badges from disk instead of the flash table the
# firmware uses, so point it at the same dist/crest the widget ships. Without
# this every badge slot falls back to a first-character tile.
set_tests_properties(score_view PROPERTIES
    ENVIRONMENT "SCORE_CREST_DIR=${PRODUCT_ROOT}/dist/crest")
