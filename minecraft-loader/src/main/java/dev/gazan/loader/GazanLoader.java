package dev.gazan.loader;

import dev.gazan.vm.Gvm;
import dev.gazan.vm.SqlDatabase;
import org.bukkit.Material;
import org.bukkit.inventory.ItemStack;
import org.bukkit.entity.Player;
import org.bukkit.permissions.Permission;
import org.bukkit.permissions.PermissionDefault;
import org.bukkit.command.Command;
import org.bukkit.command.CommandMap;
import org.bukkit.command.CommandSender;
import org.bukkit.command.SimpleCommandMap;
import org.bukkit.event.Event;
import org.bukkit.event.EventHandler;
import org.bukkit.event.EventPriority;
import org.bukkit.event.HandlerList;
import org.bukkit.event.Listener;
import org.bukkit.event.player.PlayerJoinEvent;
import org.bukkit.plugin.java.JavaPlugin;
import org.bukkit.scheduler.BukkitTask;

import java.io.IOException;
import java.math.BigDecimal;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.Path;
import java.sql.SQLException;
import java.util.ArrayList;
import java.util.Collections;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.Objects;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.TimeUnit;
import java.util.logging.Level;

public final class GazanLoader extends JavaPlugin implements Listener {
    private final List<Module> modules = new ArrayList<>();
    private final TravelService travel = new TravelService(this);
    private final ThreadLocal<Integer> depth = ThreadLocal.withInitial(() -> 0);
    private final Map<String, Resource> resources = new ConcurrentHashMap<>();
    private record Resource(Module owner, Object value) {}
    private CommandMap commandMap;

    private static final class Module {
        final Gvm vm;
        final List<Command> commands = new ArrayList<>();
        final List<Permission> permissions = new ArrayList<>();
        final Listener listener = new Listener() {};
        final Map<String, Gvm.Handler> callbacks = new HashMap<>();
        final Map<Object, Object> state = new ConcurrentHashMap<>();
        final List<BukkitTask> startingTasks = new ArrayList<>();
        boolean started;
        boolean committed;
        volatile boolean active = true;

        Module(Gvm vm) {
            this.vm = vm;
            for (var handler : vm.handlers()) {
                if (handler.kind() == Gvm.Kind.CALLBACK) callbacks.put(handler.name(), handler);
            }
        }

        synchronized void remember(BukkitTask task) {
            if (!active) task.cancel();
            else if (!committed) startingTasks.add(task);
        }

        synchronized void commit() {
            committed = true;
            startingTasks.clear();
        }

        synchronized void stop() {
            active = false;
            for (var task : startingTasks) task.cancel();
            startingTasks.clear();
        }
    }

    @Override
    public void onEnable() {
        saveDefaultConfig();
        Path data = getDataFolder().toPath().toAbsolutePath();
        Path root = data.resolve("plugins");
        try {
            Files.createDirectories(root);
            Files.createDirectories(data.resolve("libraries"));
            Files.createDirectories(data.resolve("cache"));
            Files.createDirectories(data.resolve("logs"));
            try (var folders = Files.list(root)) {
                for (Path entry : folders.sorted().toList()) {
                    if (Files.isDirectory(entry, LinkOption.NOFOLLOW_LINKS)) load(data, entry);
                    else if (Files.isRegularFile(entry, LinkOption.NOFOLLOW_LINKS)
                        && entry.getFileName().toString().endsWith(".gazc")) loadStandalone(entry);
                }
            }
            getServer().getPluginManager().registerEvents(this, this);
        } catch (IOException error) {
            getLogger().log(Level.SEVERE, "Не удалось открыть каталог плагинов Gazan.", error);
            getServer().getPluginManager().disablePlugin(this);
        }
    }

    private void load(Path data, Path folder) {
        try {
            var manifest = org.bukkit.configuration.file.YamlConfiguration.loadConfiguration(
                folder.resolve("plugin.yml").toFile());
            String main = manifest.getString("main", "");
            if (!main.matches("[\\p{L}_][\\p{L}_0-9]*"))
                throw new IOException("В plugin.yml требуется имя класса в поле main.");
            Path source = folder.resolve(main + ".gaz");
            Path binary = folder.resolve(main + ".gazc");
            if (Files.isRegularFile(source, LinkOption.NOFOLLOW_LINKS)
                && (!Files.isRegularFile(binary, LinkOption.NOFOLLOW_LINKS)
                    || Files.getLastModifiedTime(source).compareTo(Files.getLastModifiedTime(binary)) > 0)) {
                compile(data, source, folder.getFileName().toString());
            }
            if (!Files.isRegularFile(binary, LinkOption.NOFOLLOW_LINKS))
                throw new IOException("Отсутствует " + binary.getFileName());

            Gvm vm = Gvm.load(binary);
            if (!vm.name().equals(main)) throw new IOException("Имя модуля отличается от поля main.");
            activate(vm);
        } catch (InterruptedException error) {
            Thread.currentThread().interrupt();
            getLogger().warning("Компиляция прервана.");
        } catch (IOException | RuntimeException error) {
            getLogger().log(Level.WARNING, "Не удалось загрузить " + folder.getFileName(), error);
        }
    }

    private void loadStandalone(Path binary) {
        try {
            var vm = Gvm.load(binary);
            if (vm.pluginVersion().isEmpty()) throw new IOException("Добавьте «версия» в заголовок плагина.");
            if (!binary.getFileName().toString().equals(vm.name() + ".gazc"))
                throw new IOException("Имя файла должно совпадать с именем класса.");
            activate(vm);
        } catch (IOException | RuntimeException error) {
            getLogger().log(Level.WARNING, "Не удалось загрузить " + binary.getFileName(), error);
        }
    }

    private void activate(Gvm vm) throws IOException {
        if (modules.stream().anyMatch(module -> module.vm.name().equals(vm.name())))
            throw new IOException("Плагин уже загружен: " + vm.name());
        var staged = new Module(vm);
        try {
            if (vm.handlers().stream().anyMatch(handler -> handler.kind() == Gvm.Kind.REQUEST))
                throw new IOException("HTTP-модули запускаются отдельно через gazan serve.");
            if (vm.handlers().stream().anyMatch(handler -> handler.kind() == Gvm.Kind.MAIN))
                throw new IOException("Консольные программы запускаются отдельно через gazan run.");
            for (var handler : vm.handlers()) {
                if (handler.kind() == Gvm.Kind.COMMAND) staged.commands.add(register(staged, handler));
                if (handler.kind() == Gvm.Kind.EVENT) registerEvent(staged, handler);
            }
            staged.started = true;
            for (var handler : vm.handlers()) {
                if (handler.kind() == Gvm.Kind.ENABLE) execute(staged, handler, null, null, null, null);
            }
            staged.commit();
            modules.add(staged);
            getLogger().info("Загружен " + vm.name());
        } catch (IOException | RuntimeException error) {
            disable(staged);
            throw error;
        }
    }

    public final class ScriptObject {
        private final Module module;
        private final String type;
        private final Map<String, Object> properties = new ConcurrentHashMap<>();

        private ScriptObject(Module module, String type) {
            this.module = module;
            this.type = type;
        }

        public Object get(String key) { return properties.get(key); }
        public void put(String key, Object value) {
            if (value == null) properties.remove(key);
            else properties.put(key, value);
        }
        public int increment(String key) {
            return (int) properties.merge(key, 1, (old, step) -> Math.addExact((Integer) old, (Integer) step));
        }
        public Object invoke(String name, Object... args) {
            Object[] supplied = new Object[args.length + 1];
            supplied[0] = this;
            System.arraycopy(args, 0, supplied, 1, args.length);
            return invokeScript(module, type + "." + name, supplied, name);
        }
    }

    public final class ScriptServices {
        private final Module module;
        private ScriptServices(Module module) { this.module = module; }

        public ScriptObject newObject(String type) {
            if (module.callbacks.keySet().stream().noneMatch(name -> name.startsWith(type + ".")))
                throw new IllegalArgumentException("Класс не подключён: " + type);
            return new ScriptObject(module, type);
        }
        public void schedule(String name, long delay) {
            if (!module.callbacks.containsKey(name))
                throw new IllegalArgumentException("Обработчик не найден: " + name);
            module.remember(getServer().getScheduler().runTaskLater(GazanLoader.this,
                () -> invokeScript(module, name, new Object[0], null), delay));
        }
        public boolean equal(Object left, Object right) { return Objects.equals(left, right); }
        public String text(Object value) { return Objects.toString(value, "ничего"); }
        public int countArguments(Object[] args) { return args.length; }
        public Object argument(Object[] args, int index) { return args[index - 1]; }
        public SqlDatabase openDatabase(String name) throws SQLException {
            if (!name.matches("[\\p{L}\\p{N}_-]{1,64}\\.sqlite"))
                throw new IllegalArgumentException("Укажите имя файла .sqlite без пути.");
            return new SqlDatabase(getDataFolder().toPath().resolve(name));
        }
        public Object findResource(String name) {
            var found = resources.get(name);
            return found == null ? null : found.value();
        }
        public void publishResource(String name, Object value) {
            var resource = new Resource(module, Objects.requireNonNull(value));
            if (resources.putIfAbsent(name, resource) != null)
                throw new IllegalStateException("Ресурс уже опубликован: " + name);
        }
        public void declareOperatorPermission(String name) {
            if (!name.matches("[a-z0-9_.-]{1,128}"))
                throw new IllegalArgumentException("Недопустимое имя разрешения.");
            var manager = getServer().getPluginManager();
            if (manager.getPermission(name) != null) return;
            var permission = new Permission(name, PermissionDefault.OP);
            manager.addPermission(permission);
            module.permissions.add(permission);
        }
        public boolean isPlayer(Object sender) { return sender instanceof Player; }
        public List<Object> list(Object... items) { return java.util.Arrays.asList(items); }
        public String joinText(String separator, String[] values) { return String.join(separator, values); }
        public String replaceMatches(String text, String pattern, ScriptObject handler, String method, Object context) {
            if (text.length() > 8192) throw new IllegalArgumentException("Текст превышает 8192 символа.");
            var matches = java.util.regex.Pattern.compile(pattern).matcher(text);
            var output = new StringBuilder();
            int count = 0;
            while (count < 64 && matches.find()) {
                Object replacement = handler.invoke(method, context, matches.group());
                matches.appendReplacement(output, java.util.regex.Matcher.quoteReplacement(
                    replacement == null ? matches.group() : replacement.toString()));
                if (output.length() > 8192) throw new IllegalArgumentException("Результат превышает 8192 символа.");
                count++;
            }
            matches.appendTail(output);
            if (output.length() > 8192) throw new IllegalArgumentException("Результат превышает 8192 символа.");
            return output.toString();
        }
        public Long hundredths(String text) {
            if (text.length() > 19 || !text.matches("[0-9]+([.,][0-9]{1,2})?")) return null;
            try {
                return new BigDecimal(text.replace(',', '.')).movePointRight(2).longValueExact();
            } catch (ArithmeticException tooLarge) {
                return null;
            }
        }
        public Material material(String name) {
            return switch (name) {
                case "алмаз" -> Material.DIAMOND;
                case "алмазныйБлок" -> Material.DIAMOND_BLOCK;
                case "камень" -> Material.STONE;
                case "земля" -> Material.DIRT;
                case "хлеб" -> Material.BREAD;
                case "железныйМеч" -> Material.IRON_SWORD;
                default -> throw new IllegalArgumentException("Неизвестный материал: " + name);
            };
        }
        public ItemStack item(Material material) { return new ItemStack(material); }
    }

    private Object invokeScript(Module module, String name, Object[] args, String method) {
        var handler = module.callbacks.get(name);
        if (handler == null) throw new IllegalArgumentException("Обработчик не найден: " + name);
        return execute(module, handler, null, null, args, handler.name().contains(".") ? handler.name() : method);
    }

    private void registerEvent(Module module, Gvm.Handler handler) {
        var type = access(module, null, null, null, null).resolve(handler.name()).asSubclass(Event.class);
        var options = handler.permission().split(":");
        getServer().getPluginManager().registerEvent(type, module.listener, EventPriority.valueOf(options[0]),
            (listener, event) -> {
                if (!module.active || !type.isInstance(event)) return;
                try {
                    execute(module, handler, null, event, null, null);
                } catch (RuntimeException error) {
                    getLogger().log(Level.WARNING, "Ошибка в событии " + type.getName(), error);
                }
            }, this, options[1].equals("1"));
    }

    private void compile(Path data, Path source, String folder) throws IOException, InterruptedException {
        String configured = getConfig().getString("compiler", "").strip();
        if (configured.isEmpty()) throw new IOException("Укажите compiler в config.yml или соберите исходник.");
        Path executable = data.resolve(configured).normalize();
        Path log = data.resolve("logs").resolve(folder + ".log");
        Process process = new ProcessBuilder(executable.toString(), "compile", source.toString())
            .directory(source.getParent().toFile())
            .redirectErrorStream(true)
            .redirectOutput(log.toFile())
            .start();
        try {
            if (!process.waitFor(10, TimeUnit.SECONDS))
                throw new IOException("Компиляция превысила 10 секунд.");
            if (process.exitValue() != 0) throw new IOException("Компиляция завершилась ошибкой. См. " + log);
        } finally {
            if (process.isAlive()) process.destroyForcibly();
        }
    }

    private Command register(Module module, Gvm.Handler handler) {
        CommandMap map = commandMap();
        String label = handler.name();
        if (map.getCommand(label) != null || map.getCommand("gazan:" + label) != null)
            throw new IllegalArgumentException("Команда уже занята: /" + label);
        var command = new Command(label) {
            @Override
            public boolean execute(CommandSender sender, String commandLabel, String[] args) {
                if (!testPermission(sender)) return true;
                try {
                    GazanLoader.this.execute(module, handler, sender, null, args, null);
                } catch (RuntimeException error) {
                    getLogger().log(Level.WARNING, "Ошибка команды /" + label, error);
                    sender.sendMessage("Ошибка выполнения команды Gazan.");
                }
                return true;
            }

            @Override
            public List<String> tabComplete(CommandSender sender, String alias, String[] args) {
                var completion = module.callbacks.get("подсказки_" + label);
                if (completion == null || args.length == 0 || !testPermissionSilent(sender)) return List.of();
                try {
                    var result = GazanLoader.this.execute(module, completion, null, null,
                        new Object[]{sender, args}, null);
                    if (!(result instanceof List<?> choices)) return List.of();
                    String prefix = args[args.length - 1].toLowerCase(java.util.Locale.ROOT);
                    return choices.stream().filter(String.class::isInstance).map(String.class::cast)
                        .filter(choice -> choice.toLowerCase(java.util.Locale.ROOT).startsWith(prefix)).toList();
                } catch (RuntimeException error) {
                    getLogger().log(Level.WARNING, "Ошибка подсказок /" + label, error);
                    return List.of();
                }
            }
        };
        if (!handler.permission().isEmpty()) command.setPermission(handler.permission());
        if (!map.register("gazan", command)) {
            unregister(List.of(command));
            throw new IllegalStateException("Не удалось зарегистрировать /" + label);
        }
        return command;
    }

    private JavaInterop access(Module module, CommandSender recipient, Event event, Object[] args, String method) {
        boolean instance = method != null && method.contains(".") && args.length > 0 && args[0] instanceof ScriptObject;
        Object owner = instance ? args[0] : null;
        Object[] positional = instance ? java.util.Arrays.copyOfRange(args, 1, args.length) : args;
        return new JavaInterop(getClass().getClassLoader(),
            new Object[]{getServer(), this, module.state, recipient, positional, event, method,
                new ScriptServices(module), owner}, name -> {
                var handler = module.callbacks.get(name);
                if (handler == null) throw new IllegalArgumentException("Неизвестный обработчик Gazan: " + name);
                return (invoked, arguments) -> execute(module, handler, null, null, arguments, invoked);
            }, result -> {
                if (result instanceof BukkitTask task && task.getOwner() == this) module.remember(task);
            });
    }

    private Object execute(Module module, Gvm.Handler handler, CommandSender recipient, Event event, Object[] args, String method) {
        if (!module.active) throw new IllegalStateException("Модуль Gazan выключен: " + module.vm.name());
        int level = depth.get();
        if (level >= 32) throw new IllegalStateException("Превышена глубина вызовов Gazan.");
        depth.set(level + 1);
        try {
            return module.vm.executeResult(handler, new Gvm.Host(
                message -> getLogger().info("[" + module.vm.name() + "] " + message),
                recipient == null ? null : recipient::sendMessage,
                handler.kind() == Gvm.Kind.COMMAND ? new Gvm.Travel() {
                    @Override public void spawn() { travel.spawn(recipient); }
                    @Override public void random(int radius) { travel.random(recipient, radius); }
                } : null, null, null, access(module, recipient, event, args, method)));
        } finally {
            if (level == 0) depth.remove();
            else depth.set(level);
        }
    }

    @EventHandler
    public void onPlayerJoin(PlayerJoinEvent event) {
        for (var module : modules) {
            for (var handler : module.vm.handlers()) {
                if (handler.kind() == Gvm.Kind.JOIN) {
                    try {
                        execute(module, handler, event.getPlayer(), event, null, null);
                    } catch (RuntimeException error) {
                        getLogger().log(Level.WARNING, "Ошибка в событии ВходИгрока.", error);
                    }
                }
            }
        }
    }

    private void unregister(List<Command> registered) {
        if (registered.isEmpty()) return;
        CommandMap map = commandMap();
        Map<?, ?> known = knownCommands(map);
        for (Command command : registered) {
            known.values().removeIf(value -> value == command);
            command.unregister(map);
        }
    }

    private CommandMap commandMap() {
        if (commandMap == null) {
            try {
                commandMap = (CommandMap) getServer().getClass().getMethod("getCommandMap").invoke(getServer());
            } catch (ReflectiveOperationException error) {
                throw new IllegalStateException("Сервер не предоставил таблицу команд Bukkit.", error);
            }
        }
        return commandMap;
    }

    private static Map<?, ?> knownCommands(CommandMap map) {
        try {
            try {
                return (Map<?, ?>) map.getClass().getMethod("getKnownCommands").invoke(map);
            } catch (NoSuchMethodException absentOnSpigot) {
                var field = SimpleCommandMap.class.getDeclaredField("knownCommands");
                field.setAccessible(true);
                return (Map<?, ?>) field.get(map);
            }
        } catch (ReflectiveOperationException error) {
            throw new IllegalStateException("Сервер не предоставил список команд Bukkit.", error);
        }
    }

    private void disable(Module module) {
        HandlerList.unregisterAll(module.listener);
        try {
            unregister(module.commands);
            if (!module.started) return;
            for (var handler : module.vm.handlers()) {
                if (handler.kind() == Gvm.Kind.DISABLE) {
                    try {
                        execute(module, handler, null, null, null, null);
                    } catch (RuntimeException error) {
                        getLogger().log(Level.WARNING, "Ошибка при выключении " + module.vm.name(), error);
                    }
                }
            }
        } finally {
            resources.values().removeIf(resource -> resource.owner() == module);
            var manager = getServer().getPluginManager();
            module.permissions.forEach(manager::removePermission);
            module.stop();
        }
    }

    @Override
    public void onDisable() {
        travel.close();
        HandlerList.unregisterAll((Listener) this);
        Collections.reverse(modules);
        modules.forEach(this::disable);
        modules.clear();
    }
}
