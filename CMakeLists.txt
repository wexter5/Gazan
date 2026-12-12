cmake_minimum_required(VERSION 3.20)
project(Gazan VERSION 0.8.0 LANGUAGES CXX)

include(FetchContent)
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()
FetchContent_Declare(httplib
    URL https://codeload.github.com/yhirose/cpp-httplib/tar.gz/refs/tags/v0.70.0
    URL_HASH SHA256=8692d235059c79e96967688f172e9db0ae3a3aebceeeadbe8606f28418775a48
    SOURCE_SUBDIR cmake/header-only)
FetchContent_MakeAvailable(httplib)
find_package(Threads REQUIRED)

add_executable(gazan cli/main.cpp lexer/lexer.cpp parser/parser.cpp compiler/compiler.cpp
    optimizer/fold.cpp bytecode/format.cpp vm/native.cpp vm/bots.cpp vm/web.cpp)
target_compile_features(gazan PRIVATE cxx_std_20)
set_target_properties(gazan PROPERTIES CXX_EXTENSIONS OFF)
target_include_directories(gazan PRIVATE ${PROJECT_SOURCE_DIR})
target_include_directories(gazan SYSTEM PRIVATE ${httplib_SOURCE_DIR})
target_link_libraries(gazan PRIVATE Threads::Threads)
if(WIN32)
    target_compile_definitions(gazan PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(gazan PRIVATE winhttp ws2_32)
    if(MINGW)
        target_link_options(gazan PRIVATE -municode)
    endif()
else()
    find_package(CURL REQUIRED)
    target_link_libraries(gazan PRIVATE CURL::libcurl)
endif()
if(MSVC)
    set_property(TARGET gazan PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    target_compile_options(gazan PRIVATE /utf-8 /W4)
else()
    target_compile_options(gazan PRIVATE -Wall -Wextra -Wpedantic)
endif()

include(CTest)
if(BUILD_TESTING)
    add_test(NAME compiler COMMAND ${CMAKE_COMMAND}
        -DGAZAN=$<TARGET_FILE:gazan> -DSOURCE_DIR=${PROJECT_SOURCE_DIR}
        -P ${PROJECT_SOURCE_DIR}/tests/compiler.cmake)
    add_test(NAME console COMMAND ${CMAKE_COMMAND}
        -DGAZAN=$<TARGET_FILE:gazan> -DSOURCE_DIR=${PROJECT_SOURCE_DIR}
        -P ${PROJECT_SOURCE_DIR}/tests/console.cmake)
    find_program(GAZAN_NODE node)
    if(GAZAN_NODE)
        add_test(NAME web COMMAND "${GAZAN_NODE}" ${PROJECT_SOURCE_DIR}/tests/web.cjs
            $<TARGET_FILE:gazan> ${PROJECT_SOURCE_DIR}/examples/ВебСайт/ВебСайт.gaz)
        set_tests_properties(web PROPERTIES TIMEOUT 20)
    endif()
endif()

set(GAZAN_LOADER_JAR "" CACHE FILEPATH "Optional legacy GazanLoader.jar for compatibility testing")
if(BUILD_TESTING AND GAZAN_LOADER_JAR)
    find_package(Java 21 REQUIRED COMPONENTS Runtime)
    add_test(NAME legacy_vm COMMAND ${CMAKE_COMMAND}
        -DGAZAN=$<TARGET_FILE:gazan> -DSOURCE_DIR=${PROJECT_SOURCE_DIR}
        -DJAVA=${Java_JAVA_EXECUTABLE} -DLOADER=${GAZAN_LOADER_JAR}
        -P ${PROJECT_SOURCE_DIR}/tests/vm.cmake)
    add_test(NAME legacy_web COMMAND ${CMAKE_COMMAND}
        -DGAZAN=$<TARGET_FILE:gazan> -DSOURCE_DIR=${PROJECT_SOURCE_DIR}
        -DJAVA=${Java_JAVA_EXECUTABLE} -DLOADER=${GAZAN_LOADER_JAR}
        -P ${PROJECT_SOURCE_DIR}/tests/web.cmake)
endif()
