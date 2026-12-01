# Built as an ESP-IDF component for the firmware and as a static library for the simulator.
set(CORE_SRCS
    src/app.c src/frames.c src/hop.c src/lz4.c src/manifest.c src/menu.c src/pack.c src/pet.c src/ppk.c src/player.c src/runner.c src/scene.c src/sound.c)

if(ESP_PLATFORM)
    idf_component_register(SRCS ${CORE_SRCS} INCLUDE_DIRS include REQUIRES lvgl__lvgl espressif__cjson)
    return()
endif()

add_library(pocketpal_core STATIC ${CORE_SRCS})
target_include_directories(pocketpal_core PUBLIC include)
target_link_libraries(pocketpal_core PUBLIC lvgl cjson)
