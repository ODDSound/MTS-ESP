# Build 32-bit x86 on a Linux host, with the i686 cross compiler if it's installed and otherwise
# via multilib on an x86_64 host. On a 32-bit x86 host this is a native build with the host compiler.
# Debian/Ubuntu: sudo apt-get install g++-i686-linux-gnu (recent releases) or g++-multilib
# On Debian/Ubuntu multilib conflicts with the arm64 and armhf cross compilers, so use the i686 cross
# compiler if you need to build all four on one machine. On a non-x86 host such as arm64 the cross
# compiler is the only option.

set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR i686)

find_program(MTS_ESP_I686_CXX i686-linux-gnu-g++)
if (MTS_ESP_I686_CXX)
    set(CMAKE_C_COMPILER i686-linux-gnu-gcc)
    set(CMAKE_CXX_COMPILER i686-linux-gnu-g++)
elseif (CMAKE_HOST_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64|i[3-6]86)$")
    set(CMAKE_C_COMPILER gcc)
    set(CMAKE_CXX_COMPILER g++)
else()
    message(FATAL_ERROR "linux-x86 needs the i686 cross compiler on this ${CMAKE_HOST_SYSTEM_PROCESSOR} host, which wasn't found. On Debian/Ubuntu install g++-i686-linux-gnu.")
endif()

set(CMAKE_C_FLAGS_INIT "-m32")
set(CMAKE_CXX_FLAGS_INIT "-m32")
set(CMAKE_EXE_LINKER_FLAGS_INIT "-m32")
set(CMAKE_SHARED_LINKER_FLAGS_INIT "-m32")
