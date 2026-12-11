add_executable(onethou_tests tests.cpp)
target_link_libraries(onethou_tests PRIVATE onethou_core onethou_flags)
add_test(NAME onethou_tests COMMAND onethou_tests)
