cmake_minimum_required(VERSION 3.16)
project(breeze VERSION 0.4.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

# --- core: assembler, VM, CLI commands (portable) ----------------------------
add_library(breeze_core STATIC
    src/assembler.cpp
    src/vm.cpp
    src/util.cpp
    src/cli.cpp
    src/codegen.cpp
    src/repl.cpp
    src/lexer.cpp
    src/parser.cpp
    src/interp.cpp
    src/cli_lang.cpp
    src/codegen_x64.cpp
    src/pe_image.cpp
)
target_include_directories(breeze_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)

# --- toolchain executable ----------------------------------------------------
set(BREEZE_EXE_SOURCES src/main.cpp)

# Flame JIT emits x86-64 machine code through VirtualAlloc/WriteFile.
# Only the Windows backend exists today; other platforms get a clear stub.
if(WIN32)
    list(APPEND BREEZE_EXE_SOURCES src/flame.cpp)
else()
    list(APPEND BREEZE_EXE_SOURCES src/flame_stub.cpp)
endif()

add_executable(breeze ${BREEZE_EXE_SOURCES})
target_link_libraries(breeze PRIVATE breeze_core)

if(MSVC)
    target_compile_options(breeze_core PRIVATE /W4)
    target_compile_options(breeze PRIVATE /W4)
else()
    target_compile_options(breeze_core PRIVATE -Wall -Wextra)
    target_compile_options(breeze PRIVATE -Wall -Wextra)
endif()

# --- tests -------------------------------------------------------------------
enable_testing()
find_program(PWSH_EXE NAMES pwsh powershell)
if(WIN32 AND PWSH_EXE)
    add_test(NAME golden
             COMMAND ${PWSH_EXE} -ExecutionPolicy Bypass
                     -File ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_flame.ps1)
endif()

install(TARGETS breeze RUNTIME DESTINATION bin)
install(DIRECTORY examples/ DESTINATION share/breeze/examples)
