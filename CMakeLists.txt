cmake_minimum_required(VERSION 3.20)

project(Anteiku VERSION 1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_compile_options(-Wall -Wextra -Wpedantic -O3)

find_package(Threads REQUIRED)
find_package(OpenSSL REQUIRED)

add_executable(Anteiku
                src/anteiku.cpp)

target_include_directories(Anteiku PRIVATE
                            ${CMAKE_CURRENT_SOURCE_DIR}/include)


target_link_libraries(Anteiku
                        Threads::Threads)