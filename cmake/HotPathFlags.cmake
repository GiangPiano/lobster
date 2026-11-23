add_library(hotpath_flags INTERFACE)

if (NOT MSVC)
    target_compile_options(hotpath_flags INTERFACE
        -fno-exceptions
        -fno-rtti
        $<$<CONFIG:Release>:-O3 -march=native -DNDEBUG>
    )
endif()
