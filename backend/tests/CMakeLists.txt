add_executable(http_test http_test.cpp)

target_link_libraries(http_test PRIVATE anteiku_core)
target_compile_options(http_test PRIVATE -Wall -Wextra)

add_test(NAME http_test COMMAND http_test)
