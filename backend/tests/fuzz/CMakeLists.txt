# Fuzzing with libFuzzer, only with clang and ANSEKAI_FUZZ: the whole build takes the sanitizers and the coverage of the fuzzer
# cmake -B build-fuzz -G Ninja -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ -DANSEKAI_FUZZ=ON
# build-fuzz/tests/fuzz/http_request_fuzz -max_total_time=600 corpus/http_request
# The code of games: physics_fuzz writes calls of the physics API with any numbers, luau_fuzz runs any code in the sandbox
# build-fuzz/tests/fuzz/physics_fuzz -max_len=1024 -timeout=10 corpus/physics
# build-fuzz/tests/fuzz/luau_fuzz -max_len=2048 -timeout=10 -dict=tests/fuzz/luau.dict corpus/luau tests/fuzz/seeds/luau
# The pictures of mails: build-fuzz/tests/fuzz/picture_fuzz -max_len=2048 corpus/picture
# The file of a world as the panel saves it: build-fuzz/tests/fuzz/world_fuzz -max_len=2048 -dict=tests/fuzz/world.dict corpus/world tests/fuzz/seeds/world
function(ansekai_add_fuzzer name)
    add_executable(${name} ${name}.cpp)
    target_link_libraries(${name} PRIVATE ansekai_core)
    target_compile_options(${name} PRIVATE -Wall -Wextra)
    target_link_options(${name} PRIVATE -fsanitize=fuzzer)
endfunction()

ansekai_add_fuzzer(http_request_fuzz)
ansekai_add_fuzzer(websocket_fuzz)
ansekai_add_fuzzer(wire_fuzz)
ansekai_add_fuzzer(physics_fuzz)
ansekai_add_fuzzer(luau_fuzz)
ansekai_add_fuzzer(world_fuzz)
ansekai_add_fuzzer(picture_fuzz)
