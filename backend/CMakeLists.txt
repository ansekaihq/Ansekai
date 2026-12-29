cmake_minimum_required(VERSION 3.25)
project(ansekai VERSION 1.25.0 LANGUAGES CXX)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Tsunagi lives next to this repository
set(TSUNAGI_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../Tsunagi" CACHE PATH "Path of the Tsunagi source")

# Tsunagi leaves this choice to the project that uses it
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)

# Fuzzers need the sanitizers and the coverage of libFuzzer in everything they reach, clang only
option(ANSEKAI_FUZZ "Build the fuzzers of tests/fuzz" OFF)
if(ANSEKAI_FUZZ)
    set(TSUNAGI_SANITIZE ON CACHE BOOL "" FORCE)
    add_compile_options(-fsanitize=fuzzer-no-link)
endif()

# Sanitizers must reach this project too, or it can't link with a sanitized Tsunagi
option(TSUNAGI_SANITIZE "Build with address and undefined behavior sanitizers" OFF)
if(TSUNAGI_SANITIZE)
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
endif()

add_subdirectory(${TSUNAGI_DIR} tsunagi)

# Files of the Storage module live in Kura, it sits next to Tsunagi and uses the same loops
# The sanitizer options above reach it too
set(KURA_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../Kura" CACHE PATH "Path of the Kura source")
add_subdirectory(${KURA_DIR} kura)

file(GLOB_RECURSE ANSEKAI_SOURCES CONFIGURE_DEPENDS src/*.cpp) # Find the all sources
list(REMOVE_ITEM ANSEKAI_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp)

find_package(Threads REQUIRED)
find_package(OpenSSL 3.2 REQUIRED) # Argon2 comes with 3.2
find_package(ZLIB REQUIRED)         # The pictures of mails
find_package(PkgConfig REQUIRED)
pkg_check_modules(PQ REQUIRED IMPORTED_TARGET libpq)
pkg_check_modules(CURL REQUIRED IMPORTED_TARGET libcurl)
pkg_check_modules(QUIC REQUIRED IMPORTED_TARGET libngtcp2 libngtcp2_crypto_ossl libnghttp3) # WebTransport, HTTP/3 over QUIC with the TLS of OpenSSL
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
    PATCH_COMMAND ${CMAKE_COMMAND} -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/luau-saturate.cmake
    COMMAND ${CMAKE_COMMAND} -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/luau-time.cmake
    EXCLUDE_FROM_ALL
)
FetchContent_MakeAvailable(luau)

# Physics for loops and plugins, single threaded inside the step of the code that asks for it
# Only SSE4.2 so it runs on any x86-64 server of the last decade, and the same steps give the same result on every one of them
set(USE_SSE4_1 ON CACHE BOOL "" FORCE)
set(USE_SSE4_2 ON CACHE BOOL "" FORCE)
foreach(option USE_AVX USE_AVX2 USE_AVX512 USE_LZCNT USE_TZCNT USE_F16C USE_FMADD GENERATE_DEBUG_SYMBOLS OVERRIDE_CXX_FLAGS ENABLE_ALL_WARNINGS
               DEBUG_RENDERER_IN_DEBUG_AND_RELEASE PROFILER_IN_DEBUG_AND_RELEASE ENABLE_OBJECT_STREAM ENABLE_INSTALL FLOATING_POINT_EXCEPTIONS_ENABLED
               INTERPROCEDURAL_OPTIMIZATION USE_ASSERTS)
    set(${option} OFF CACHE BOOL "" FORCE)
endforeach()
set(CROSS_PLATFORM_DETERMINISTIC ON CACHE BOOL "" FORCE)
# The vptr check of UBSan needs the type information of Jolt, a build without sanitizers keeps it out
set(CPP_RTTI_ENABLED ${TSUNAGI_SANITIZE} CACHE BOOL "" FORCE)
FetchContent_Declare(
    jolt
    URL https://github.com/jrouwe/JoltPhysics/archive/refs/tags/v5.3.0.tar.gz
    URL_HASH SHA256=e7f9621e480646c434150e1fbe3a9410f4ec4b04ffe54791e0678326b741b918
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    PATCH_COMMAND ${CMAKE_COMMAND} -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/jolt-trees.cmake
    SOURCE_SUBDIR Build
    EXCLUDE_FROM_ALL
)
FetchContent_MakeAvailable(jolt)

# Jolt calls a SimShapeFilterWrapper on a plain ShapeFilter on purpose. A suppression can't hide that check while every descriptor
# is in use, it needs a pipe to look at the memory and dies without one, so the check stays out of Jolt and in our code
if(TSUNAGI_SANITIZE)
    target_compile_options(Jolt PRIVATE -fno-sanitize=vptr)
endif()

# 2D physics, SSE2 only like Jolt keeps to old machines
set(BOX2D_AVX2 OFF CACHE BOOL "" FORCE)
set(BOX2D_SANITIZE OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    box2d
    URL https://github.com/erincatto/box2d/archive/refs/tags/v3.1.1.tar.gz
    URL_HASH SHA256=fb6ef914b50f4312d7d921a600eabc12318bb3c55a0b8c0b90608fa4488ef2e4
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    PATCH_COMMAND ${CMAKE_COMMAND} -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/box2d-pairs.cmake
    COMMAND ${CMAKE_COMMAND} -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/box2d-hits.cmake
    EXCLUDE_FROM_ALL
)
FetchContent_MakeAvailable(box2d)

# Box2D keeps every world of the process in one array, 128 by default would be every loop of a busy server
target_compile_definitions(box2d PRIVATE B2_MAX_WORLDS=4096)

add_library(ansekai_core STATIC ${ANSEKAI_SOURCES})

target_include_directories(ansekai_core PUBLIC include)
target_link_libraries(ansekai_core PUBLIC tsunagi kura Threads::Threads OpenSSL::SSL OpenSSL::Crypto ZLIB::ZLIB PkgConfig::PQ PkgConfig::CURL PkgConfig::QUIC PkgConfig::CASSANDRA nlohmann_json::nlohmann_json Luau.VM Luau.Compiler Jolt box2d)
target_compile_options(ansekai_core PRIVATE -Wall -Wextra)
target_compile_definitions(ansekai_core PRIVATE ANSEKAI_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_definitions(ansekai_core PUBLIC ANSEKAI_VERSION="${PROJECT_VERSION}") # Members tell each other which build they run

add_executable(ansekai src/main.cpp)

target_link_libraries(ansekai PRIVATE ansekai_core)
target_compile_options(ansekai PRIVATE -Wall -Wextra)
target_compile_definitions(ansekai PRIVATE ANSEKAI_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")

enable_testing()
add_subdirectory(tests)

if(ANSEKAI_FUZZ)
    add_subdirectory(tests/fuzz)
endif()
