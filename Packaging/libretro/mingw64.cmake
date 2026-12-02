# Cross-compile the NelfePlay core with the MinGW-w64 POSIX toolchain.
# On Debian/Ubuntu: g++-mingw-w64-x86-64-posix, libz-mingw-w64-dev.
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)

set(NELFEPLAY_MINGW_PREFIX "/usr" CACHE PATH "MinGW installation prefix")
set(_bin "${NELFEPLAY_MINGW_PREFIX}/bin/x86_64-w64-mingw32")
set(CMAKE_C_COMPILER "${_bin}-gcc-posix")
set(CMAKE_CXX_COMPILER "${_bin}-g++-posix")
set(CMAKE_RC_COMPILER "${_bin}-windres")
set(CMAKE_AR "${_bin}-ar")
set(CMAKE_RANLIB "${_bin}-ranlib")
set(CMAKE_STRIP "${_bin}-strip")

set(CMAKE_FIND_ROOT_PATH "${NELFEPLAY_MINGW_PREFIX}/x86_64-w64-mingw32")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

# Do not depend on SDL2.dll, libstdc++-6.dll, libgcc_s_seh-1.dll or
# libwinpthread-1.dll from the build machine.
set(CMAKE_EXE_LINKER_FLAGS_INIT "-static")
set(CMAKE_SHARED_LINKER_FLAGS_INIT "-static -static-libgcc -static-libstdc++")
