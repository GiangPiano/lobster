add_library(lobster_core INTERFACE)
add_library(lobster::core ALIAS lobster_core)

target_include_directories(lobster_core INTERFACE
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

if(LOBSTER_BUILD_TESTS)
    add_subdirectory(tests)
endif()
