add_executable(itch_tests test_messages.cpp)
target_link_libraries(itch_tests PRIVATE
    lobster::core
    lobster::itch
    lobster::warnings
    GTest::gtest_main
)

include(GoogleTest)
gtest_discover_tests(itch_tests)

