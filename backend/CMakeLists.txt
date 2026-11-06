cmake_minimum_required(VERSION 3.25)
project(anteiku LANGUAGES CXX)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Kagune lives next to this repository
set(KAGUNE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../Kagune" CACHE PATH "Path of the Kagune source")

# Kagune leaves this choice to the project that uses it
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)

add_subdirectory(${KAGUNE_DIR} kagune)

file(GLOB_RECURSE ANTEIKU_SOURCES CONFIGURE_DEPENDS src/*.cpp) # Find the all sources
list(REMOVE_ITEM ANTEIKU_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp)

find_package(Threads REQUIRED)

add_library(anteiku_core STATIC ${ANTEIKU_SOURCES})

target_include_directories(anteiku_core PUBLIC include)
target_link_libraries(anteiku_core PUBLIC kagune Threads::Threads)
target_compile_options(anteiku_core PRIVATE -Wall -Wextra)

add_executable(anteiku src/main.cpp)

target_link_libraries(anteiku PRIVATE anteiku_core)
target_compile_options(anteiku PRIVATE -Wall -Wextra)

enable_testing()
add_subdirectory(tests)
