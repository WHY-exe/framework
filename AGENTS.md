# Repository instructions

## Build and verification

- This is a C++17 CMake project; dependencies are vendored under `vendor/` and are built as part of the project.
- Configure with the repository preset that matches the target: `cmake --preset win64-rel` (or `win64-deb`, `win32-rel`, `win32-deb`; Linux presets are available only on Linux).
- Build the application with `cmake --build --preset win64-rel --config RelWithDebInfo`; the executable target is `Demos` and is emitted under `out/build/<preset>/bin/`.
- `uv` must be on `PATH`: the build runs the `logcrypt` tool through `cmake/LogKeyHeader.cmake` (`AddLogKeyHeader`) to generate `out/build/<preset>/src/generated/key.pem.h` from `${LOG_KEY_DIR}/log_public.pem` (default `out/keys-${PROJECT_VERSION}/`). If either key file is missing, the build runs `logcrypt keygen --ensure` first: a complete pair is left untouched, a lone private key regenerates the public key, and a missing private key regenerates both (logs from the old public key then stay undecryptable). Use `-DLOG_KEY_DIR=<dir>` to point at a different key directory.
- `src/CMakeLists.txt` uses `file(GLOB_RECURSE ...)`; after adding, removing, or renaming source files, rerun the configure preset before building.
- There is currently no enabled test target or CI workflow. Use a focused executable run or tool-level smoke test after the build; do not assume `ctest` covers the project.
- C++ formatting is configured by `.clang-format` (LLVM-based, tabs, no column limit). Run `clang-format -i` only on files being changed; `.clang-tidy` contains the repository’s opt-in checks.

## Code layout

- `src/Main.cpp` is the demo executable entrypoint; `src/Log/` owns logging configuration and file sinks, `src/Encrypt/` owns the OpenSSL wrappers (`Aes.*`, `RSA.*`), and `src/Misc/` contains shared utilities.
- `vendor/` contains the bundled third-party dependencies and their CMake integration. Prefer existing vendored targets over adding a package-manager dependency.
- `tools/LogDecrypt/` is a `uv` project (`pyproject.toml`, `src/logcrypt/`) for encrypted `FileSinkEx`/`RotationFileSinkEx` logs. `run.bat` and `run.sh` forward arguments to `logcrypt`; commands are `logcrypt keygen`, `logcrypt decrypt`, and `logcrypt embed` (used by `cmake/LogKeyHeader.cmake` to produce `key.pem.h`).
- The generated RSA keys live in `LOG_KEY_DIR` (default under `out/`, which is ignored); repository-root `/keys/` is also ignored. Keep both out of version control.

## Error handling

- Our own helpers do not throw from constructors. Construction and validation go through factories that return `Result<T>` (`Misc/Error.h`): `encrypt::RSA::Make`, `encrypt::AES::Make`, and `spdlog::EncryptionConfig::Make`. Operations that can fail (`RSA::Encrypt`/`Decrypt`, `AES::Encrypt`/`Decrypt`, `EncryptionConfig::MakeRecord`) also return `Result<...>`.
- Build errors with `MAKE_EC`/`MAKE_EC_V` and an existing category (`sslerr`, generic `boost::system::errc`) plus a readable detail string.
- Callers check the result and propagate `error()->Message()`. The only exception boundary is the spdlog sink API, whose constructors cannot return `Result`; `FileSinkEx`/`RotationFileSinkEx` translate factory errors into `spdlog_ex`, so `Log::Init` can still throw and callers that need to recover must catch `spdlog_ex`.
- Types used inside `Result<T>` must be movable; `EVPCtx`/`AES` are move-only so the `EVP_CIPHER_CTX` owner is never duplicated.

## Encrypted log format

- `Log::Config::encryptPublicKey` is an RSA public key, either PEM text or a path to a PEM file. There is no raw-AES-key mode; a per-file AES-256 key and IV are generated with `RAND_bytes` when the sink is constructed. The demo includes the generated `key.pem.h` (namespace `log_key`) so the public key is compiled in.
- The AES key is wrapped with RSA-OAEP (SHA-256) and stored in the log header together with the IV; file names carry no crypto material and are `base.<created-time>[.<index>].ext`, where created-time is local `YYYYMMDD-HHMMSS-mmm` (a `-N` suffix is added if that name already exists). Rotated siblings share the same header and IV.
- A run timestamp in the name gives every process its own file, so encrypted sinks do not force truncation or rotate-on-open. Each run's files form their own family; every file keeps its own header, so older runs still decrypt with the same private key.
- Header bytes: `"LGC1"`, version `u8`, key algorithm `u8`, cipher `u8`, reserved `u8`, IV `[16]`, wrapped-key length `u16`, wrapped key. Sinks write the header once per file, including each rotated file.
- Bodies are framed records: `ciphertext_length u32` followed by AES-256-CBC/PKCS#7 ciphertext. Every record re-uses the header IV, so records are independently decryptable and appending stays valid.
- `tools/LogDecrypt/src/logcrypt/format.py` mirrors this layout; change it together with `EncryptConfig.cpp`/`FileSinkEx.cpp`/`RotationFileSinkEx.cpp`.

## Runtime-specific gotchas

- The demo uses paths relative to its working directory (`./logs/default.log` and `./dmp`); run it from the directory where those artifacts should be created, not blindly from the repository root. The RSA public key is embedded at build time, so no key file is needed at runtime.
- The build creates `log_public.pem` / `log_private.pem` in `LOG_KEY_DIR` (default `out/keys-${PROJECT_VERSION}/`) on first use and repairs a missing file on later builds. To choose the keys explicitly, configure with `-DLOG_KEY_DIR=<dir>` before building, then decrypt with `tools\LogDecrypt\run.bat decrypt --private-key <dir>\log_private.pem <log-file>`.
- With RSA-3072 the header is 410 bytes (26 + 384). A rotating sink whose `maxSize` is below that rotates on every record; keep `maxSize` comfortably above the header plus one record.
- Rotated log files must be decrypted in numeric suffix order (highest index is oldest); `logcrypt decrypt` discovers and orders the siblings of the run you point it at (any file from that run works) and keeps other runs' families separate.
- Encrypted logs written by older revisions (raw key, unframed ciphertext) are not readable by the current writer or tool; do not claim compatibility without a successful round-trip.

## Change hygiene

- Build outputs under `out/`, `compile_commands.json`, `.cache/`, `.omo/`, Python bytecode, the decryptor virtual environment, and repository-root `keys/` are ignored by `.gitignore`; keep generated logs and scratch fixtures out of tracked paths.
- Preserve unrelated working-tree changes. Before editing a file, inspect its current diff and avoid resetting or overwriting changes you did not make.
