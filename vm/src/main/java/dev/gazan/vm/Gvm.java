package dev.gazan.vm;

import java.io.*;
import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.*;
import java.util.function.Consumer;

public final class Gvm {
    private static final int MAX_FILE = 1024 * 1024;

    public enum Kind { ENABLE, DISABLE, COMMAND, JOIN, REQUEST, MAIN }
    private enum Type { STRING, INTEGER, BOOLEAN, RECIPIENT }

    private record Instruction(int opcode, int argument, int line) {}

    public static final class Handler {
        private final Kind kind;
        private final String name;
        private final String permission;
        private final int localCount;
        private final List<Instruction> instructions;

        private Handler(Kind kind, String name, String permission, int localCount,
                        List<Instruction> instructions) {
            this.kind = kind;
            this.name = name;
            this.permission = permission;
            this.localCount = localCount;
            this.instructions = List.copyOf(instructions);
        }

        public Kind kind() { return kind; }
        public String name() { return name; }
        public String permission() { return permission; }
    }

    public interface Travel {
        void spawn();
        void random(int radius);
    }

    public interface Request {
        String body();
        void reply(int status, int media, String body);
        void ask(String model, String prompt);
    }

    public interface Terminal {
        int count();
        String argument(int index);
        String readLine();
        void print(String value);
        void exitCode(int code);
    }

    public record Host(Consumer<String> log, Consumer<String> recipient, Travel travel, Request request,
                       Terminal terminal) {
        public Host(Consumer<String> log, Consumer<String> recipient, Travel travel, Request request) {
            this(log, recipient, travel, request, null);
        }

        public Host(Consumer<String> log, Consumer<String> recipient, Travel travel) {
            this(log, recipient, travel, null);
        }

        public Host(Consumer<String> log, Consumer<String> recipient) {
            this(log, recipient, null, null);
        }
    }

    private final String name;
    private final List<String> constants;
    private final List<Handler> handlers;

    private Gvm(String name, List<String> constants, List<Handler> handlers) {
        this.name = name;
        this.constants = List.copyOf(constants);
        this.handlers = List.copyOf(handlers);
    }

    public String name() { return name; }
    public List<Handler> handlers() { return handlers; }

    public static Gvm load(Path path) throws IOException {
        try (InputStream file = Files.newInputStream(path)) {
            byte[] bytes = file.readNBytes(MAX_FILE + 1);
            if (bytes.length > MAX_FILE) throw invalid();
            return decode(bytes);
        }
    }

    private static Gvm decode(byte[] bytes) throws IOException {
        try (var in = new DataInputStream(new ByteArrayInputStream(bytes))) {
            if (in.readInt() != 0x47415A43) throw invalid();
            int version = in.readUnsignedShort();
            if (version < 1 || version > 4) throw invalid();
            String name = string(in);
            if (name.isEmpty()) throw invalid();
            string(in); // Пакет.
            table(in, 32); // Импорты.
            List<String> constants = table(in, 4096);
            int count = limited(in, 128);
            var handlers = new ArrayList<Handler>(count);
            var seen = new HashSet<String>();
            for (int i = 0; i < count; i++) {
                int tag = in.readUnsignedByte();
                if (tag > (version >= 4 ? 5 : version >= 3 ? 4 : 3)) throw invalid();
                Kind kind = Kind.values()[tag];
                String label = string(in);
                String permission = string(in);
                if (kind == Kind.COMMAND) {
                    if (!label.matches("[a-zа-яё0-9_-]{1,32}") ||
                        (!permission.isEmpty() && !permission.matches("[a-z0-9_.-]{1,128}")))
                        throw invalid();
                } else if (kind == Kind.REQUEST) {
                    if (!label.matches("(GET|POST) /[A-Za-z0-9/_.-]{0,239}") || !permission.isEmpty())
                        throw invalid();
                } else if (!label.isEmpty() || !permission.isEmpty()) {
                    throw invalid();
                }
                if (!seen.add(tag + ":" + label)) throw invalid();
                int locals = limited(in, 512);
                int length = limited(in, 4096);
                var code = new ArrayList<Instruction>(length);
                for (int j = 0; j < length; j++)
                    code.add(new Instruction(in.readUnsignedByte(), in.readInt(), in.readInt()));
                var handler = new Handler(kind, label, permission, locals, code);
                verify(handler, constants, version);
                handlers.add(handler);
            }
            if (in.read() != -1) throw invalid();
            return new Gvm(name, constants, handlers);
        } catch (EOFException error) {
            throw invalid();
        }
    }

    private static int limited(DataInputStream in, int max) throws IOException {
        int count = in.readUnsignedShort();
        if (count > max) throw invalid();
        return count;
    }

    private static List<String> table(DataInputStream in, int max) throws IOException {
        int count = limited(in, max);
        var result = new ArrayList<String>(count);
        for (int i = 0; i < count; i++) result.add(string(in));
        return result;
    }

    private static String string(DataInputStream in) throws IOException {
        byte[] bytes = new byte[limited(in, 8192)];
        in.readFully(bytes);
        try {
            String value = StandardCharsets.UTF_8.newDecoder().decode(ByteBuffer.wrap(bytes)).toString();
            if (value.indexOf('\0') >= 0 || value.indexOf('\r') >= 0) throw invalid();
            return value;
        } catch (java.nio.charset.CharacterCodingException error) {
            throw invalid();
        }
    }

    private static IOException invalid() {
        return new IOException("GZ2001: повреждённый или несовместимый файл GAZC.");
    }

    private static Type pop(Deque<Type> stack) throws IOException {
        if (stack.isEmpty()) throw invalid();
        return stack.pop();
    }

    private static void verify(Handler handler, List<String> constants, int version) throws IOException {
        var stack = new ArrayDeque<Type>();
        var locals = new Type[handler.localCount];
        var code = handler.instructions;
        if (code.isEmpty() || code.get(code.size() - 1).opcode != 10) throw invalid();

        boolean hasTeleport = false;
        boolean hasReply = false;
        for (int i = 0; i < code.size(); i++) {
            var instruction = code.get(i);
            int op = instruction.opcode;
            int n = instruction.argument;
            if (instruction.line <= 0 || (op >= 6 && op != 14 && op != 15 && op != 17 && n != 0)) throw invalid();
            switch (op) {
                case 1 -> {
                    if (n < 0 || n >= constants.size()) throw invalid();
                    stack.push(Type.STRING);
                }
                case 2 -> stack.push(Type.INTEGER);
                case 3 -> {
                    if (n != 0 && n != 1) throw invalid();
                    stack.push(Type.BOOLEAN);
                }
                case 4 -> {
                    if (n < 0 || n >= locals.length || locals[n] == null) throw invalid();
                    stack.push(locals[n]);
                }
                case 5 -> {
                    if (n < 0 || n >= locals.length || locals[n] != null) throw invalid();
                    locals[n] = pop(stack);
                }
                case 6 -> {
                    if (handler.kind != Kind.COMMAND && handler.kind != Kind.JOIN) throw invalid();
                    stack.push(Type.RECIPIENT);
                }
                case 7 -> {
                    Type right = pop(stack);
                    if (pop(stack) != right || (right != Type.STRING && right != Type.INTEGER))
                        throw invalid();
                    stack.push(right);
                }
                case 8 -> {
                    if (pop(stack) != Type.STRING) throw invalid();
                }
                case 9 -> {
                    if (pop(stack) != Type.STRING || pop(stack) != Type.RECIPIENT) throw invalid();
                }
                case 11, 12 -> {
                    if (version < 2 || handler.kind != Kind.COMMAND || hasTeleport) throw invalid();
                    if (op == 12 && pop(stack) != Type.INTEGER) throw invalid();
                    hasTeleport = true;
                }
                case 13 -> {
                    if (version < 3 || handler.kind != Kind.REQUEST) throw invalid();
                    stack.push(Type.STRING);
                }
                case 14, 15 -> {
                    if (version < 3 || handler.kind != Kind.REQUEST || hasReply || pop(stack) != Type.STRING)
                        throw invalid();
                    if (op == 14) {
                        if (n >>> 8 < 200 || n >>> 8 > 599 || (n & 255) > 2) throw invalid();
                    } else if (n < 0 || n >= constants.size()
                        || !constants.get(n).matches("[a-zA-Z0-9][a-zA-Z0-9_./:-]{0,80}")) throw invalid();
                    hasReply = true;
                }
                case 16, 17, 18, 19, 20 -> {
                    if (version < 4 || handler.kind != Kind.MAIN) throw invalid();
                    switch (op) {
                        case 16 -> stack.push(Type.INTEGER);
                        case 17, 18 -> {
                            if (op == 17 && (n < 1 || n > 65535)) throw invalid();
                            stack.push(Type.STRING);
                        }
                        case 19 -> {
                            if (pop(stack) == Type.RECIPIENT) throw invalid();
                        }
                        case 20 -> {
                            if (pop(stack) != Type.INTEGER || !stack.isEmpty() || i + 2 != code.size()) throw invalid();
                        }
                    }
                }
                case 10 -> {
                    if (!stack.isEmpty() || i != code.size() - 1) throw invalid();
                }
                default -> throw invalid();
            }
            if (stack.size() > 64) throw invalid();
        }
        if (handler.kind == Kind.REQUEST && !hasReply) throw invalid();
    }

    public void execute(Handler handler, Host host) {
        if (!handlers.contains(handler)) throw new IllegalArgumentException("Чужой обработчик.");
        var locals = new Object[handler.localCount];
        var stack = new ArrayDeque<Object>();
        int output = 0;
        for (var instruction : handler.instructions) {
            int n = instruction.argument;
            try {
                switch (instruction.opcode) {
                    case 1 -> stack.push(constants.get(n));
                    case 2 -> stack.push(n);
                    case 3 -> stack.push(n != 0);
                    case 4 -> stack.push(locals[n]);
                    case 5 -> locals[n] = stack.pop();
                    case 6 -> stack.push(Objects.requireNonNull(host.recipient(), "Нет получателя."));
                    case 7 -> {
                        Object right = stack.pop();
                        Object left = stack.pop();
                        if (left instanceof String prefix) {
                            String suffix = (String) right;
                            if (prefix.length() + suffix.length() > 8192)
                                throw new IllegalStateException("Строка превышает 8192 единицы UTF-16.");
                            stack.push(prefix + suffix);
                        } else {
                            stack.push(Math.addExact((Integer) left, (Integer) right));
                        }
                    }
                    case 8, 9 -> {
                        String message = (String) stack.pop();
                        if (++output > 64) throw new IllegalStateException("Исчерпан лимит сообщений.");
                        if (instruction.opcode == 8) host.log().accept(message);
                        else send(stack.pop(), message);
                    }
                    case 10 -> { return; }
                    case 11 -> travel(host).spawn();
                    case 12 -> travel(host).random((Integer) stack.pop());
                    case 13 -> stack.push(host.request().body());
                    case 14 -> host.request().reply(n >>> 8, n & 255, (String) stack.pop());
                    case 15 -> host.request().ask(constants.get(n), (String) stack.pop());
                    case 16 -> stack.push(host.terminal().count());
                    case 17 -> stack.push(host.terminal().argument(n));
                    case 18 -> stack.push(host.terminal().readLine());
                    case 19 -> {
                        Object value = stack.pop();
                        host.terminal().print(value instanceof Boolean bit ? (bit ? "истина" : "ложь") : value.toString());
                    }
                    case 20 -> host.terminal().exitCode((Integer) stack.pop());
                    default -> throw new AssertionError();
                }
            } catch (RuntimeException error) {
                throw new IllegalStateException(name + ":" + instruction.line + ": " + error.getMessage(), error);
            }
        }
    }

    private static Travel travel(Host host) {
        if (host.travel() == null) throw new IllegalStateException("Телепортация доступна только на сервере.");
        return host.travel();
    }

    @SuppressWarnings("unchecked")
    private static void send(Object recipient, String message) {
        ((Consumer<String>) recipient).accept(message);
    }
}
