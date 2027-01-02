cmake_minimum_required(VERSION 3.16)
project(dragon VERSION 0.4.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(DRAGON_ENABLE_SANITIZERS "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(DRAGON_ENABLE_TSAN "Enable ThreadSanitizer" OFF)
option(DRAGON_ENABLE_COVERAGE "Enable code coverage instrumentation" OFF)
option(DRAGON_BUILD_TESTS "Build Dragon unit and integration tests" ON)

add_library(dragon_core STATIC
    src/diagnostic.cpp
    src/lexer.cpp
    src/ast.cpp
    src/parser.cpp
    src/semantic.cpp
    src/value.cpp
    src/environment.cpp
    src/builtins.cpp
    src/module_loader.cpp
    src/stdlib_data.cpp
    src/stdlib_modules.cpp
    src/stdlib_system.cpp
    src/stdlib_concurrency.cpp
    src/stdlib_metadata.cpp
    src/lsp_analysis.cpp
    src/interpreter.cpp
    src/gc.cpp
    src/bytecode.cpp
    src/compiler.cpp
    src/optimizer.cpp
    src/vm.cpp
    src/pkg_manager.cpp
    src/devtools.cpp
    src/lsp.cpp
)

target_include_directories(dragon_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)

find_package(CURL QUIET)
if(CURL_FOUND)
    target_link_libraries(dragon_core PUBLIC CURL::libcurl)
    target_compile_definitions(dragon_core PUBLIC DRAGON_HAS_CURL=1)
elseif(WIN32)
    target_link_libraries(dragon_core PUBLIC winhttp ws2_32)
    target_compile_definitions(dragon_core PUBLIC DRAGON_HAS_WINHTTP=1)
endif()
if(WIN32 AND CURL_FOUND)
    target_link_libraries(dragon_core PUBLIC ws2_32)
endif()

if(MSVC)
    target_compile_options(dragon_core PRIVATE /W4)
else()
    target_compile_options(dragon_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(DRAGON_ENABLE_SANITIZERS AND NOT MSVC)
    target_compile_options(dragon_core PUBLIC -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(dragon_core PUBLIC -fsanitize=address,undefined)
elseif(DRAGON_ENABLE_TSAN AND NOT MSVC)
    target_compile_options(dragon_core PUBLIC -fsanitize=thread -fno-omit-frame-pointer)
    target_link_options(dragon_core PUBLIC -fsanitize=thread)
endif()

if(DRAGON_ENABLE_COVERAGE AND NOT MSVC)
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        target_compile_options(dragon_core PUBLIC -fprofile-instr-generate -fcoverage-mapping)
        target_link_options(dragon_core PUBLIC -fprofile-instr-generate -fcoverage-mapping)
    else()
        target_compile_options(dragon_core PUBLIC --coverage)
        target_link_options(dragon_core PUBLIC --coverage)
    endif()
endif()

add_executable(dragon src/main.cpp)
target_link_libraries(dragon PRIVATE dragon_core)

if(MSVC)
    target_compile_options(dragon PRIVATE /W4)
else()
    target_compile_options(dragon PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(DRAGON_BUILD_TESTS)
    enable_testing()

    add_executable(dragon_unit_tests tests/unit_tests.cpp)
    target_link_libraries(dragon_unit_tests PRIVATE dragon_core)
    if(MSVC)
        target_compile_options(dragon_unit_tests PRIVATE /W4)
    else()
        target_compile_options(dragon_unit_tests PRIVATE -Wall -Wextra -Wpedantic)
    endif()

    add_executable(dragon_fuzz_smoke tests/fuzz_smoke.cpp)
    target_link_libraries(dragon_fuzz_smoke PRIVATE dragon_core)
    if(MSVC)
        target_compile_options(dragon_fuzz_smoke PRIVATE /W4)
    else()
        target_compile_options(dragon_fuzz_smoke PRIVATE -Wall -Wextra -Wpedantic)
    endif()

    add_test(NAME unit_tests COMMAND dragon_unit_tests)
    add_test(NAME fuzz_smoke COMMAND dragon_fuzz_smoke)

    find_program(BASH_EXECUTABLE bash)
    if(BASH_EXECUTABLE)
        add_test(
            NAME cli_integration_tests
            COMMAND ${BASH_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_tests.sh $<TARGET_FILE:dragon>
            WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        )
    endif()
endif()

include(GNUInstallDirs)
install(TARGETS dragon RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
