set(work "${CMAKE_CURRENT_BINARY_DIR}/compiler-test")
file(MAKE_DIRECTORY "${work}")
file(COPY "${SOURCE_DIR}/examples/Приветствие/Приветствие.gaz" DESTINATION "${work}")

execute_process(COMMAND "${GAZAN}" compile "${work}/Приветствие.gaz"
    RESULT_VARIABLE status ERROR_VARIABLE errors)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "${errors}")
endif()
execute_process(COMMAND "${GAZAN}" inspect "${work}/Приветствие.gazc"
    RESULT_VARIABLE status OUTPUT_VARIABLE listing)
if(NOT status EQUAL 0 OR NOT listing MATCHES "SEND")
    message(FATAL_ERROR "Не удалось проверить дизассемблер: ${listing}")
endif()

file(WRITE "${work}/Broken.gaz" "класс Broken:\nпри включении:\nцелое число = \"строка\"\nконец\nконец класса\n")
execute_process(COMMAND "${GAZAN}" check "${work}/Broken.gaz" RESULT_VARIABLE status ERROR_VARIABLE errors)
if(status EQUAL 0 OR NOT errors MATCHES "GZ1004")
    message(FATAL_ERROR "Ожидалась диагностика типов: ${errors}")
endif()

file(COPY "${SOURCE_DIR}/examples/Путешествие/Путешествие.gaz" DESTINATION "${work}")
execute_process(COMMAND "${GAZAN}" compile "${work}/Путешествие.gaz"
    RESULT_VARIABLE status ERROR_VARIABLE errors)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "${errors}")
endif()
execute_process(COMMAND "${GAZAN}" inspect "${work}/Путешествие.gazc"
    RESULT_VARIABLE status OUTPUT_VARIABLE listing)
if(NOT status EQUAL 0 OR NOT listing MATCHES "GAZC 2" OR NOT listing MATCHES "RANDOM_TELEPORT" OR NOT listing MATCHES "SPAWN")
    message(FATAL_ERROR "Ожидался модуль GAZC 2 с телепортациями: ${listing}")
endif()

file(WRITE "${work}/Radius.gaz" "класс Radius наследует Плагин:\nкоманда \"rtp\":\nотправитель телепортироваться случайно в радиусе \"строка\"\nконец команды\nконец класса\n")
execute_process(COMMAND "${GAZAN}" check "${work}/Radius.gaz"
    RESULT_VARIABLE status ERROR_VARIABLE errors)
if(status EQUAL 0 OR NOT errors MATCHES "GZ1004")
    message(FATAL_ERROR "Ожидался отказ компилировать строковый радиус: ${errors}")
endif()

file(WRITE "${work}/WebWithoutReply.gaz" "класс WebWithoutReply:\nпри запросе \"GET /\":\nвывести \"Нет ответа\"\nконец\nконец класса\n")
execute_process(COMMAND "${GAZAN}" check "${work}/WebWithoutReply.gaz"
    RESULT_VARIABLE status ERROR_VARIABLE errors)
if(status EQUAL 0 OR NOT errors MATCHES "GZ1003")
    message(FATAL_ERROR "Ожидался отказ компилировать маршрут без ответа: ${errors}")
endif()
file(WRITE "${work}/invalid.gazc" "GAZC")
execute_process(COMMAND "${GAZAN}" inspect "${work}/invalid.gazc" RESULT_VARIABLE status ERROR_VARIABLE errors)
if(status EQUAL 0 OR NOT errors MATCHES "GZ2001")
    message(FATAL_ERROR "Ожидался отказ загрузить повреждённый GAZC: ${errors}")
endif()

file(WRITE "${work}/Fold.gaz" "класс Fold:\nпри включении:\nпусть число = 40 плюс 2\nконец\nконец класса\n")
foreach(attempt RANGE 1 2)
    execute_process(COMMAND "${GAZAN}" compile "${work}/Fold.gaz"
        RESULT_VARIABLE status ERROR_VARIABLE errors)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${errors}")
    endif()
endforeach()
execute_process(COMMAND "${GAZAN}" inspect "${work}/Fold.gazc"
    RESULT_VARIABLE status OUTPUT_VARIABLE listing)
if(NOT status EQUAL 0 OR NOT listing MATCHES "INTEGER 42" OR listing MATCHES "ADD")
    message(FATAL_ERROR "Ожидалась свёртка констант: ${listing}")
endif()

file(COPY "${SOURCE_DIR}/examples/Управление/Управление.gaz" DESTINATION "${work}")
file(COPY "${SOURCE_DIR}/examples/Управление/Счётчик.gaz" DESTINATION "${work}")
execute_process(COMMAND "${GAZAN}" compile "${work}/Управление.gaz" RESULT_VARIABLE status ERROR_VARIABLE errors)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "${errors}")
endif()
execute_process(COMMAND "${GAZAN}" inspect "${work}/Управление.gazc" RESULT_VARIABLE status OUTPUT_VARIABLE listing)
if(NOT status EQUAL 0 OR NOT listing MATCHES "GAZC 6" OR NOT listing MATCHES "JAVA_CALL newObject 1"
    OR NOT listing MATCHES "JAVA_CALL setTime 1" OR NOT listing MATCHES "JUMP_FALSE")
    message(FATAL_ERROR "Ожидался серверный модуль GAZC 6: ${listing}")
endif()

file(WRITE "${work}/NoServer.gaz" "класс NoServer:\nпри запуске:\nвыполнить классЯва(\"java.lang.String\").valueOf(1)\nконец\nконец класса\n")
execute_process(COMMAND "${GAZAN}" check "${work}/NoServer.gaz" RESULT_VARIABLE status ERROR_VARIABLE errors)
if(status EQUAL 0 OR NOT errors MATCHES "GZ1003")
    message(FATAL_ERROR "Ожидался отказ компилировать вызов серверного API в консольном классе: ${errors}")
endif()

set(shop "${work}/shop")
file(MAKE_DIRECTORY "${shop}")
file(COPY "${SOURCE_DIR}/examples/Скупщик/Скупщик.gaz" "${SOURCE_DIR}/examples/Скупщик/Каталог.gazlib" DESTINATION "${shop}")
execute_process(COMMAND "${GAZAN}" build "${shop}" RESULT_VARIABLE status ERROR_VARIABLE errors)
if(NOT status EQUAL 0 OR NOT EXISTS "${shop}/Скупщик.gazc" OR EXISTS "${shop}/Каталог.gazc")
    message(FATAL_ERROR "Ожидался один плагин со встроенной библиотекой: ${errors}")
endif()
execute_process(COMMAND "${GAZAN}" inspect "${shop}/Скупщик.gazc" RESULT_VARIABLE status OUTPUT_VARIABLE listing)
if(NOT status EQUAL 0 OR NOT listing MATCHES "Каталог.создать" OR NOT listing MATCHES "JAVA_CALL createInventory 3")
    message(FATAL_ERROR "Методы каталога отсутствуют в модуле: ${listing}")
endif()

set(economy "${work}/economy")
file(MAKE_DIRECTORY "${economy}")
file(COPY "${SOURCE_DIR}/examples/Экономика/Экономика.gaz"
    "${SOURCE_DIR}/examples/Экономика/КомандыЭко.gaz" "${SOURCE_DIR}/examples/Экономика/Счета.gazlib"
    DESTINATION "${economy}")
execute_process(COMMAND "${GAZAN}" build "${economy}" RESULT_VARIABLE status ERROR_VARIABLE errors)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "Не собрался пример с SQLite: ${errors}")
endif()
execute_process(COMMAND "${GAZAN}" inspect "${economy}/Экономика.gazc" RESULT_VARIABLE status OUTPUT_VARIABLE listing)
if(NOT status EQUAL 0 OR NOT listing MATCHES "JAVA_CALL openDatabase 1" OR NOT listing MATCHES "JAVA_CALL first")
    message(FATAL_ERROR "В примере отсутствуют инструкции SQLite: ${listing}")
endif()
