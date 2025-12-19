cmake_minimum_required(VERSION 3.25)
project(anteiku VERSION 0.1.0 LANGUAGES CXX)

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

# Files of the Storage module live in Kakuhou, it sits next to Kagune and uses the same loops
# The sanitizer options above reach it too
set(KAKUHOU_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../Kakuhou" CACHE PATH "Path of the Kakuhou source")
add_subdirectory(${KAKUHOU_DIR} kakuhou)

file(GLOB_RECURSE ANTEIKU_SOURCES CONFIGURE_DEPENDS src/*.cpp) # Find the all sources
list(REMOVE_ITEM ANTEIKU_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp)

find_package(Threads REQUIRED)
find_package(OpenSSL 3.2 REQUIRED) # Argon2 comes with 3.2
find_package(PkgConfig REQUIRED)
pkg_check_modules(PQ REQUIRED IMPORTED_TARGET libpq)
pkg_check_modules(CURL REQUIRED IMPORTED_TARGET libcurl)
pkg_check_modules(CASSANDRA REQUIRED IMPORTED_TARGET cassandra) # The driver of DataStax, it talks to ScyllaDB

include(FetchContent)
FetchContent_Declare(
    nlohmann_json
    URL https://github.com/nlohmann/json/releases/download/v3.12.0/json.tar.xz
    URL_HASH SHA256=42f6e95cad6ec532fd372391373363b62a14af6d771056dbfc86160e6dfff7aa
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(nlohmann_json)

# Plugins run in Luau, only its interpreter is built, nothing here makes machine code
set(LUAU_BUILD_CLI OFF CACHE BOOL "" FORCE)
set(LUAU_BUILD_TESTS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    luau
    URL https://github.com/luau-lang/luau/archive/refs/tags/0.746.tar.gz
    URL_HASH SHA256=5bdfb1fb6f5bbd0af7056ba07f4e91043dd5615a7a9a61ed1498f8f67b991ac1
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    EXCLUDE_FROM_ALL
)
FetchContent_MakeAvailable(luau)

add_library(anteiku_core STATIC ${ANTEIKU_SOURCES})

target_include_directories(anteiku_core PUBLIC include)
target_link_libraries(anteiku_core PUBLIC kagune kakuhou Threads::Threads OpenSSL::SSL OpenSSL::Crypto PkgConfig::PQ PkgConfig::CURL PkgConfig::CASSANDRA nlohmann_json::nlohmann_json Luau.VM Luau.Compiler)
target_compile_options(anteiku_core PRIVATE -Wall -Wextra)
target_compile_definitions(anteiku_core PRIVATE ANTEIKU_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_definitions(anteiku_core PUBLIC ANTEIKU_VERSION="${PROJECT_VERSION}") # Members tell each other which build they run

add_executable(anteiku src/main.cpp)

target_link_libraries(anteiku PRIVATE anteiku_core)
target_compile_options(anteiku PRIVATE -Wall -Wextra)
target_compile_definitions(anteiku PRIVATE ANTEIKU_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")

enable_testing()
add_subdirectory(tests)
