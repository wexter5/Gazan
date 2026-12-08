set(work "${CMAKE_CURRENT_BINARY_DIR}/vm-test")
file(MAKE_DIRECTORY "${work}")
file(COPY "${SOURCE_DIR}/examples/Приветствие/Приветствие.gaz" DESTINATION "${work}")
execute_process(COMMAND "${GAZAN}" compile "${work}/Приветствие.gaz"
    ENCODING UTF-8 RESULT_VARIABLE status ERROR_VARIABLE errors)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "${errors}")
endif()
execute_process(COMMAND "${JAVA}" -jar "${LOADER}" "${work}/Приветствие.gazc" привет
    ENCODING UTF-8 RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE errors)
if(NOT status EQUAL 0 OR NOT output MATCHES "Плагин успешно запущен!.+Привет из Gazan!.+Плагин выключен!")
    message(FATAL_ERROR "Неожиданный вывод GVM: ${output}\n${errors}")
endif()
file(COPY "${SOURCE_DIR}/examples/Путешествие/Путешествие.gaz" DESTINATION "${work}")
execute_process(COMMAND "${GAZAN}" compile "${work}/Путешествие.gaz"
    ENCODING UTF-8 RESULT_VARIABLE status ERROR_VARIABLE errors)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "${errors}")
endif()
execute_process(COMMAND "${JAVA}" -jar "${LOADER}" "${work}/Путешествие.gazc" rtphelp
    ENCODING UTF-8 RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE errors)
if(NOT status EQUAL 0 OR NOT output MATCHES "/spawn — вернуться к точке появления")
    message(FATAL_ERROR "Неожиданный вывод GVM для GAZC 2: ${output}\n${errors}")
endif()
execute_process(COMMAND "${JAVA}" -jar "${LOADER}" "${work}/Путешествие.gazc" rtp
    ENCODING UTF-8 RESULT_VARIABLE status ERROR_VARIABLE errors)
if(status EQUAL 0 OR NOT errors MATCHES "Телепортация доступна только на сервере")
    message(FATAL_ERROR "Ожидалось сообщение о телепортации вне сервера: ${errors}")
endif()

file(WRITE "${work}/invalid.gazc" "GAZC")
execute_process(COMMAND "${JAVA}" -jar "${LOADER}" "${work}/invalid.gazc"
    ENCODING UTF-8 RESULT_VARIABLE status ERROR_VARIABLE errors)
if(status EQUAL 0 OR NOT errors MATCHES "GZ2001")
    message(FATAL_ERROR "Ожидался отказ GVM загрузить повреждённый GAZC: ${errors}")
endif()
