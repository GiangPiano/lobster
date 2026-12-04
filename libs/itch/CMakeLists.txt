add_library(lobster_itch STATIC
  include/src/file_source.cpp
)
add_library(lobster::itch ALIAS lobster_itch)

target_include_directories(lobster_itch PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

target_link_libraries(lobster_itch PUBLIC lobster::core)

if(LOBSTER_BUILD_TESTS)
    add_subdirectory(tests)
endif()

