function(ansekai_add_test name source)
    add_executable(${name} ${source})
    target_link_libraries(${name} PRIVATE ansekai_core)
    target_compile_options(${name} PRIVATE -Wall -Wextra)

    add_test(NAME ${name} COMMAND ${name})
endfunction()

ansekai_add_test(http_test http_test.cpp)
ansekai_add_test(auth_test auth_test.cpp)
ansekai_add_test(limits_test limits_test.cpp)
ansekai_add_test(tokens_test tokens_test.cpp)
ansekai_add_test(realtime_test realtime_test.cpp)
ansekai_add_test(rooms_test rooms_test.cpp)
ansekai_add_test(billing_test billing_test.cpp)
ansekai_add_test(thread_pool_test thread_pool_test.cpp)
ansekai_add_test(link_test link_test.cpp)
ansekai_add_test(shares_test shares_test.cpp)
ansekai_add_test(cache_test cache_test.cpp)
ansekai_add_test(members_test members_test.cpp)
ansekai_add_test(code_test code_test.cpp)
ansekai_add_test(game_mail_test game_mail_test.cpp)
ansekai_add_test(mail_pictures_test mail_pictures_test.cpp)
ansekai_add_test(docs_search_test docs_search_test.cpp)

# A build with a sanitizer keeps the signals for itself
if(NOT TSUNAGI_SANITIZE)
    ansekai_add_test(crashes_test crashes_test.cpp)
endif()

# Needs a local PostgreSQL that trusts the postgres user
find_package(Python3 COMPONENTS Interpreter REQUIRED)
add_test(NAME e2e COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/e2e $<TARGET_FILE:ansekai>)
set_tests_properties(e2e PROPERTIES TIMEOUT 900)
