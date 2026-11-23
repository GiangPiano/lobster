add_executable(core_tests test_fixed_point.cpp)
target_link_libraries(core_tests PRIVATE
    lobster::core
    lobster::warnings
    GTest::gtest_main
)

include(GoogleTest)
gtest_discover_tests(core_tests)
