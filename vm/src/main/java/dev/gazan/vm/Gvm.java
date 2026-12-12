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

    public enum Kind { ENABLE, DISABLE, COMMAND, JOIN, REQUEST, MAIN, EVENT, CALLBACK }
    private enum Type { STRING, INTEGER, BOOLEAN, RECIPIENT, JAVA }
    private static final int[] BOT_ARITIES = {0, 2, 1, 0, 2, 1};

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

    public interface JavaAccess {
        Object context(int index);
        Object type(Object name);
        Object construct(Object type, Object[] arguments);
        Object proxy(Object type, Object handler);
        Object cast(Object type, Object value);
        Object call(Object target, String method, Object[] arguments);
        Object field(Object target, String name);
        Object index(Object target, Object key);
        Object value(Object value);
    }

    public record Host(Consumer<String> log, Consumer<String> recipient, Travel travel, Request request,
                       Terminal terminal, JavaAccess javaAccess) {
        public Host(Consumer<String> log, Consumer<String> recipient, Travel travel, Request request, Terminal terminal) {
            this(log, recipient, travel, request, terminal, null);
        }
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
    private final String pluginVersion;
    private final List<String> constants;
    private final List<Handler> handlers;

    private Gvm(String name, String pluginVersion, List<String> constants, List<Handler> handlers) {
        this.name = name;
        this.pluginVersion = pluginVersion;
        this.constants = List.copyOf(constants);
        this.handlers = List.copyOf(handlers);
    }

    public String name() { return name; }
    public String pluginVersion() { return pluginVersion; }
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
            if (version < 1 || version > 8) throw invalid();
            String name = string(in);
            if (name.isEmpty()) throw invalid();
            string(in); // Пакет.
            String pluginVersion = version >= 6 ? string(in) : "";
            if (pluginVersion.getBytes(StandardCharsets.UTF_8).length > 64
                || pluginVersion.indexOf('\n') >= 0 || pluginVersion.indexOf('\t') >= 0) throw invalid();
            table(in, 32); // Импорты.
            List<String> constants = table(in, 4096);
            int count = limited(in, 128);
            var handlers = new ArrayList<Handler>(count);
            var seen = new HashSet<String>();
            for (int i = 0; i < count; i++) {
                int tag = in.readUnsignedByte();
                if (tag > (version >= 5 ? 7 : version >= 4 ? 5 : version >= 3 ? 4 : 3)) throw invalid();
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
                } else if (kind == Kind.EVENT) {
                    if (!javaName(label) || !permission.matches("(LOWEST|LOW|NORMAL|HIGH|HIGHEST|MONITOR):[01]"))
                        throw invalid();
                } else if (kind == Kind.CALLBACK) {
                    if ((!label.matches("[a-zа-яё0-9_-]{1,32}")
                         && !label.matches("[a-zA-Z_][a-zA-Z_0-9]{0,63}")
                         && !(label.length() <= 240 && label.matches("[a-zA-Zа-яА-ЯёЁ_][a-zA-Zа-яА-ЯёЁ_0-9]*\\.[a-zA-Zа-яА-ЯёЁ_][a-zA-Zа-яА-ЯёЁ_0-9]*")))
                        || !permission.isEmpty()) throw invalid();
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
            return new Gvm(name, pluginVersion, constants, handlers);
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

    private static boolean javaName(String name) {
        return name.length() <= 240 && name.matches("[a-zA-Z_$][a-zA-Z0-9_$]*(\\.[a-zA-Z_$][a-zA-Z0-9_$]*)*");
    }

    private static void javaValue(Deque<Type> stack) throws IOException {
        if (pop(stack) == Type.RECIPIENT) throw invalid();
    }

    private static void merge(Type[] into, Type[] from) {
        for (int i = 0; i < into.length; i++) {
            if (into[i] != from[i]) into[i] = null;
        }
    }

    private static void verify(Handler handler, List<String> constants, int version) throws IOException {
        var stack = new ArrayDeque<Type>();
        var locals = new Type[handler.localCount];
        var code = handler.instructions;
        if (code.isEmpty() || code.get(code.size() - 1).opcode != 10) throw invalid();

        boolean hasTeleport = false;
        boolean hasReply = false;
        var incoming = new HashMap<Integer, Type[]>();
        var loopEntries = new HashMap<Integer, Type[]>();
        for (int i = 0; i < code.size(); i++) {
            var branch = incoming.get(i);
            if (branch != null) {
                if (!stack.isEmpty()) throw invalid();
                merge(locals, branch);
            }
            var instruction = code.get(i);
            int op = instruction.opcode;
            int n = instruction.argument;
            if (instruction.line <= 0 || (op >= 6 && op <= 20 && op != 14 && op != 15 && op != 17 && n != 0))
                throw invalid();
            if (op >= 21 && op < 33 && (version < 5 || (handler.kind == Kind.MAIN && (op != 31 || version < 8))
                || handler.kind == Kind.REQUEST))
                throw invalid();
            if ((op == 33 || op == 34) && (version < 5 || handler.kind == Kind.REQUEST
                || (version < 7 && handler.kind == Kind.MAIN)))
                throw invalid();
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
                    Type left = pop(stack);
                    if (version >= 6 && (left == Type.JAVA || right == Type.JAVA)) {
                        if (left == Type.RECIPIENT || right == Type.RECIPIENT) throw invalid();
                        stack.push(Type.JAVA);
                    } else {
                        if (left != right || (right != Type.STRING && right != Type.INTEGER))
                            throw invalid();
                        stack.push(right);
                    }
                }
                case 8, 9 -> {
                    Type message = pop(stack);
                    if (message != Type.STRING && (version < 5 || message != Type.JAVA))
                        throw invalid();
                    if (op == 9 && pop(stack) != Type.RECIPIENT) throw invalid();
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
                case 21, 23, 24, 27 -> {
                    if (n != 0) throw invalid();
                    javaValue(stack);
                    if (op != 21) javaValue(stack);
                    stack.push(Type.JAVA);
                }
                case 22, 25, 26 -> {
                    int count = op == 26 ? 0 : n & 255;
                    int name = op == 25 ? n >>> 8 : n;
                    if (count > 32 || (op == 22 && n != count) || (op != 22 &&
                        (name < 0 || name >= constants.size() || !javaName(constants.get(name))
                            || constants.get(name).contains(".")))) throw invalid();
                    for (int arg = 0; arg <= count; arg++) javaValue(stack);
                    stack.push(Type.JAVA);
                }
                case 28 -> {
                    if (n < 0 || n > (version >= 6 ? 8 : 6) || (n == 3 && handler.kind != Kind.COMMAND)
                        || (n == 4 && handler.kind != Kind.COMMAND && handler.kind != Kind.CALLBACK)
                        || (n == 5 && handler.kind != Kind.EVENT)
                        || (n >= 6 && n != 7 && handler.kind != Kind.CALLBACK)) throw invalid();
                    stack.push(Type.JAVA);
                }
                case 29 -> {
                    if (n != 0) throw invalid();
                    stack.push(Type.JAVA);
                }
                case 30 -> {
                    if (n < 0 || n >= constants.size() || constants.get(n).length() > 350
                        || !constants.get(n).matches("-?[0-9]+\\.[0-9]+")
                        || !Double.isFinite(Double.parseDouble(constants.get(n)))) throw invalid();
                    stack.push(Type.JAVA);
                }
                case 31, 32 -> {
                    if (n != 0 || (op == 32 && handler.kind != Kind.CALLBACK)) throw invalid();
                    javaValue(stack);
                    if (!stack.isEmpty()) throw invalid();
                }
                case 35 -> {
                    if (version < 7 || n < 0 || n > (version >= 8 ? 5 : 1)) throw invalid();
                    if (n <= 1) {
                        javaValue(stack);
                        javaValue(stack);
                    } else if (pop(stack) != Type.INTEGER || pop(stack) != Type.INTEGER) throw invalid();
                    stack.push(Type.BOOLEAN);
                }
                case 36 -> {
                    if (version < 8 || handler.kind != Kind.MAIN || n < 0 || n >= BOT_ARITIES.length) throw invalid();
                    for (int arg = 0; arg < BOT_ARITIES[n]; arg++)
                        if (pop(stack) != Type.STRING) throw invalid();
                    stack.push(Type.STRING);
                }
                case 37 -> {
                    if (version < 8 || handler.kind == Kind.REQUEST || n < 0 || n >= locals.length
                        || locals[n] == null || pop(stack) != locals[n]) throw invalid();
                }
                case 38 -> {
                    if (version < 8 || handler.kind == Kind.REQUEST || n != 0 || !stack.isEmpty()) throw invalid();
                    loopEntries.put(i, locals.clone());
                }
                case 39 -> {
                    var entry = loopEntries.get(n);
                    if (!stack.isEmpty() || entry == null) throw invalid();
                    for (int slot = 0; slot < locals.length; slot++)
                        if (entry[slot] != null && entry[slot] != locals[slot]) throw invalid();
                }
                case 33, 34 -> {
                    if (op == 33) {
                        var type = pop(stack);
                        if (type != Type.BOOLEAN && type != Type.JAVA) throw invalid();
                    }
                    if (!stack.isEmpty() || n <= i || n >= code.size()) throw invalid();
                    var previous = incoming.putIfAbsent(n, locals.clone());
                    if (previous != null) merge(previous, locals);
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
        executeResult(handler, host);
    }

    public Object executeResult(Handler handler, Host host) {
        if (!handlers.contains(handler)) throw new IllegalArgumentException("Чужой обработчик.");
        var locals = new Object[handler.localCount];
        var stack = new ArrayList<Object>(16);
        int output = 0;
        boolean teleported = false;
        int remaining = handler.kind == Kind.MAIN ? 100_000 : 10_000;
        for (int pc = 0; pc < handler.instructions.size(); pc++) {
            var instruction = handler.instructions.get(pc);
            int n = instruction.argument;
            try {
                if (--remaining < 0) throw new IllegalStateException("Instruction limit exceeded.");
                switch (instruction.opcode) {
                    case 1 -> stack.add(constants.get(n));
                    case 2 -> stack.add(n);
                    case 3 -> stack.add(n != 0);
                    case 4 -> stack.add(locals[n]);
                    case 5 -> locals[n] = stack.removeLast();
                    case 6 -> stack.add(Objects.requireNonNull(host.recipient(), "Нет получателя."));
                    case 7 -> {
                        Object right = stack.removeLast();
                        Object left = stack.removeLast();
                        if (host.javaAccess() != null) {
                            left = host.javaAccess().value(left);
                            right = host.javaAccess().value(right);
                        }
                        if (left instanceof String prefix) {
                            String suffix = (String) right;
                            if (prefix.length() + suffix.length() > 8192)
                                throw new IllegalStateException("Строка превышает 8192 единицы UTF-16.");
                            stack.add(prefix + suffix);
                        } else {
                            stack.add(Math.addExact((Integer) left, (Integer) right));
                        }
                    }
                    case 8, 9 -> {
                        Object value = stack.removeLast();
                        if (host.javaAccess() != null) value = host.javaAccess().value(value);
                        String message = (String) value;
                        if (++output > 64) throw new IllegalStateException("Исчерпан лимит сообщений.");
                        if (instruction.opcode == 8) host.log().accept(message);
                        else send(stack.removeLast(), message);
                    }
                    case 10 -> { return null; }
                    case 11, 12 -> {
                        if (teleported) throw new IllegalStateException("Only one teleport is allowed per handler.");
                        teleported = true;
                        if (instruction.opcode == 11) travel(host).spawn();
                        else travel(host).random((Integer) stack.removeLast());
                    }
                    case 13 -> stack.add(host.request().body());
                    case 14 -> host.request().reply(n >>> 8, n & 255, (String) stack.removeLast());
                    case 15 -> host.request().ask(constants.get(n), (String) stack.removeLast());
                    case 16 -> stack.add(host.terminal().count());
                    case 17 -> stack.add(host.terminal().argument(n));
                    case 18 -> stack.add(host.terminal().readLine());
                    case 19 -> {
                        Object value = stack.removeLast();
                        host.terminal().print(value instanceof Boolean bit ? (bit ? "истина" : "ложь") : value.toString());
                    }
                    case 20 -> host.terminal().exitCode((Integer) stack.removeLast());
                    case 21 -> stack.add(java(host).type(stack.removeLast()));
                    case 22 -> {
                        var args = arguments(stack, n);
                        stack.add(java(host).construct(stack.removeLast(), args));
                    }
                    case 23, 24, 27 -> {
                        Object right = stack.removeLast();
                        Object left = stack.removeLast();
                        var access = java(host);
                        stack.add(switch (instruction.opcode) {
                            case 23 -> access.proxy(left, right);
                            case 24 -> access.cast(left, right);
                            default -> access.index(left, right);
                        });
                    }
                    case 25 -> {
                        var args = arguments(stack, n & 255);
                        stack.add(java(host).call(stack.removeLast(), constants.get(n >>> 8), args));
                    }
                    case 26 -> stack.add(java(host).field(stack.removeLast(), constants.get(n)));
                    case 28 -> stack.add(java(host).context(n));
                    case 29 -> stack.add(null);
                    case 30 -> stack.add(Double.parseDouble(constants.get(n)));
                    case 31 -> stack.removeLast();
                    case 32 -> { return java(host).value(stack.removeLast()); }
                    case 33 -> {
                        Object condition = unwrap(host, stack.removeLast());
                        if (!(condition instanceof Boolean bit)) throw new IllegalStateException("Условие должно быть логическим.");
                        if (!bit) pc = n - 1;
                    }
                    case 34 -> pc = n - 1;
                    case 35 -> {
                        Object right = unwrap(host, stack.removeLast());
                        Object left = unwrap(host, stack.removeLast());
                        stack.add(switch (n) {
                            case 0 -> Objects.equals(left, right);
                            case 1 -> !Objects.equals(left, right);
                            case 2 -> (Integer) left < (Integer) right;
                            case 3 -> (Integer) left <= (Integer) right;
                            case 4 -> (Integer) left > (Integer) right;
                            case 5 -> (Integer) left >= (Integer) right;
                            default -> throw new AssertionError();
                        });
                    }
                    case 36 -> throw new IllegalStateException("Use gazan run for standalone bot programs.");
                    case 37 -> locals[n] = stack.removeLast();
                    case 38 -> {}
                    case 39 -> pc = n - 1;
                    default -> throw new AssertionError();
                }
            } catch (RuntimeException error) {
                throw new IllegalStateException(name + ":" + instruction.line + ": " + error.getMessage(), error);
            }
        }
        throw new AssertionError();
    }

    private static Object[] arguments(ArrayList<Object> stack, int count) {
        var args = new Object[count];
        for (int i = count - 1; i >= 0; i--) args[i] = stack.removeLast();
        return args;
    }

    private static Object unwrap(Host host, Object value) {
        return host.javaAccess() == null ? value : host.javaAccess().value(value);
    }

    private static JavaAccess java(Host host) {
        if (host.javaAccess() == null) throw new IllegalStateException("Доступ к Java требует сервера Minecraft.");
        return host.javaAccess();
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
