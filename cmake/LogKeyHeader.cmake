# Build integration for the RSA log key pair.
#
# AddLogKeyHeader(<target> [KEY_DIR <dir>])
#   Ensures the log key pair exists, embeds the public key into
#   <binary-dir>/generated/key.pem.h, and makes <target> depend on that header.
#   The generated directory is added to <target>'s private include path.
#
# KEY_DIR defaults to <source-dir>/keys. Both keys are build artifacts: the
# public key is compiled into the writer and the private key is the only way to
# decrypt its logs, so a missing file on either side is repaired at build time
# with `logcrypt keygen --ensure`. `uv` must be on PATH.
include_guard()

function(AddLogKeyHeader target)
    if (NOT TARGET "${target}")
        message(FATAL_ERROR "AddLogKeyHeader: target '${target}' does not exist")
    endif()

    cmake_parse_arguments(ARG "" "KEY_DIR" "" ${ARGN})
    if (ARG_KEY_DIR)
        set(key_dir "${ARG_KEY_DIR}")
    else()
        set(key_dir "${CMAKE_SOURCE_DIR}/keys")
    endif()
    get_filename_component(key_dir "${key_dir}" ABSOLUTE)

    find_program(UV_EXECUTABLE uv)
    if (NOT UV_EXECUTABLE)
        message(FATAL_ERROR "uv is required to embed the log public key; install it from https://docs.astral.sh/uv/")
    endif()

    set(logdecrypt_dir "${CMAKE_SOURCE_DIR}/tools/LogDecrypt")
    set(public_key "${key_dir}/log_public.pem")
    set(private_key "${key_dir}/log_private.pem")
    set(header_dir "${CMAKE_CURRENT_BINARY_DIR}/generated")
    set(header "${header_dir}/key.pem.h")

    # `--ensure` keeps a complete pair untouched, derives the public key when only
    # the private key survives, and regenerates both when the private key is gone.
    add_custom_command(
        OUTPUT "${private_key}" "${public_key}"
        COMMAND "${UV_EXECUTABLE}" run --project "${logdecrypt_dir}" logcrypt keygen
                --ensure --out-dir "${key_dir}"
        COMMENT "Ensuring RSA log key pair in ${key_dir}"
        VERBATIM
    )

    add_custom_command(
        OUTPUT "${header}"
        COMMAND "${UV_EXECUTABLE}" run --project "${logdecrypt_dir}" logcrypt embed
                --public-key "${public_key}" --output "${header}"
        DEPENDS "${public_key}" "${logdecrypt_dir}/src/logcrypt/embed.py"
        COMMENT "Embedding RSA log public key into key.pem.h"
        VERBATIM
    )

    add_custom_target(LogKeyPair DEPENDS "${private_key}" "${public_key}")
    add_custom_target(LogKeyHeader DEPENDS "${header}")
    add_dependencies(LogKeyHeader LogKeyPair)
    add_dependencies("${target}" LogKeyHeader)
    target_include_directories("${target}" PRIVATE "${header_dir}")
endfunction()
