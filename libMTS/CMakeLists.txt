cmake_minimum_required(VERSION 3.21)

project(MtsEspLib LANGUAGES CXX)

# The presets set this, so it's for a plain cmake -B, which would otherwise build with no optimization.
if (NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

add_library(MtsEspLib SHARED
    src/MtsEspLib.cpp
    src/MtsEspLib.h
)

set_target_properties(MtsEspLib PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)

target_include_directories(MtsEspLib PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)

target_compile_options(MtsEspLib PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/W4>
    $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall;-Wextra;-Wpedantic;-Wshadow;-Wconversion;-Wsign-conversion>
)

if (NOT MSVC)
    # MTS_ESP_EXPORT expands to __attribute__((visibility("default"))), which
    # only does anything if the compile-wide default is hidden, otherwise
    # every symbol is already exported and the attribute is a no-op.
    set_target_properties(MtsEspLib PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
    )
endif()

if (MSVC)
    target_compile_definitions(MtsEspLib PRIVATE _CRT_SECURE_NO_WARNINGS)
    # Link the C++ runtime statically. The installer doesn't ship the Visual C++ redistributable, so
    # without this the library fails to load on a machine that doesn't have it.
    set_target_properties(MtsEspLib PROPERTIES
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
    )
endif()

# Debug info, kept in a symbol file beside the library. See "Symbol files" in BUILD.md.
if (MSVC)
    target_compile_options(MtsEspLib PRIVATE /Zi)
    # /DEBUG writes the .pdb, but also turns off /OPT:REF and /OPT:ICF, so turn them back on to keep
    # the code the same as without it. /PDBALTPATH stores only the .pdb's name in the DLL rather than
    # its full path on the build machine. Debuggers still find it on their symbol path.
    target_link_options(MtsEspLib PRIVATE /DEBUG "/PDBALTPATH:$<TARGET_PDB_FILE_NAME:MtsEspLib>" "$<$<NOT:$<CONFIG:Debug>>:/OPT:REF;/OPT:ICF>")
else()
    # Frame pointers make stack traces reliable in crash handlers and profilers. macOS and arm64 Linux
    # keep them anyway.
    target_compile_options(MtsEspLib PRIVATE -g -fno-omit-frame-pointer)
endif()

if (APPLE)
    # Collect debug info into a .dSYM, then remove the dylib's references to the object files,
    # leaving its symbol table. This has to happen before signing, which build.sh does afterwards.
    find_program(MTS_ESP_DSYMUTIL dsymutil REQUIRED)
    add_custom_command(TARGET MtsEspLib POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E rm -rf "$<TARGET_FILE:MtsEspLib>.dSYM"
        COMMAND "${MTS_ESP_DSYMUTIL}" "$<TARGET_FILE:MtsEspLib>" -o "$<TARGET_FILE:MtsEspLib>.dSYM"
        COMMAND "${CMAKE_STRIP}" -S "$<TARGET_FILE:MtsEspLib>"
        VERBATIM
    )
elseif (NOT WIN32)
    # The build id is how debuggers match the library to its .debug file. Most compilers add one by
    # default, but not all cross toolchains do.
    target_link_options(MtsEspLib PRIVATE -Wl,--build-id)
    # CMAKE_OBJCOPY is the one matching the compiler, e.g. aarch64-linux-gnu-objcopy
    if (NOT CMAKE_OBJCOPY)
        message(FATAL_ERROR "objcopy wasn't found, which is needed to write libMTS.so.debug. It comes with binutils.")
    endif()
    add_custom_command(TARGET MtsEspLib POST_BUILD
        COMMAND "${CMAKE_OBJCOPY}" --only-keep-debug "$<TARGET_FILE:MtsEspLib>" "$<TARGET_FILE:MtsEspLib>.debug"
        COMMAND "${CMAKE_OBJCOPY}" --strip-debug "--add-gnu-debuglink=$<TARGET_FILE:MtsEspLib>.debug" "$<TARGET_FILE:MtsEspLib>"
        VERBATIM
    )
endif()

if (WIN32)
    # Native arm64 has its own name, as it shares a folder with the x64 build, see the README
    if (CMAKE_CXX_COMPILER_ARCHITECTURE_ID STREQUAL "ARM64")
        set(MTS_ESP_WINDOWS_NAME "LIBMTS_arm64")
    else()
        set(MTS_ESP_WINDOWS_NAME "LIBMTS")
    endif()
    set_target_properties(MtsEspLib PROPERTIES
        OUTPUT_NAME "${MTS_ESP_WINDOWS_NAME}"
        PREFIX ""
        SUFFIX ".dll"
    )
elseif (APPLE)
    set_target_properties(MtsEspLib PROPERTIES
        OUTPUT_NAME "MTS"
        PREFIX "lib"
        SUFFIX ".dylib"
    )
else()
    set_target_properties(MtsEspLib PROPERTIES
        OUTPUT_NAME "MTS"
        PREFIX "lib"
        SUFFIX ".so"
    )
    # shm_open/shm_unlink require -lrt and std::mutex requires -pthread on older glibc, see "Building
    # a release" in BUILD.md. On glibc >= 2.34 these all moved into libc, leaving harmless compat stubs.
    find_package(Threads REQUIRED)
    target_link_libraries(MtsEspLib PRIVATE rt Threads::Threads)
endif()

# Fixed runtime paths that client/ and source/ dlopen/LoadLibraryW
# against (see top-level README). Defining these rules doesn't do anything
# on its own. Run `cmake --install <builddir>` to install, which needs 
# elevated privileges (sudo / Run as Administrator) since all three
# destinations are protected system locations.
if (WIN32)
    # FOLDERID_ProgramFilesCommon resolves per the *calling* process's
    # bitness, so map our build architecture (not the host OS) to the
    # matching Program Files tree. ProgramW6432/ProgramFiles(x86) are
    # always available on 64-bit Windows regardless of caller bitness,
    # falling back to ProgramFiles for a genuinely 32-bit-only host.
    if (CMAKE_SIZEOF_VOID_P EQUAL 8)
        set(_mts_esp_program_files "$ENV{ProgramW6432}")
    else()
        set(_mts_esp_program_files "$ENV{ProgramFiles\(x86\)}")
    endif()
    if (NOT _mts_esp_program_files)
        set(_mts_esp_program_files "$ENV{ProgramFiles}")
    endif()
    install(TARGETS MtsEspLib RUNTIME DESTINATION "${_mts_esp_program_files}/Common Files/MTS-ESP")
    unset(_mts_esp_program_files)
elseif (APPLE)
    install(TARGETS MtsEspLib LIBRARY DESTINATION "/Library/Application Support/MTS-ESP")
else()
    # Installing a cross-compiled library would replace /usr/local/lib/libMTS.so with one this
    # machine can't load, which clients and sources can only report as the library not being
    # installed. So stop, unless it's going into a sysroot with DESTDIR or the override is on.
    # Compares CPU families since the toolchain files use their own processor names (arm rather than
    # armv7l), and the arm64 toolchain file is also valid on an arm64 host.
    option(MTS_ESP_ALLOW_FOREIGN_INSTALL "Allow installing a library built for another architecture" OFF)

    function(mts_esp_cpu_family processor result)
        if (processor MATCHES "^(x86_64|amd64)$")
            set(${result} x64 PARENT_SCOPE)
        elseif (processor MATCHES "^i[3-6]86$")
            set(${result} x86 PARENT_SCOPE)
        elseif (processor MATCHES "^(aarch64|arm64)$")
            set(${result} arm64 PARENT_SCOPE)
        elseif (processor MATCHES "^arm")
            set(${result} armhf PARENT_SCOPE)
        else()
            set(${result} "${processor}" PARENT_SCOPE)
        endif()
    endfunction()

    mts_esp_cpu_family("${CMAKE_SYSTEM_PROCESSOR}" _mts_esp_target_family)
    mts_esp_cpu_family("${CMAKE_HOST_SYSTEM_PROCESSOR}" _mts_esp_host_family)
    if (NOT _mts_esp_target_family STREQUAL _mts_esp_host_family AND NOT MTS_ESP_ALLOW_FOREIGN_INSTALL)
        install(CODE "
            if (\"\$ENV{DESTDIR}\" STREQUAL \"\")
                message(FATAL_ERROR \"This library was built for ${_mts_esp_target_family} but this machine is ${_mts_esp_host_family}, so installing it to /usr/local/lib could stop MTS-ESP working here. If that's what you want, reconfigure with -DMTS_ESP_ALLOW_FOREIGN_INSTALL=ON, or set DESTDIR to install into a sysroot.\")
            endif()
        ")
    endif()
    unset(_mts_esp_target_family)
    unset(_mts_esp_host_family)

    install(TARGETS MtsEspLib LIBRARY DESTINATION "/usr/local/lib")
endif()
