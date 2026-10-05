cmake_minimum_required(VERSION 3.22)
project(pocketpal_sim C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

find_package(SDL2 REQUIRED CONFIG)

# LVGL picks up lv_conf.h from this directory.
include(FetchContent)
FetchContent_Declare(lvgl
    GIT_REPOSITORY https://github.com/lvgl/lvgl.git
    GIT_TAG v9.6.0  # keep in sync with core/idf_component.yml
    GIT_SHALLOW TRUE)
set(CONFIG_LV_BUILD_DEMOS OFF CACHE BOOL "" FORCE)
set(CONFIG_LV_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(CONFIG_LV_USE_THORVG OFF CACHE BOOL "" FORCE)
set(CONFIG_LV_USE_THORVG_INTERNAL OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(lvgl)
target_link_libraries(lvgl PUBLIC SDL2::SDL2)

add_subdirectory(../core core)

add_executable(pocketpal_sim src/main.c src/png_write.c)
target_link_libraries(pocketpal_sim PRIVATE pocketpal_core lvgl SDL2::SDL2)
