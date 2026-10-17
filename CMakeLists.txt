cmake_minimum_required(VERSION 3.20)

project(Anteiku VERSION 1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

include(FetchContent)

# Git Libraries
# FMT
FetchContent_Declare(
  fmt
  GIT_REPOSITORY https://github.com/fmtlib/fmt.git
  GIT_TAG        10.2.1
)
FetchContent_MakeAvailable(fmt)

# Dotenv
FetchContent_Declare(
  dotenv
  GIT_REPOSITORY https://github.com/wyrexdev/Dotenv
  GIT_TAG        master
)
FetchContent_MakeAvailable(dotenv)

add_compile_options(-Wall -Wextra -Wpedantic -O3)

find_package(Threads REQUIRED)
find_package(OpenSSL REQUIRED)
find_package(PkgConfig REQUIRED)

pkg_check_modules(URING REQUIRED IMPORTED_TARGET liburing)

file(GLOB_RECURSE SOURCES "src/*.cpp")
file(GLOB_RECURSE HEADERS "include/*.hpp")

add_executable(Anteiku ${SOURCES} ${HEADERS})
target_include_directories(Anteiku PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(Anteiku
    PRIVATE
        Threads::Threads
        fmt::fmt
        PkgConfig::URING
        Dotenv
        cassandra
        OpenSSL::SSL
        OpenSSL::Crypto
)

file(GLOB_RECURSE FFI_SOURCES "ffi/*.cpp")
file(GLOB_RECURSE FFI_HEADERS "ffi/*.hpp")

add_library(AnteikuShared SHARED 
    ${SOURCES} 
    ${HEADERS}
    ${FFI_SOURCES}
    ${FFI_HEADERS}
)

target_include_directories(AnteikuShared PUBLIC 
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/ffi
)

target_include_directories(AnteikuShared PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(AnteikuShared
    PRIVATE
        Threads::Threads
        fmt::fmt
        PkgConfig::URING
        cassandra
        OpenSSL::SSL
        OpenSSL::Crypto
)