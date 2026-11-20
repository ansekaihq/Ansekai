cmake_minimum_required(VERSION 3.24)

# The Godot plugin of Ansekai: a GDExtension on the native SDK, which is built into it so every platform has one file
project(ansekai_godot LANGUAGES C CXX)

include(FetchContent)

# godot-cpp picks the C runtime of Visual Studio, the parts that ask for an old CMake (Mbed TLS) take the same one
set(CMAKE_POLICY_DEFAULT_CMP0091 NEW)

# 4.5 is the newest API godot-cpp has a release of, an extension built on it runs in 4.5 and every Godot after it
FetchContent_Declare(
    godot_cpp
    GIT_REPOSITORY https://github.com/godotengine/godot-cpp
    GIT_TAG godot-4.5-stable
    GIT_SHALLOW TRUE
)
# Its headers are not ours, our warnings stay on our code
set(GODOTCPP_SYSTEM_HEADERS ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(godot_cpp)

# The native SDK as a static part of this library, without its programs for tests
set(ANSEKAI_SHARED OFF CACHE BOOL "" FORCE)
set(ANSEKAI_EXAMPLES OFF CACHE BOOL "" FORCE)
add_subdirectory(../native native)

add_library(ansekai_godot SHARED
    src/register_types.cpp
    src/client.cpp
    src/request.cpp
    src/room.cpp
    src/subscription.cpp
    src/timeline.cpp
    src/wire.cpp
)
target_include_directories(ansekai_godot PRIVATE src)
target_link_libraries(ansekai_godot PRIVATE godot-cpp ansekai)

get_target_property(ANSEKAI_GODOT_SUFFIX godot-cpp GODOTCPP_SUFFIX)

# The demo project carries the plugin, a build puts its library there
set(ANSEKAI_GODOT_OUT "${CMAKE_CURRENT_SOURCE_DIR}/demo/addons/ansekai/bin")

set_target_properties(ansekai_godot PROPERTIES
    CXX_STANDARD 17
    CXX_EXTENSIONS OFF
    CXX_VISIBILITY_PRESET hidden
    POSITION_INDEPENDENT_CODE ON
    PREFIX "lib"
    OUTPUT_NAME "ansekai${ANSEKAI_GODOT_SUFFIX}"
    LIBRARY_OUTPUT_DIRECTORY "$<1:${ANSEKAI_GODOT_OUT}>"
    RUNTIME_OUTPUT_DIRECTORY "$<1:${ANSEKAI_GODOT_OUT}>"
)

# Only the entry Godot calls leaves the library, Godot has its own Mbed TLS and the one inside must not meet it
if(APPLE)
    # A Mac loads a framework or a plain dylib, Godot finds this one by the name in ansekai.gdextension
    set_target_properties(ansekai_godot PROPERTIES SUFFIX ".dylib")
    target_link_options(ansekai_godot PRIVATE "LINKER:-exported_symbols_list,${CMAKE_CURRENT_SOURCE_DIR}/src/exports.txt")
elseif(NOT WIN32)
    target_link_options(ansekai_godot PRIVATE "LINKER:--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/exports.map")
endif()

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(ansekai_godot PRIVATE -Wall -Wextra)
endif()
