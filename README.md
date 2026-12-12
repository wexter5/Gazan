# Gazan

Gazan 0.8 — самостоятельный язык с английским синтаксисом. Компилятор переводит файлы `.gaz` в байт-код `.gazc`, а нативная среда в том же исполняемом файле запускает консольные программы и локальные HTTP-приложения без JVM.

- [Синтаксис и примеры](docs/english.md)
- [Discord Bot API и Telegram Bot API](docs/bots.md)
- [Документация расширения VS Code](vscode-extension/README.md)
- [Вики проекта](WIKI.md)

## Первая программа

Сохраните файл `Hello.gaz`.

```gazan
class Hello {
    on start {
        let i = 0;
        while (i < 3) {
            print("Hello from Gazan!");
            i = i + 1;
        }
    }
}
```

```sh
gazan compile Hello.gaz
gazan run Hello.gazc
```

`gazan build [путь]` компилирует файл или исходники непосредственно в каталоге. `gazan check [путь]` проверяет их без записи байт-кода. `gazan inspect <файл.gazc>` показывает инструкции, а `gazan version` выводит версии компилятора и формата.

## Локальный HTTP-сервер

```sh
gazan compile examples/English/Site.gaz
gazan serve examples/English/Site.gazc 8080
```

Откройте [127.0.0.1:8080](http://127.0.0.1:8080). Сервер слушает на loopback. Порт `0` выбирает свободный порт и выводит его в терминал. [Пример HTTP API и локального Ollama](examples/ВебСайт/README.md).

## Сборка

Нужны CMake 3.20+ и компилятор C++20. Для Linux установите пакет разработки libcurl, например `libcurl4-openssl-dev` в Debian или Ubuntu. Windows использует системную WinHTTP. При конфигурации CMake скачивает закреплённую версию cpp-httplib. Для запуска HTTP-теста нужен Node.js 18+.

```sh
cmake -S . -B build/native
cmake --build build/native --config Release
ctest --test-dir build/native -C Release --output-on-failure
```

В сборке Visual Studio бинарник находится в `build/native/Release/gazan.exe`. При использовании одноконфигурационного генератора путь обычно `build/native/gazan`. Добавьте соответствующий каталог в `PATH`.

## Совместимость

Нативный CLI читает GAZC 1–8 и поддерживает прежний русский синтаксис. [Спецификация байт-кода](docs/bytecode.md). Исторические модули для Minecraft и их отдельный загрузчик описаны в [разделе совместимости вики](WIKI.md#архив-gazan-06).
