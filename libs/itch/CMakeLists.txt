add_library(lobster_itch INTERFACE)
add_library(lobster::itch ALIAS lobster_itch)

target_include_directories(lobster_core INTERFACE
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

if(LOBSTER_BUILD_TESTS)
    add_subdirectory(tests)
endif()

