package dev.gazan.vm;

import java.io.BufferedReader;
import java.io.IOException;
import java.io.InputStreamReader;
import java.io.PrintWriter;
import java.nio.charset.StandardCharsets;
import java.nio.file.Path;
import java.util.Arrays;

public final class Console {
    private Console() {}

    public static void main(String[] args) {
        var output = new PrintWriter(System.out, true, StandardCharsets.UTF_8);
        var errors = new PrintWriter(System.err, true, StandardCharsets.UTF_8);
        try {
            if (args.length > 0 && args[0].equals("--serve")) {
                if (args.length < 2 || args.length > 3)
                    throw new IllegalArgumentException("Использование: java -jar GazanLoader.jar --serve <файл.gazc> [порт]");
                int port = args.length == 3 ? Integer.parseInt(args[2]) : 8080;
                WebServer.start(Gvm.load(Path.of(args[1])), port, output::println, errors::println);
                return;
            }
            if (args.length == 0)
                throw new IllegalArgumentException("Использование: java -jar GazanLoader.jar <файл.gazc> [аргументы...]");
            int status = run(Gvm.load(Path.of(args[0])), Arrays.copyOfRange(args, 1, args.length), output);
            if (status != 0) System.exit(status);
        } catch (Exception error) {
            errors.println("Ошибка: " + error.getMessage());
            System.exit(1);
        }
    }

    private static int run(Gvm vm, String[] arguments, PrintWriter output) {
        if (vm.handlers().stream().anyMatch(h -> h.kind() == Gvm.Kind.REQUEST))
            throw new IllegalArgumentException("Для HTTP-маршрутов используйте gazan serve.");
        var main = vm.handlers().stream().filter(h -> h.kind() == Gvm.Kind.MAIN).findFirst().orElse(null);
        var terminal = main == null ? null : new Terminal(arguments, output);
        var entry = main == null ? legacyCommand(vm, arguments) : main;
        var host = new Gvm.Host(output::println, output::println, null, null, terminal);
        for (var handler : vm.handlers())
            if (handler.kind() == Gvm.Kind.ENABLE) vm.execute(handler, host);
        try {
            if (entry != null) vm.execute(entry, host);
        } finally {
            for (var handler : vm.handlers())
                if (handler.kind() == Gvm.Kind.DISABLE) vm.execute(handler, host);
        }
        return terminal == null ? 0 : terminal.status;
    }

    private static Gvm.Handler legacyCommand(Gvm vm, String[] arguments) {
        if (arguments.length == 0) return null;
        if (arguments.length != 1)
            throw new IllegalArgumentException("Эта сборка принимает только имя команды.");
        var command = vm.handlers().stream()
            .filter(h -> h.kind() == Gvm.Kind.COMMAND && h.name().equals(arguments[0]))
            .findFirst().orElseThrow(() -> new IllegalArgumentException("Неизвестная команда: " + arguments[0]));
        if (!command.permission().isEmpty())
            throw new IllegalArgumentException("Для этой команды требуется разрешение сервера.");
        return command;
    }

    private static final class Terminal implements Gvm.Terminal {
        private final BufferedReader reader = new BufferedReader(new InputStreamReader(System.in, StandardCharsets.UTF_8));
        private final String[] arguments;
        private final PrintWriter output;
        private int status;

        Terminal(String[] arguments, PrintWriter output) {
            this.arguments = arguments;
            this.output = output;
        }

        @Override public int count() { return arguments.length; }

        @Override public String argument(int index) {
            return index <= arguments.length ? arguments[index - 1] : "";
        }

        @Override public String readLine() {
            try {
                var line = new StringBuilder();
                for (int ch; (ch = reader.read()) != -1 && ch != '\n';) {
                    if (line.length() == 8193) throw new IllegalStateException("Строка ввода превышает 8192 символа UTF-16.");
                    line.append((char) ch);
                }
                if (!line.isEmpty() && line.charAt(line.length() - 1) == '\r')
                    line.setLength(line.length() - 1);
                if (line.length() > 8192) throw new IllegalStateException("Строка ввода превышает 8192 символа UTF-16.");
                return line.toString();
            } catch (IOException error) {
                throw new IllegalStateException("Не удалось прочитать строку ввода.", error);
            }
        }

        @Override public void print(String value) { output.println(value); }

        @Override public void exitCode(int code) {
            if (code < 0 || code > 255) throw new IllegalStateException("Код завершения должен быть от 0 до 255.");
            status = code;
        }
    }
}
