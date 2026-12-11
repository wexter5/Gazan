# Gazan 0.7 syntax

Save UTF-8 source in a `.gaz` file named after its class. Use braces for blocks and semicolons or newlines after statements. `//` starts a comment. Strings can contain Unicode.

```gazan
public class Hello {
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

## Syntax reference

| Syntax | Meaning |
| --- | --- |
| `let name = "Alex";` | Infer the type. Explicit declarations use `string`, `int` or `bool` |
| `true`, `false`, `==`, `!=`, `+` | Boolean values, equality, inequality, integer addition or string concatenation |
| `if (condition) { … } else { … }` | A conditional in a console or server handler |
| `on start { … }` | Console entry point. Use `argCount()`, `arg(1)`, `readLine()`, `print(value)` and `exit(code)` |
| `class Lobby extends Plugin { … }` | Minecraft server plugin |
| `version "1.0.0";` | Embed module metadata in the compiled file |
| `on enable { … }`, `on disable { … }` | Lifecycle handlers |
| `on event PlayerJoin as joined { … }` | Event handler. Other shorthand events include `PlayerQuit`, `BlockBreak` and `BlockPlace` |
| `command "greet" permission "example.greet" { … }` | Command handler. `sender` is the caller and `args[0]` is the first argument |
| `import class Helpers;`, `import library Messages;` | Include a sibling `.gaz` or `.gazlib` file |
| `method greet(name) { return "Hello, " + name + "!"; }` | Object method. Use `this` for the current instance |
| `newObject("Messages").invoke("greet", "Alex")` | Create an instance and call a method |
| `openDatabase("notes.sqlite")` | Open or create a SQLite database. Use `db.execute(sql, value)` and `db.first(sql, value)` |
| `route "GET /" { reply 200 html "<h1>Hello</h1>"; }` | HTTP handler. Use `requestBody` for inbound content, and `text`, `html` or `json` in a reply |

`server`, `plugin`, and `state` provide the Bukkit server, GazanLoader instance and module state. Use `javaClass("package.Class")`, `newJava(type, ...)`, `javaProxy(interface, callback)` and `javaCast(type, value)` for Java interop. Object members use dot notation. Arrays, lists and maps use brackets. Server helpers include `publishResource(name, value)`, `findResource(name)`, `schedule(method, ticks)` and `isPlayer(sender)`.

## Complete examples

- [Console app](../examples/English/Hello.gaz)
- [HTTP site](../examples/English/Site.gaz)
- [Lobby plugin](../examples/English/Lobby.gaz) and its [library](../examples/English/Messages.gazlib)
- [Plugin with SQLite](../examples/English/Notes.gaz)

For Minecraft, install GazanLoader 0.7.0 and copy the compiled `.gazc` into `plugins/GazanLoader/plugins/`. Build a plugin and its imports with `gazan compile Lobby.gaz`, or build all examples with `gazan build examples/English`. Existing Russian-syntax files and GAZC 1–6 remain supported.
