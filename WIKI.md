# Gazan 0.8.0

Gazan — самостоятельный язык с английским синтаксисом. Компилятор превращает исходник `.gaz` в байт-код `.gazc`. Команды `gazan run` и `gazan serve` выполняют его без Java. [Скачать Gazan 0.8.0](https://github.com/wexter5/Gazan/releases/tag/v0.8.0)

## Установка и первый запуск

1. В Windows x64 распакуйте архив релиза и добавьте папку с `gazan.exe` в `PATH`. Откройте новый терминал.
2. В Linux соберите Gazan из исходников и добавьте каталог с бинарником в `PATH`. Для сборки нужны CMake, компилятор C++20 и пакет разработки libcurl. [Инструкция по сборке](https://github.com/wexter5/Gazan/blob/v0.8.0/README.md#сборка)
3. Выполните `gazan version`. Для этой вики нужен Gazan 0.8.0 с поддержкой GAZC 1–8.

Создайте файл `Hello.gaz` в UTF-8. Имя класса должно совпадать с именем файла с учётом регистра. Блоки заключаются в фигурные скобки. Инструкции разделяются переносом строки или `;`. Комментарий начинается с `//`.

```gazan
class Hello {
    on start {
        print("Hello, Gazan!");
    }
}
```

```sh
gazan compile Hello.gaz
gazan run Hello.gazc
```

Программа выведет `Hello, Gazan!`.

## Переменные, условия и ввод

| Запись | Что делает |
| --- | --- |
| `let name = "Alex";` | Объявляет переменную с выводом типа |
| `string name = "Alex";` | Объявляет строку явно |
| `int count = 3;` | Объявляет целое число |
| `bool ready = true;` | Объявляет логическое значение. Второе значение — `false` |
| `count = count + 1;` | Присваивает переменной новое значение того же типа |
| `"Hi " + name` | Склеивает строки. Для двух целых `+` выполняет сложение |
| `==`, `!=` | Проверяют равенство и неравенство |
| `<`, `<=`, `>`, `>=` | Сравнивают целые числа |
| `if (condition) { … } else { … }` | Выполняет одну из ветвей по условию |

Файл `Greet.gaz` читает первый аргумент. Если аргумента нет, программа запрашивает имя со стандартного ввода.

```gazan
class Greet {
    on start {
        let name = arg(1);
        if (argCount() == 0) {
            print("Enter your name:");
            name = readLine();
        }

        if (name == "") {
            print("Hello, stranger!");
        } else {
            print("Hello, " + name + "!");
        }
    }
}
```

```sh
gazan compile Greet.gaz
gazan run Greet.gazc "Alex Morgan"
```

`argCount()` возвращает число аргументов программы. `arg(1)` возвращает первый аргумент, а отсутствующий аргумент возвращает пустую строку. `print(value)` печатает значение с переносом строки. Последней инструкцией в `on start` можно задать код завершения через `exit(code)`, где `code` — целое от 0 до 255.

## Циклы

`while` проверяет условие перед каждой итерацией. `repeat` вычисляет целое число повторов один раз и пропускает блок, если оно равно нулю или меньше. Переменные, объявленные внутри блока, доступны в нём.

```gazan
class Count {
    on start {
        let i = 0;
        while (i < 3) {
            print(i);
            i = i + 1;
        }

        repeat (2) {
            print("Again");
        }
    }
}
```

После сборки `Count.gaz` и запуска `Count.gazc` программа напечатает `0`, `1`, `2` и две строки `Again`. Лимит консольного обработчика — 100 000 инструкций.

## Сайты и HTTP API

Файл `Site.gaz` отдаёт HTML на главной странице, JSON по адресу `/status` и текст запроса по адресу `/echo`.

```gazan
class Site {
    route "GET /" {
        reply 200 html "<h1>Hello from Gazan</h1>";
    }

    route "GET /status" {
        reply 200 json "{\"ok\":true}";
    }

    route "POST /echo" {
        reply 200 text requestBody;
    }
}
```

```sh
gazan compile Site.gaz
gazan serve Site.gazc 8080
```

Откройте [127.0.0.1:8080](http://127.0.0.1:8080). Из второго терминала можно отправить запрос.

```sh
curl -X POST --data "Hello" http://127.0.0.1:8080/echo
```

Маршрут состоит из метода `GET` или `POST` и точного пути. Внутри маршрута должен быть один ответ. `reply` принимает HTTP-статус, формат `text`, `html` или `json` и строку. `requestBody` содержит тело запроса в UTF-8 размером до 8192 байт. Сервер слушает на `127.0.0.1`. Порт по умолчанию — 8080, а с портом `0` система выберет свободный и Gazan выведет его в терминал. [Пример с локальным Ollama](https://github.com/wexter5/Gazan/blob/v0.8.0/examples/ВебСайт/README.md#запуск-с-ollama)

## Discord и Telegram

Функции работают внутри `on start` и возвращают JSON как строку. Токены передаются через переменные окружения.

| Вызов | Результат |
| --- | --- |
| `discordGetMe()` | Профиль бота |
| `discordSend(channelId, text)` | Отправленное в Discord сообщение |
| `discordMessages(channelId)` | До 25 последних сообщений в канале |
| `telegramGetMe()` | Профиль бота |
| `telegramSend(chatId, text)` | Отправленное в Telegram сообщение |
| `telegramUpdates(offset)` | До 25 входящих обновлений за запрос |

Все аргументы — строки. Пример `BotInfo.gaz` выводит профиль выбранного бота. Значение `telegram` в первом аргументе выбирает Telegram, без аргументов вызывается Discord.

```gazan
class BotInfo {
    on start {
        if (arg(1) == "telegram") {
            print(telegramGetMe());
        } else {
            print(discordGetMe());
        }
    }
}
```

```powershell
gazan compile BotInfo.gaz

$env:GAZAN_DISCORD_BOT_TOKEN = '<токен Discord-бота>'
gazan run BotInfo.gazc

$env:GAZAN_TELEGRAM_BOT_TOKEN = '<токен Telegram-бота>'
gazan run BotInfo.gazc telegram
```

В Bash задайте те же переменные командой `export`. Для отправки и чтения сообщений используйте [примеры Discord и Telegram и инструкции по настройке](https://github.com/wexter5/Gazan/blob/v0.8.0/docs/bots.md).

## Работа в VS Code

Установите [GazanSupport.gazan](https://marketplace.visualstudio.com/items?itemName=GazanSupport.gazan). Для ручной установки версии 0.8.0 скачайте [VSIX](https://github.com/wexter5/Gazan/releases/download/v0.8.0/Gazan-0.8.0.vsix) и выберите `Extensions: Install from VSIX…` в палитре команд.

1. Откройте папку проекта и сохраните файл с расширением `.gaz`.
2. Введите `console`, `while`, `repeat` или `route` и выберите шаблон из подсказок.
3. В палитре команд выберите **Gazan: Проверить текущий файл** или **Gazan: Скомпилировать текущий файл**. Диагностика появится в панели «Проблемы».

В VSIX встроен компилятор Windows x64. На Linux используйте отдельно собранный Gazan 0.8.0 из `PATH` или задайте полный путь в `gazan.compilerPath`. Для команды `gazan` в терминале VS Code нужен бинарник в `PATH`.

## Команды терминала

| Команда | Действие |
| --- | --- |
| `gazan version` | Показать версию компилятора и поддерживаемый байт-код |
| `gazan check Hello.gaz` | Проверить файл без записи `.gazc` |
| `gazan compile Hello.gaz` | Собрать файл |
| `gazan build examples` | Собрать исходники непосредственно в каталоге |
| `gazan run Hello.gazc` | Запустить консольную программу |
| `gazan serve Site.gazc 8080` | Запустить локальный HTTP-сервер |
| `gazan inspect Hello.gazc` | Показать инструкции и версию байт-кода |

При ошибке компиляции Gazan печатает файл, строку, столбец и код диагностики. Начните с первой ошибки. Для `GZ1002` проверьте синтаксис, включая скобки и разделители. Для `GZ1003` проверьте имена и контекст. Для `GZ1004` проверьте тип значения. Для `GZ2001` соберите исходник заново и проверьте версию Gazan.

## Архив Gazan 0.6

[Документация предыдущей версии](https://github.com/wexter5/Gazan/blob/v0.7.0/WIKI.md) и [история изменений GitHub Wiki](https://github.com/wexter5/Gazan/wiki/Home/_history).
