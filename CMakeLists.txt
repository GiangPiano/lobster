cmake_minimum_required(VERSION 4.0)
project(lobster VERSION 0.1.0
                DESCRIPTION "Limited Order Book Simulation & Transaction Execution Runtime"
                LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

option(LOBSTER_BUILD_TESTS          "Build unit and integration tests" ON)
option(LOBSTER_BUILD_EXAMPLES       "Build example executables" OFF)
option(LOBSTER_BUILD_BENCHMARKS     "Build Google Benchmark targets" OFF)
option(LOBSTER_ENABLE_PCAP          "Enable libpcap market data source" OFF)
option(LOBSTER_ENABLE_LIVE          "Build live_runner skeleton" OFF)

include(CompilerWarnings)
include(Sanitizers)
include(Dependencies)

if(LOBSTER_BUILD_TESTS)
    enable_testing()
endif()

if(LOBSTER_BUILD_EXAMPLES)
    add_subdirectory(examples)
endif()

add_subdirectory(libs)

# if(LOBSTER_BUILD_BENCHMARKS)
#     add_subdirectory(extras/benchmarks)
# endif()
