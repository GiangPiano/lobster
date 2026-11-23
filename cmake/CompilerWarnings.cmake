add_library(lobster_warnings INTERFACE)

add_library(lobster::warnings ALIAS lobster_warnings)

if(MSVC)
    target_compile_options(lobster_warnings INTERFACE
        /W4
        /WX
        /permissive-
    )
else()
    target_compile_options(lobster_warnings INTERFACE
        -Wall
        -Wextra
        -Wpedantic
        -Wshadow
        -Wnon-virtual-dtor
        -Wold-style-cast
        -Wcast-align
        -Wunused
        -Woverloaded-virtual
        -Wconversion
        -Wsign-conversion
        -Wnull-dereference
        -Wdouble-promotion
        -Wformat=2
        -Werror
    )

    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU")
        target_compile_options(lobster_warnings INTERFACE
            -Wmisleading-indentation
            -Wduplicated-cond
            -Wduplicated-branches
            -Wlogical-op
            -Wuseless-cast
        )
    endif()
endif()

