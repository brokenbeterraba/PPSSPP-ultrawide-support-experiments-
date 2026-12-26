# PPSSPP offline AOT source builder

This is a host-side developer tool. It is not part of the PPSSPP runtime and is excluded from normal application builds.

## Build the tool explicitly

Request the CMake target:

```sh
cmake --build <build-directory> --target PPSSPPAOTBuilder
```

## Generate a native C++ module source file

```sh
PPSSPPAOTBuilder <input.elf|prx|pbp> <game-id> <target-arch> <ppsspp-git-version> <output.cpp>
```

Supported target labels:
- `arm64-v8a` / `arm64`
- `armeabi-v7a` / `arm32`
- `x86`
- `x86_64`
- `riscv64`
- `loongarch64`

The PPSSPP Git version must match the PPSSPP build that will load the module. The tool prefixes it with the current editable AOT project identity.

The current reader supports raw ELF/PRX and PBP EBOOT input. PRX decryption uses PPSSPP's existing keys; some files need per-game or console keys. Translation currently requires fixed-address ELF32 MIPS ET_EXEC code and usable `STT_FUNC` symbols. Stripped executables and relocatable PRX are rejected conservatively.

The output is **C++ source only**. It must be compiled separately with the same PPSSPP source revision and the toolchain for the selected target (Android NDK for Android, or an appropriate desktop toolchain). The tool does not yet produce a `.so`/`.dll`, package manifest, checksums, signatures, or installable artifact.

No builds or tests are run automatically by this tool's documentation workflow.
