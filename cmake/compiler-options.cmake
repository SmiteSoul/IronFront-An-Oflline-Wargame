# Shared compiler flags emphasizing portability, strict warnings, and
# zero requirement for SSE2/AVX on 32-bit x86 Windows 7 SP1 targets.

function(engine_apply_compiler_options target_name)
    if(MSVC)
        target_compile_options(${target_name} PRIVATE
            /W4
            /permissive-
            /utf-8
            /EHsc
        )
        if(ENGINE_WARNINGS_AS_ERRORS)
            target_compile_options(${target_name} PRIVATE /WX)
        endif()

        # Explicit IA-32 codegen: do NOT emit SSE/SSE2/AVX instructions on x86 32-bit.
        if(CMAKE_SIZEOF_VOID_P EQUAL 4 OR CMAKE_GENERATOR_PLATFORM STREQUAL "Win32")
            target_compile_options(${target_name} PRIVATE /arch:IA32)
        endif()

        # Avoid requiring an external VC++ Redistributable installer on Win7 SP1.
        if(ENGINE_STATIC_RUNTIME)
            set_property(TARGET ${target_name} PROPERTY
                MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
        endif()
    else()
        target_compile_options(${target_name} PRIVATE
            -Wall
            -Wextra
            -Wpedantic
            -Wshadow
            -Wconversion
        )
        if(ENGINE_WARNINGS_AS_ERRORS)
            target_compile_options(${target_name} PRIVATE -Werror)
        endif()

        # On 32-bit x86 GCC/MinGW targets, avoid SSE2/AVX instructions so the
        # binary runs on older single-core processors lacking SSE2 guarantees.
        if(WIN32 AND NOT EMSCRIPTEN AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(i[3-6]86|x86)$")
            target_compile_options(${target_name} PRIVATE
                -march=i686
                -mtune=generic
                -mno-sse
                -mno-sse2
                -mno-avx
                -mfpmath=387
            )
        endif()

        # Statically link libstdc++ and libgcc on MinGW so the .exe is standalone
        # on clean Windows 7 SP1 machines without extra runtime DLLs.
        if(MINGW AND ENGINE_STATIC_RUNTIME)
            target_link_options(${target_name} PRIVATE
                -static-libgcc
                -static-libstdc++
                -static
            )
        endif()
    endif()
endfunction()
