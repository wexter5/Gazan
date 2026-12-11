set(work "${CMAKE_CURRENT_BINARY_DIR}/console-test")
get_filename_component(java_dir "${JAVA}" DIRECTORY)
if(WIN32)
    set(ENV{PATH} "${java_dir};$ENV{PATH}")
else()
    set(ENV{PATH} "${java_dir}:$ENV{PATH}")
endif()
file(MAKE_DIRECTORY "${work}/installed")
file(COPY "${GAZAN}" DESTINATION "${work}/installed")
configure_file("${LOADER}" "${work}/installed/GazanLoader.jar" COPYONLY)
get_filename_component(executable "${GAZAN}" NAME)
set(installed "${work}/installed/${executable}")
file(COPY "${SOURCE_DIR}/examples/Терминал/Терминал.gaz" DESTINATION "${work}")
file(WRITE "${work}/stdin.txt" "Мира\n")

execute_process(COMMAND "${installed}" compile "${work}/Терминал.gaz"
    ENCODING UTF-8 RESULT_VARIABLE status ERROR_VARIABLE errors)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "${errors}")
endif()
execute_process(COMMAND "${CMAKE_COMMAND}" -E env --unset=GAZAN_VM_JAR
    "${installed}" run "${work}/Терминал.gazc" "режим с пробелом" "два"
    INPUT_FILE "${work}/stdin.txt" WORKING_DIRECTORY "${work}"
    ENCODING UTF-8 RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE errors)
if(NOT status EQUAL 0 OR NOT output MATCHES "Количество аргументов:[\r\n]+2"
    OR NOT output MATCHES "Первый аргумент: режим с пробелом"
    OR NOT output MATCHES "Привет, Мира!")
    message(FATAL_ERROR "Неожиданный вывод терминала. Код ${status}\n${output}\n${errors}")
endif()

file(COPY "${SOURCE_DIR}/examples/English/Hello.gaz" DESTINATION "${work}")
execute_process(COMMAND "${installed}" compile "${work}/Hello.gaz" RESULT_VARIABLE status ERROR_VARIABLE errors)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "${errors}")
endif()
execute_process(COMMAND "${CMAKE_COMMAND}" -E env --unset=GAZAN_VM_JAR "${installed}" run "${work}/Hello.gazc"
    INPUT_FILE "${work}/stdin.txt" ENCODING UTF-8 RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE errors)
if(NOT status EQUAL 0 OR NOT output MATCHES "Hello, Мира!")
    message(FATAL_ERROR "English console example failed: ${output}\n${errors}")
endif()
file(WRITE "${work}/empty.txt" "\n")
execute_process(COMMAND "${CMAKE_COMMAND}" -E env --unset=GAZAN_VM_JAR "${installed}" run "${work}/Hello.gazc"
    INPUT_FILE "${work}/empty.txt" ENCODING UTF-8 RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE errors)
if(NOT status EQUAL 0 OR NOT output MATCHES "Hello, stranger!")
    message(FATAL_ERROR "English console condition failed: ${output}\n${errors}")
endif()

file(WRITE "${work}/Exit.gaz" [=[
класс Exit:
    при запуске:
        напечатать аргумент 1
        напечатать истина
        завершить с кодом 7
    конец
конец класса
]=])
execute_process(COMMAND "${installed}" compile "${work}/Exit.gaz"
    ENCODING UTF-8 RESULT_VARIABLE status ERROR_VARIABLE errors)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "${errors}")
endif()
execute_process(COMMAND "${CMAKE_COMMAND}" -E env --unset=GAZAN_VM_JAR
    "${installed}" run "${work}/Exit.gazc" [=[строка с "кавычками"\]=]
    ENCODING UTF-8 RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE errors)
if(NOT status EQUAL 7)
    message(FATAL_ERROR "Ожидался код 7: ${status}\n${output}\n${errors}")
endif()
string(REPLACE "\r\n" "\n" output "${output}")
if(NOT output STREQUAL "строка с \"кавычками\"\\\nистина\n")
    message(FATAL_ERROR "Не сохранился аргумент с кавычками: ${output}")
endif()
