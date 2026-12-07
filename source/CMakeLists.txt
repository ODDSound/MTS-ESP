cmake_minimum_required(VERSION 3.10)

add_library(MtsEspSource STATIC
    MtsEspSource.cpp
    MtsEspSource.h
)
add_library(MTSESP::Source ALIAS MtsEspSource)

target_include_directories(MtsEspSource PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

# Lets this static library link cleanly into a consumer's SHARED/MODULE
# plugin binary.
set_target_properties(MtsEspSource PROPERTIES POSITION_INDEPENDENT_CODE ON)

# -ldl on Linux, empty/no-op on macOS and Windows.
target_link_libraries(MtsEspSource PRIVATE ${CMAKE_DL_LIBS})
