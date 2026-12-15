include_guard()

# Options that should apply to every target in the extension subtree,
# including the vendored libraries. Keep this list limited to compatibility
# and binary-interface options rather than warnings.
if(MSVC)
    add_compile_options(/utf-8)
else()
    add_compile_options(
        -fvisibility=hidden
        $<$<COMPILE_LANGUAGE:CXX>:-fvisibility-inlines-hidden>
        $<$<COMPILE_LANGUAGE:OBJCXX>:-fvisibility-inlines-hidden>
    )
    # align 16KB so for android
    if (ANDROID)
        add_link_options(
            -Wl,-z,max-page-size=16384,
            # Align TLS (thread-local storage) sections to 16 KB to prevent crashes in __emutls_get_address
            -Wl,-z,common-page-size=16384
        )
    endif()
endif()

# Add options specific to an extension target. Keeping these target-local
# prevents warning policy and Android linker options from leaking into the
# vendored dependencies.
function(AddBuildOptions TARGET_NAME)
    if(NOT TARGET "${TARGET_NAME}")
        message(FATAL_ERROR "AddBuildOptions: target '${TARGET_NAME}' does not exist")
    endif()

    if(MSVC)
        target_compile_options("${TARGET_NAME}" PRIVATE
            # /W4
            /permissive-
            /Zc:__cplusplus
        )

        target_link_options("${TARGET_NAME}" PRIVATE
            $<$<OR:$<CONFIG:Release>,$<CONFIG:RelWithDebInfo>>:/INCREMENTAL:NO>
            $<$<OR:$<CONFIG:Release>,$<CONFIG:RelWithDebInfo>>:/OPT:REF>
            $<$<OR:$<CONFIG:Release>,$<CONFIG:RelWithDebInfo>>:/OPT:ICF>
        )
    elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
        target_compile_options("${TARGET_NAME}" PRIVATE
            # -Wall
            # -Wextra
            # -Wpedantic
            -ffunction-sections
            -fdata-sections
            $<$<NOT:$<CONFIG:Debug>>:-fomit-frame-pointer>
        )

        if(ANDROID)
            target_link_options("${TARGET_NAME}" PRIVATE
                -Wl,--gc-sections
                -Wl,--no-undefined
            )
        endif()
    endif()
endfunction()
