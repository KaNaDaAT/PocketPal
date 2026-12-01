cmake_minimum_required(VERSION 3.22)

# Releases set the version from the tag. Otherwise ESP-IDF takes it from git describe.
if(DEFINED ENV{POCKETPAL_VERSION})
    set(PROJECT_VER $ENV{POCKETPAL_VERSION})
endif()
set(EXTRA_COMPONENT_DIRS ${CMAKE_CURRENT_LIST_DIR}/../core)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(pocketpal)
