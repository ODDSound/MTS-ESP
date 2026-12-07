cmake_minimum_required(VERSION 3.10)

add_library(MtsEspClient STATIC
    MtsEspClient.cpp
    MtsEspClient.h
)
add_library(MTSESP::Client ALIAS MtsEspClient)

target_include_directories(MtsEspClient PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

# Lets this static library link cleanly into a consumer's SHARED/MODULE
# plugin binary.
set_target_properties(MtsEspClient PROPERTIES POSITION_INDEPENDENT_CODE ON)

# -ldl on Linux, empty/no-op on macOS and Windows.
target_link_libraries(MtsEspClient PRIVATE ${CMAKE_DL_LIBS})
