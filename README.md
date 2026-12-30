# Meowdows_sm8650AB_Vulkan

Experimental Vulkan ICD and Win32 presentation on the Meowdows D3D11 driver.

**[Redmi K80 · zorn](https://github.com/MeowArch-open/Meowdows_sm8650AB_Vulkan/tree/zorn)** · [All branches](https://github.com/MeowArch-open/Meowdows_sm8650AB_Vulkan/branches)

Use `git switch zorn` after cloning to get the complete device checkout. The branch includes its shared sources.

## Shared code

This application-local ICD implements a subset of Vulkan 1.0 over D3D11. The shared code contains the loader entry points, handles, queues, memory, SPIR-V translation, descriptors, swapchain and test client. Device selection is explicit. A new board must supply its verified DXGI adapter pair in `backend/adapter.h` or define both `MEOW_DXGI_VENDOR` and `MEOW_DXGI_DEVICE` for the backend.

Run `bash runtime/tests/run.sh` on Linux with g++, Vulkan headers and loader, glslangValidator, spirv-val and Python 3. This runs the real ICD loader path against a mock backend and checks injected failures. It cannot establish hardware rendering or Vulkan conformance.

The ARM64 build requires CMake, Ninja, curl, tar, LLVM tools and the shader tools above. Run `bash arm64.sh --deps` after selecting a device. The dependency script verifies archives for LLVM-MinGW, Vulkan-Headers, Vulkan-Loader and SPIRV-Cross. Repeat builds can use `bash arm64.sh`. All dependencies stay outside Git in `build/` unless you set `ZORN_VK_ROOT`.

This repository distributes source only. The build does not sign, install or flash anything. Hardware testing and signing require a separate deployment environment.
