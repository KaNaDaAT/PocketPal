cmake_minimum_required(VERSION 3.22)
project(pocketpal_sim C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

find_package(SDL2 REQUIRED CONFIG)

# Versions: keep in sync with core/idf_component.yml.
include(FetchContent)
FetchContent_Declare(lvgl
    GIT_REPOSITORY https://github.com/lvgl/lvgl.git
    GIT_TAG v9.6.0
    GIT_SHALLOW TRUE)
FetchContent_Declare(cjson
    GIT_REPOSITORY https://github.com/DaveGamble/cJSON.git
    GIT_TAG v1.7.19
    GIT_SHALLOW TRUE
    SOURCE_SUBDIR no-cmake)

# LVGL picks up lv_conf.h from this directory.
set(CONFIG_LV_BUILD_DEMOS OFF CACHE BOOL "" FORCE)
set(CONFIG_LV_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(CONFIG_LV_USE_THORVG OFF CACHE BOOL "" FORCE)
set(CONFIG_LV_USE_THORVG_INTERNAL OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(lvgl cjson)
target_link_libraries(lvgl PUBLIC SDL2::SDL2)

add_library(cjson STATIC ${cjson_SOURCE_DIR}/cJSON.c)
target_include_directories(cjson PUBLIC ${cjson_SOURCE_DIR})

add_subdirectory(../core core)

add_executable(pocketpal_sim src/main.c src/controls.c src/hal_sim.c src/png_write.c src/script.c)
target_link_libraries(pocketpal_sim PRIVATE pocketpal_core lvgl SDL2::SDL2)

add_executable(pocketpal_tests tests/test_core.c src/hal_sim.c)
target_link_libraries(pocketpal_tests PRIVATE pocketpal_core)
