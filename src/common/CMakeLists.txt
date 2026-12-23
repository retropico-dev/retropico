cmake_minimum_required(VERSION 3.13)
#set(CMAKE_VERBOSE_MAKEFILE ON CACHE BOOL "ON")

project(retropico-common)

# set source files
file(GLOB SOURCES
        ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/widgets/*.cpp
)
set(INCLUDES ${CMAKE_CURRENT_SOURCE_DIR})
set(FLAGS)
if (PICO_USE_BOOTLOADER)
    # started by the bootloader, which handles the power-on keys
    list(APPEND FLAGS RETROPICO_BOOTLOADER)
endif ()

####################
# InfoNES binary
####################
add_library(${PROJECT_NAME} ${SOURCES})
target_include_directories(${PROJECT_NAME} PUBLIC ${INCLUDES})
target_compile_definitions(${PROJECT_NAME} PUBLIC ${FLAGS})
target_link_libraries(${PROJECT_NAME} PUBLIC pico2d-skeleton)
