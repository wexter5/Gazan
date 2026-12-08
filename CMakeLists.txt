cmake_minimum_required(VERSION 3.20)
project(Gazan VERSION 0.4.0 LANGUAGES CXX)

add_executable(gazan cli/main.cpp lexer/lexer.cpp parser/parser.cpp compiler/compiler.cpp optimizer/fold.cpp bytecode/format.cpp)
target_compile_features(gazan PRIVATE cxx_std_20)
set_target_properties(gazan PROPERTIES CXX_EXTENSIONS OFF)
target_include_directories(gazan PRIVATE ${PROJECT_SOURCE_DIR})
if(MSVC)
    target_compile_options(gazan PRIVATE /utf-8 /W4)
else()
    target_compile_options(gazan PRIVATE -Wall -Wextra -Wpedantic)
endif()

include(CTest)
if(BUILD_TESTING)
    add_test(NAME compiler COMMAND ${CMAKE_COMMAND}
        -DGAZAN=$<TARGET_FILE:gazan> -DSOURCE_DIR=${PROJECT_SOURCE_DIR}
        -P ${PROJECT_SOURCE_DIR}/tests/compiler.cmake)
endif()

set(GAZAN_LOADER_JAR "" CACHE FILEPATH "Файл GazanLoader.jar для сквозного теста GVM")
if(BUILD_TESTING AND GAZAN_LOADER_JAR)
    find_package(Java 21 REQUIRED COMPONENTS Runtime)
    add_test(NAME vm COMMAND ${CMAKE_COMMAND}
        -DGAZAN=$<TARGET_FILE:gazan> -DSOURCE_DIR=${PROJECT_SOURCE_DIR}
        -DJAVA=${Java_JAVA_EXECUTABLE} -DLOADER=${GAZAN_LOADER_JAR}
        -P ${PROJECT_SOURCE_DIR}/tests/vm.cmake)
    add_test(NAME web COMMAND ${CMAKE_COMMAND}
        -DGAZAN=$<TARGET_FILE:gazan> -DSOURCE_DIR=${PROJECT_SOURCE_DIR}
        -DJAVA=${Java_JAVA_EXECUTABLE} -DLOADER=${GAZAN_LOADER_JAR}
        -P ${PROJECT_SOURCE_DIR}/tests/web.cmake)
    add_test(NAME console COMMAND ${CMAKE_COMMAND}
        -DGAZAN=$<TARGET_FILE:gazan> -DSOURCE_DIR=${PROJECT_SOURCE_DIR}
        -DJAVA=${Java_JAVA_EXECUTABLE} -DLOADER=${GAZAN_LOADER_JAR}
        -P ${PROJECT_SOURCE_DIR}/tests/console.cmake)
endif()
