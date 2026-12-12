# Gazan 0.8 syntax

Save UTF-8 source in a `.gaz` file named after its class. Use braces for blocks and semicolons or newlines after statements. `//` starts a comment.

```gazan
class Hello {
    on start {
        let name = readLine();
        if (name == "") {
            print("Hello, stranger!");
        } else {
            print("Hello, " + name + "!");
        }
    }
}
```

```sh
gazan compile Hello.gaz
gazan run Hello.gazc
```

| Syntax | Meaning |
| --- | --- |
| `let name = "Alex";` | Infer the type. Explicit declarations use `string`, `int` or `bool` |
| `i = i + 1;` | Assign a new value of the same type to a local variable |
| `true`, `false`, `==`, `!=`, `+` | Boolean values, equality, inequality, integer addition or string concatenation |
| `<`, `<=`, `>`, `>=` | Integer comparisons |
| `if (condition) { … } else { … }` | Conditional execution |
| `while (i < 10) { … }` | Loop while the condition holds |
| `repeat (3) { … }` | Execute a block a fixed number of times |
| `on start { … }` | Console entry point. Use `argCount()`, `arg(1)`, `readLine()`, `print(value)` and `exit(code)` |
| `discordSend(channelId, text)` and `telegramSend(chatId, text)` | Send messages from `on start`. See the [bot API guide](bots.md) |
| `route "GET /" { reply 200 html "<h1>Hello</h1>"; }` | HTTP handler. Use `requestBody` for inbound content, and `text`, `html` or `json` in a reply |
| `on enable { … }`, `on disable { … }` | Initialization and shutdown handlers for a web application |

## Loops

`while` checks the condition before every iteration. `repeat` evaluates its integer count once and skips the body if the count is zero or negative. Variables declared inside a loop are scoped to that block. The console runtime stops a handler that exceeds 100,000 instructions.

```gazan
class Loops {
    on start {
        let i = 0;
        while (i < 2) {
            print(i);
            i = i + 1;
        }
        repeat (2) {
            print("Again");
        }
    }
}
```

## Complete examples

- [Console app](../examples/English/Hello.gaz)
- [Nested loops](../examples/English/Loops.gaz)
- [HTTP site](../examples/English/Site.gaz)
- [Discord bot requests](../examples/English/Discord.gaz) and [Telegram bot requests](../examples/English/Telegram.gaz)

See [the compatibility archive](../WIKI.md#архив-gazan-06) for older Minecraft examples.
