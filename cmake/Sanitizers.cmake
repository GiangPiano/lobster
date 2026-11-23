option(LOBSTER_ENABLE_SANITIZERS "Enable Address and UndefinedBehavior sanitizers" OFF)

add_library(lobster_sanitizers INTERFACE)

if(LOBSTER_ENABLE_SANITIZERS)
    if(MSVC)
        target_compile_options(lobster_sanitizers INTERFACE /fsanitize=address)
    else()
        target_compile_options(lobster_sanitizers INTERFACE
            -fsanitize=address,undefined
            -fno-omit-frame-pointer
            -fno-sanitize-recover=all
        )
        target_link_options(lobster_sanitizers INTERFACE
            -fsanitize=address,undefined
        )
    endif()
endif()

