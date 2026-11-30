add_executable(core_tests test_types.cpp test_clock.cpp test_spsc.cpp)
target_link_libraries(core_tests PRIVATE
    lobster::core
    lobster::warnings
    GTest::gtest_main
)

include(GoogleTest)
gtest_discover_tests(core_tests)
