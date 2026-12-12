# Discord и Telegram в Gazan

Вызовы работают в `on start` через нативную команду `gazan run`. Каждый успешный вызов возвращает строку с JSON от платформы. Вызов можно написать отдельной строкой, если JSON не нужен. Методы ожидают ответ перед выполнением следующей инструкции. Ошибки выводят имя модуля, номер строки и HTTP-статус, если платформа его вернула.

| Вызов | Результат |
| --- | --- |
| `discordGetMe()` | Данные Discord-бота |
| `discordSend(channelId, text)` | Отправленное сообщение. Упоминания в тексте не создают уведомлений |
| `discordMessages(channelId)` | До 25 последних сообщений в канале |
| `telegramGetMe()` | Данные Telegram-бота |
| `telegramSend(chatId, text)` | Отправленное сообщение |
| `telegramUpdates(offset)` | До 25 входящих обновлений за один опрос |

Все аргументы имеют тип `string`. Для Discord укажите числовой ID канала. В Telegram подойдут числовой ID чата или `@username` канала при наличии у бота прав. Для просмотра истории Discord боту нужны права на просмотр канала и чтение истории.

## Discord

Создайте бота в [Discord Developer Portal](https://discord.com/developers/applications), добавьте его на свой сервер и выдайте право писать в тестовый канал. Перед запуском задайте токен в том же терминале. Храните реальные токены вне исходного кода и Git.

```powershell
$env:GAZAN_DISCORD_BOT_TOKEN = '<токен Discord-бота>'
gazan compile examples/English/Discord.gaz
gazan run examples/English/Discord.gazc
gazan run examples/English/Discord.gazc '123456789012345678' 'Hello from Gazan!'
```

Запуск без аргументов выводит профиль бота, с ID канала выводит историю, с ID и текстом отправляет сообщение. [Документация Discord HTTP API](https://docs.discord.com/developers/reference#http-api).

## Telegram

Создайте бота через [@BotFather](https://t.me/BotFather). Для личного чата сначала откройте бота и отправьте ему сообщение, затем узнайте `chat.id` из входящих обновлений.

```powershell
$env:GAZAN_TELEGRAM_BOT_TOKEN = '<токен Telegram-бота>'
gazan compile examples/English/Telegram.gaz
gazan run examples/English/Telegram.gazc
gazan run examples/English/Telegram.gazc '0'
gazan run examples/English/Telegram.gazc '-1001234567890' 'Hello from Gazan!'
```

Для первого опроса передайте `"0"`. Для следующего укажите строку с последним обработанным `update_id + 1`. При настроенном Telegram webhook метод `getUpdates` недоступен. [Документация Telegram Bot API](https://core.telegram.org/bots/api#getupdates).

В Bash используйте `export GAZAN_DISCORD_BOT_TOKEN='…'` или `export GAZAN_TELEGRAM_BOT_TOKEN='…'`. Если платформа вернула HTTP `429`, дождитесь окончания её лимита перед новым вызовом. Gazan не повторяет запрос автоматически.
