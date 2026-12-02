#!/usr/bin/env bash
# Build a native Linux core or cross-compile a Windows x64 core.
set -euo pipefail

platform="${1:-linux}"
source_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
build_dir="${2:-${source_dir}/build-nelfeplay-${platform}}"
cmake_bin="${CMAKE:-cmake}"

args=(
  -S "${source_dir}" -B "${build_dir}" -G Ninja
  -DCMAKE_POLICY_VERSION_MINIMUM=3.5
  -DCMAKE_BUILD_TYPE=Release
  -DDEVILUTIONX_LIBRETRO=ON
  -DBUILD_TESTING=OFF
  -DCPACK=OFF
  -DPIE=ON
  -DDISABLE_LTO=ON
  -DNONET=OFF
  -DDISABLE_TCP=ON
  -DDISABLE_ZERO_TIER=ON
  -DPACKET_ENCRYPTION=OFF
  -DDEVILUTIONX_DISABLE_EXCEPTIONS=OFF
  -DDEVILUTIONX_STATIC_CXX_STDLIB=ON
  -DDEVILUTIONX_SYSTEM_SDL2=OFF
  -DDEVILUTIONX_STATIC_SDL2=ON
  -DDEVILUTIONX_SYSTEM_SDL_IMAGE=OFF
  -DDEVILUTIONX_SYSTEM_SDL_AUDIOLIB=OFF
  -DDEVILUTIONX_SYSTEM_BZIP2=OFF
  -DDEVILUTIONX_SYSTEM_LIBFMT=OFF
  -DDEVILUTIONX_SYSTEM_LIBPNG=OFF
  -DDEVILUTIONX_SYSTEM_LUA=OFF
  -DDEVILUTIONX_SYSTEM_SIMPLEINI=OFF
  -DZLIB_USE_STATIC_LIBS=ON
  -DDEVILUTIONX_RESAMPLER_SPEEX=OFF
  -DDEVILUTIONX_DEFAULT_RESAMPLER=SDL
  -DSDL_DUMMYAUDIO=ON
  -DSDL_DUMMYVIDEO=ON
  -DSDL_HIDAPI=ON
  -DSDL_HIDAPI_JOYSTICK=OFF
  -DSDL_VIRTUAL_JOYSTICK=ON
  -DSDL_OPENGL=OFF
  -DSDL_OPENGLES=OFF
  -DSDL_VULKAN=OFF
  -DSDL_OFFSCREEN=OFF
)

case "${platform}" in
  linux)
    args+=(
      -DSDL_X11=OFF -DSDL_WAYLAND=OFF -DSDL_KMSDRM=OFF
      -DSDL_ALSA=OFF -DSDL_PULSEAUDIO=OFF -DSDL_JACK=OFF
      -DSDL_PIPEWIRE=OFF -DSDL_RPATH=OFF
    )
    ;;
  windows)
    mingw_prefix="${NELFEPLAY_MINGW_PREFIX:-/usr}"
    args+=(
      "-DCMAKE_TOOLCHAIN_FILE=${source_dir}/Packaging/libretro/mingw64.cmake"
      "-DNELFEPLAY_MINGW_PREFIX=${mingw_prefix}"
      "-DZLIB_LIBRARY=${mingw_prefix}/x86_64-w64-mingw32/lib/libz.a"
      -DSDL_DIRECTX=OFF -DSDL_XINPUT=ON -DSDL_WASAPI=OFF
      -DSDL_RENDER_D3D=OFF
    )
    ;;
  *)
    echo "Usage: $0 [linux|windows] [build-directory] [additional CMake options...]" >&2
    exit 2
    ;;
esac

if command -v smpq >/dev/null 2>&1; then
  args+=(-DBUILD_ASSETS_MPQ=ON)
else
  args+=(-DBUILD_ASSETS_MPQ=OFF)
fi

if [[ $# -ge 2 ]]; then shift 2; else shift "$#"; fi
"${cmake_bin}" "${args[@]}" "$@"
"${cmake_bin}" --build "${build_dir}" --target devilutionx_nelfeplay_libretro --parallel "${JOBS:-4}"
