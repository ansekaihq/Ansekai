cmake_minimum_required(VERSION 3.25)
project(anteiku LANGUAGES CXX)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Kagune lives next to this repository
set(KAGUNE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../Kagune" CACHE PATH "Path of the Kagune source")

# Kagune leaves this choice to the project that uses it
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)

# Sanitizers must reach this project too, or it can't link with a sanitized Kagune
option(KAGUNE_SANITIZE "Build with address and undefined behavior sanitizers" OFF)
if(KAGUNE_SANITIZE)
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
endif()

add_subdirectory(${KAGUNE_DIR} kagune)

file(GLOB_RECURSE ANTEIKU_SOURCES CONFIGURE_DEPENDS src/*.cpp) # Find the all sources
list(REMOVE_ITEM ANTEIKU_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp)

find_package(Threads REQUIRED)
find_package(OpenSSL 3.2 REQUIRED) # Argon2 comes with 3.2
find_package(PkgConfig REQUIRED)
pkg_check_modules(PQ REQUIRED IMPORTED_TARGET libpq)
pkg_check_modules(CURL REQUIRED IMPORTED_TARGET libcurl)

include(FetchContent)
FetchContent_Declare(
    nlohmann_json
    URL https://github.com/nlohmann/json/releases/download/v3.12.0/json.tar.xz
    URL_HASH SHA256=42f6e95cad6ec532fd372391373363b62a14af6d771056dbfc86160e6dfff7aa
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(nlohmann_json)

add_library(anteiku_core STATIC ${ANTEIKU_SOURCES})

target_include_directories(anteiku_core PUBLIC include)
target_link_libraries(anteiku_core PUBLIC kagune Threads::Threads OpenSSL::SSL OpenSSL::Crypto PkgConfig::PQ PkgConfig::CURL nlohmann_json::nlohmann_json)
target_compile_options(anteiku_core PRIVATE -Wall -Wextra)
target_compile_definitions(anteiku_core PRIVATE ANTEIKU_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(anteiku src/main.cpp)

target_link_libraries(anteiku PRIVATE anteiku_core)
target_compile_options(anteiku PRIVATE -Wall -Wextra)
target_compile_definitions(anteiku PRIVATE ANTEIKU_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")

enable_testing()
add_subdirectory(tests)
