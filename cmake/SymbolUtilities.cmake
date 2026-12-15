# Breakpad symbol generation and install rules.
#
# AddSymbolUtilities(<target>) attaches dump_syms as a POST_BUILD step of the
# target and adds install() rules for the target, its debug info, and the
# generated .sym file. Requires PROJECT_VERSION and CMAKE_INSTALL_PREFIX.
include_guard()

set(ARCH )
if (WIN32)
    if (MSVC)
        set(ARCH ${MSVC_CXX_ARCHITECTURE_ID})
    elseif (CMAKE_SIZEOF_VOID_P EQUAL 8)
        set(ARCH x64)
    else()
        set(ARCH x86)
    endif()
elseif (IOS)
    set (ARCH ${CMAKE_OSX_ARCHITECTURES})
elseif (ANDROID)
    set (ARCH ${CMAKE_ANDROID_ARCH_ABI})
else()
    set(ARCH ${CMAKE_SYSTEM_PROCESSOR})
endif()
string(TOLOWER "${ARCH}" ARCH)

set(INSTALL_DIR_NO_PREFIX ${PROJECT_VERSION}/${CMAKE_SYSTEM_NAME}/${CMAKE_BUILD_TYPE}/${ARCH})

set(DUMP_SYMS_EXE ${CMAKE_CURRENT_LIST_DIR}/../tools/dump/${CMAKE_HOST_SYSTEM_NAME}/dump_syms)
if(${CMAKE_HOST_SYSTEM_NAME} STREQUAL "Windows" AND MSVC)
    string( APPEND DUMP_SYMS_EXE ".exe")
else()
    # Ensure tool is executable on non-Windows hosts
    if(EXISTS ${DUMP_SYMS_EXE})
        file(CHMOD ${DUMP_SYMS_EXE} OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
    endif()
endif()
set(INSTALL_DIR ${CMAKE_INSTALL_PREFIX}/${INSTALL_DIR_NO_PREFIX})
set(STRIP_DIR   ${CMAKE_INSTALL_PREFIX}/${PROJECT_VERSION}/${CMAKE_SYSTEM_NAME}/StripRel/${ARCH})
set(SYM_DIR     ${CMAKE_INSTALL_PREFIX}/${PROJECT_VERSION}/${CMAKE_SYSTEM_NAME}/sym/${ARCH})

# Add symbol generation and install rules for <target>:
#   install(TARGETS <target> DESTINATION ${INSTALL_DIR_NO_PREFIX})
#   POST_BUILD: dump_syms writes <target>.sym next to the build output
#   install(FILES <target>.sym [<target>.pdb]) DESTINATION ${SYM_DIR}
#
# Windows dumps the linker's PDB; Android, Linux, and macOS dump the binary
# directly; iOS first produces the dSYM bundle, dumps it, then removes the
# bundle again. MinGW, iOS, and Android also get a StripDebugInfo target that
# copies a stripped binary into STRIP_DIR.
function(AddSymbolUtilities target)
    if (NOT TARGET "${target}")
        message(FATAL_ERROR "AddSymbolUtilities: target '${target}' does not exist")
    endif()

    set(sym_file "${CMAKE_CURRENT_BINARY_DIR}/${target}.sym")
    set(symbols_generated FALSE)

    install(TARGETS "${target}" DESTINATION "${INSTALL_DIR_NO_PREFIX}")

    if (WIN32 AND MSVC)
        # dump_syms reads the linker's PDB, so this only works for MSVC; MinGW
        # builds have neither a PDB nor breakpad support.
        set(symbols_generated TRUE)
        add_custom_command(TARGET "${target}" POST_BUILD
            # windows 下 dump_syms 需要设置编码为 utf-8，并且将换行符替换为 unix 格式
            COMMAND chcp 65001
            COMMAND "${DUMP_SYMS_EXE}" "$<TARGET_PDB_FILE:${target}>" > "${sym_file}"
            COMMENT "Generating breakpad symbols for ${target}"
            VERBATIM
        )
        install(FILES "$<TARGET_PDB_FILE:${target}>" DESTINATION "${SYM_DIR}" OPTIONAL)
    elseif (WIN32)
        get_target_property(target_type "${target}" TYPE)
        set(target_postfix exe)
        if (target_type STREQUAL "SHARED_LIBRARY")
            set(target_postfix dll)
        endif()
        add_custom_target(StripDebugInfo
            WORKING_DIRECTORY "${INSTALL_DIR}"
            USES_TERMINAL
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${STRIP_DIR}"
            COMMAND "${CMAKE_STRIP}" -s "${target}.${target_postfix}" -o "${STRIP_DIR}/${target}.${target_postfix}"
            DEPENDS install
        )
    elseif (IOS)
        set(symbols_generated TRUE)
        set(dsym_dir "${CMAKE_CURRENT_BINARY_DIR}/${target}.dSYM")
        add_custom_command(TARGET "${target}" POST_BUILD
            COMMAND dsymutil "$<TARGET_FILE:${target}>" -o "${dsym_dir}"
            COMMAND "${DUMP_SYMS_EXE}" "${dsym_dir}" > "${sym_file}"
            COMMAND "${CMAKE_COMMAND}" -E remove_directory "${dsym_dir}"
            COMMENT "Generating breakpad symbols for ${target}"
            VERBATIM
        )
        add_custom_target(StripDebugInfo
            WORKING_DIRECTORY "${INSTALL_DIR}"
            USES_TERMINAL
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${STRIP_DIR}"
            COMMAND "${CMAKE_STRIP}" -rSx "${target}" -o "${STRIP_DIR}/${target}"
            DEPENDS install
        )
    else()
        # Android, Linux, and macOS: dump the ELF/Mach-O binary directly.
        set(symbols_generated TRUE)
        add_custom_command(TARGET "${target}" POST_BUILD
            COMMAND "${DUMP_SYMS_EXE}" "$<TARGET_FILE:${target}>" > "${sym_file}"
            COMMENT "Generating breakpad symbols for ${target}"
            VERBATIM
        )
        if (ANDROID)
            add_custom_target(StripDebugInfo
                WORKING_DIRECTORY "${INSTALL_DIR}"
                USES_TERMINAL
                COMMAND "${CMAKE_COMMAND}" -E make_directory "${STRIP_DIR}"
                COMMAND "${CMAKE_STRIP}" -s "lib${target}.so" -o "${STRIP_DIR}/lib${target}.so"
                DEPENDS install
            )
        endif()
    endif()

    if (symbols_generated)
        install(FILES "${sym_file}" DESTINATION "${SYM_DIR}")
    endif()

    # Set target folders for IDE organization
    if (TARGET StripDebugInfo)
        set_property(TARGET StripDebugInfo PROPERTY FOLDER "SymUtils")
    endif()
endfunction()
