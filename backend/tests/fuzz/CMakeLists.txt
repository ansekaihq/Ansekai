# Fuzzing with libFuzzer, only with clang and ANSEKAI_FUZZ: the whole build takes the sanitizers and the coverage of the fuzzer
# cmake -B build-fuzz -G Ninja -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ -DANSEKAI_FUZZ=ON
# build-fuzz/tests/fuzz/http_request_fuzz -max_total_time=600 corpus/http_request
function(ansekai_add_fuzzer name)
    add_executable(${name} ${name}.cpp)
    target_link_libraries(${name} PRIVATE ansekai_core)
    target_compile_options(${name} PRIVATE -Wall -Wextra)
    target_link_options(${name} PRIVATE -fsanitize=fuzzer)
endfunction()

ansekai_add_fuzzer(http_request_fuzz)
ansekai_add_fuzzer(websocket_fuzz)
ansekai_add_fuzzer(wire_fuzz)
