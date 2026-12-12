set(ENV{PATH} "")
set(ENV{GAZAN_VM_JAR} "missing.jar")
set(work "${CMAKE_CURRENT_BINARY_DIR}/console-test")
file(MAKE_DIRECTORY "${work}")
file(COPY "${SOURCE_DIR}/examples/Терминал/Терминал.gaz" DESTINATION "${work}")
file(WRITE "${work}/stdin.txt" "Мира\n")

execute_process(COMMAND "${GAZAN}" compile "${work}/Терминал.gaz"
    ENCODING UTF-8 RESULT_VARIABLE status ERROR_VARIABLE errors)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "${errors}")
endif()
execute_process(COMMAND "${GAZAN}" run "${work}/Терминал.gazc" "режим с пробелом" "два"
    INPUT_FILE "${work}/stdin.txt" WORKING_DIRECTORY "${work}"
    ENCODING UTF-8 RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE errors)
if(NOT status EQUAL 0 OR NOT output MATCHES "Количество аргументов:[\r\n]+2"
    OR NOT output MATCHES "Первый аргумент: режим с пробелом"
    OR NOT output MATCHES "Привет, Мира!")
    message(FATAL_ERROR "Неожиданный вывод терминала. Код ${status}\n${output}\n${errors}")
endif()

file(COPY "${SOURCE_DIR}/examples/English/Hello.gaz" DESTINATION "${work}")
execute_process(COMMAND "${GAZAN}" compile "${work}/Hello.gaz" RESULT_VARIABLE status ERROR_VARIABLE errors)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "${errors}")
endif()
execute_process(COMMAND "${GAZAN}" run "${work}/Hello.gazc"
    INPUT_FILE "${work}/stdin.txt" ENCODING UTF-8 RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE errors)
if(NOT status EQUAL 0 OR NOT output MATCHES "Hello, Мира!")
    message(FATAL_ERROR "English console example failed: ${output}\n${errors}")
endif()
file(WRITE "${work}/empty.txt" "\n")
execute_process(COMMAND "${GAZAN}" run "${work}/Hello.gazc"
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
execute_process(COMMAND "${GAZAN}" compile "${work}/Exit.gaz"
    ENCODING UTF-8 RESULT_VARIABLE status ERROR_VARIABLE errors)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "${errors}")
endif()
execute_process(COMMAND "${GAZAN}" run "${work}/Exit.gazc" [=[строка с "кавычками"\]=]
    ENCODING UTF-8 RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE errors)
if(NOT status EQUAL 7)
    message(FATAL_ERROR "Ожидался код 7: ${status}\n${output}\n${errors}")
endif()
string(REPLACE "\r\n" "\n" output "${output}")
if(NOT output STREQUAL "строка с \"кавычками\"\\\nистина\n")
    message(FATAL_ERROR "Не сохранился аргумент с кавычками: ${output}")
endif()

file(COPY "${SOURCE_DIR}/examples/English/Loops.gaz" "${SOURCE_DIR}/examples/English/Discord.gaz"
    "${SOURCE_DIR}/examples/English/Telegram.gaz" DESTINATION "${work}")
foreach(example Loops Discord Telegram)
    execute_process(COMMAND "${GAZAN}" compile "${work}/${example}.gaz"
        RESULT_VARIABLE status ERROR_VARIABLE errors)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${example} failed to compile: ${errors}")
    endif()
endforeach()
execute_process(COMMAND "${GAZAN}" inspect "${work}/Loops.gazc"
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE errors)
if(NOT status EQUAL 0 OR NOT output MATCHES "GAZC 8" OR NOT output MATCHES "LOOP_BACK")
    message(FATAL_ERROR "Could not inspect loops: ${output}\n${errors}")
endif()
execute_process(COMMAND "${GAZAN}" run "${work}/Loops.gazc"
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE errors OUTPUT_STRIP_TRAILING_WHITESPACE)
if(NOT status EQUAL 0 OR NOT output STREQUAL "12")
    message(FATAL_ERROR "Nested loops failed: ${output}\n${errors}")
endif()
file(WRITE "${work}/Infinite.gaz" "class Infinite { on start { while (true) { } } }")
execute_process(COMMAND "${GAZAN}" compile "${work}/Infinite.gaz"
    RESULT_VARIABLE status ERROR_VARIABLE errors)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "Infinite loop example failed to compile: ${errors}")
endif()
execute_process(COMMAND "${GAZAN}" run "${work}/Infinite.gazc"
    RESULT_VARIABLE status ERROR_VARIABLE errors TIMEOUT 5)
if(NOT status EQUAL 1 OR NOT errors MATCHES "Instruction limit exceeded")
    message(FATAL_ERROR "Infinite loop did not stop at the instruction limit: ${status} ${errors}")
endif()
foreach(platform Discord Telegram)
    string(TOUPPER "${platform}" variable)
    set(token "GAZAN_${variable}_BOT_TOKEN")
    unset(ENV{${token}})
    execute_process(COMMAND "${GAZAN}" run "${work}/${platform}.gazc"
        RESULT_VARIABLE status ERROR_VARIABLE errors)
    if(NOT status EQUAL 1 OR NOT errors MATCHES "${token}")
        message(FATAL_ERROR "Expected a missing token error: ${errors}")
    endif()
endforeach()
set(ENV{GAZAN_DISCORD_BOT_TOKEN} "fake")
execute_process(COMMAND "${GAZAN}" run "${work}/Discord.gazc" "123/invalid" "message"
    RESULT_VARIABLE status ERROR_VARIABLE errors)
if(NOT status EQUAL 1 OR NOT errors MATCHES "Discord channel ID")
    message(FATAL_ERROR "Expected invalid channel rejection: ${errors}")
endif()
set(ENV{GAZAN_TELEGRAM_BOT_TOKEN} "123:fake")
execute_process(COMMAND "${GAZAN}" run "${work}/Telegram.gazc" "--invalid"
    RESULT_VARIABLE status ERROR_VARIABLE errors)
if(NOT status EQUAL 1 OR NOT errors MATCHES "Telegram update offset")
    message(FATAL_ERROR "Expected invalid offset rejection: ${errors}")
endif()

file(WRITE "${work}/BotStatement.gaz" [=[
class BotStatement {
    on start {
        if (false) {
            telegramSend("1234567890", "hello");
        }
        print("done");
    }
}
]=])
execute_process(COMMAND "${GAZAN}" compile "${work}/BotStatement.gaz"
    RESULT_VARIABLE status ERROR_VARIABLE errors)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "Standalone bot call failed to compile: ${errors}")
endif()
execute_process(COMMAND "${GAZAN}" run "${work}/BotStatement.gazc"
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE errors OUTPUT_STRIP_TRAILING_WHITESPACE)
if(NOT status EQUAL 0 OR NOT output STREQUAL "done")
    message(FATAL_ERROR "False branch executed a bot call: ${output}\n${errors}")
endif()
file(WRITE "${work}/InvalidAssignment.gaz" "class InvalidAssignment { on start { let i = 0; i = \"bad\"; } }")
execute_process(COMMAND "${GAZAN}" check "${work}/InvalidAssignment.gaz"
    RESULT_VARIABLE status ERROR_VARIABLE errors)
if(NOT status EQUAL 1 OR NOT errors MATCHES "GZ1004")
    message(FATAL_ERROR "Expected a type error on assignment: ${errors}")
endif()
