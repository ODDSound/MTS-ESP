# Cross-compile for 64-bit ARM (aarch64) Linux.
# Debian/Ubuntu: sudo apt-get install gcc-aarch64-linux-gnu g++-aarch64-linux-gnu
# Other distros package this cross toolchain under different names --
# adjust CMAKE_C_COMPILER/CMAKE_CXX_COMPILER below to match.

set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)

set(CMAKE_C_COMPILER aarch64-linux-gnu-gcc)
set(CMAKE_CXX_COMPILER aarch64-linux-gnu-g++)

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
