add_executable(integration_tests
    test_replay_invariants.cpp
    test_sim_determinism.cpp
)

target_link_libraries(integration_tests PRIVATE
  lobster::engine
  lobster::sim
  lobster::warnings
  GTest::gtest_main
)

target_compile_definitions(integration_tests PRIVATE
  LOBSTER_FIXTURE_DIR="${PROJECT_SOURCE_DIR}/data/fixtures")

include(GoogleTest)
gtest_discover_tests(integration_tests)


