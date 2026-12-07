# Build 64-bit x86 on a Linux host. On an x86_64 host this is a native build. On any other host it uses
# the x86_64 cross compiler if it's installed, and otherwise on a 32-bit x86 host builds with -m64 via
# multilib.
# Debian/Ubuntu, non-x86 host such as arm64: sudo apt-get install g++-x86-64-linux-gnu
# Debian/Ubuntu, 32-bit x86 host: sudo apt-get install gcc-multilib g++-multilib
# If that would remove the arm cross compilers, install g++-<version>-multilib (g++-5-multilib on
# Ubuntu 16.04) and create the /usr/include/asm symlink gcc-multilib would have, see BUILD.md.

if (CMAKE_HOST_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64)$")
    # -m64 is the default here anyway, but a 32-bit OS running on a 64-bit kernel (which reports
    # x86_64) still needs it to get a 64-bit library.
    set(CMAKE_C_FLAGS_INIT "-m64")
    set(CMAKE_CXX_FLAGS_INIT "-m64")
    set(CMAKE_EXE_LINKER_FLAGS_INIT "-m64")
    set(CMAKE_SHARED_LINKER_FLAGS_INIT "-m64")
else()
    # Marks this as a cross build, so cmake --install refuses to replace this machine's library with
    # one it can't load.
    set(CMAKE_SYSTEM_NAME Linux)
    set(CMAKE_SYSTEM_PROCESSOR x86_64)

    find_program(MTS_ESP_X86_64_CXX x86_64-linux-gnu-g++)
    if (MTS_ESP_X86_64_CXX)
        set(CMAKE_C_COMPILER x86_64-linux-gnu-gcc)
        set(CMAKE_CXX_COMPILER x86_64-linux-gnu-g++)
    elseif (CMAKE_HOST_SYSTEM_PROCESSOR MATCHES "^i[3-6]86$")
        set(CMAKE_C_FLAGS_INIT "-m64")
        set(CMAKE_CXX_FLAGS_INIT "-m64")
        set(CMAKE_EXE_LINKER_FLAGS_INIT "-m64")
        set(CMAKE_SHARED_LINKER_FLAGS_INIT "-m64")
    else()
        message(FATAL_ERROR "linux-x64 needs the x86_64 cross compiler on this ${CMAKE_HOST_SYSTEM_PROCESSOR} host, which wasn't found. On Debian/Ubuntu install g++-x86-64-linux-gnu.")
    endif()
endif()
