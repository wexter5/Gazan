set(work "${CMAKE_CURRENT_BINARY_DIR}/web-test")
file(MAKE_DIRECTORY "${work}")
file(COPY "${SOURCE_DIR}/examples/ВебСайт/ВебСайт.gaz" DESTINATION "${work}")
execute_process(COMMAND "${GAZAN}" compile "${work}/ВебСайт.gaz"
    ENCODING UTF-8 RESULT_VARIABLE status ERROR_VARIABLE errors)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "${errors}")
endif()
execute_process(COMMAND "${JAVA}" "${SOURCE_DIR}/tests/WebSmoke.java"
    "${JAVA}" "${LOADER}" "${work}/ВебСайт.gazc"
    ENCODING UTF-8 RESULT_VARIABLE status ERROR_VARIABLE errors TIMEOUT 25)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "Проверка HTTP не прошла (${status}): ${errors}")
endif()
