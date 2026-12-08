package dev.gazan.loader;

import dev.gazan.vm.Gvm;
import org.bukkit.command.Command;
import org.bukkit.command.CommandMap;
import org.bukkit.command.CommandSender;
import org.bukkit.event.EventHandler;
import org.bukkit.event.HandlerList;
import org.bukkit.event.Listener;
import org.bukkit.event.player.PlayerJoinEvent;
import org.bukkit.plugin.java.JavaPlugin;

import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.concurrent.TimeUnit;
import java.util.logging.Level;

public final class GazanLoader extends JavaPlugin implements Listener {
    private final List<Gvm> modules = new ArrayList<>();
    private final List<Command> commands = new ArrayList<>();
    private final TravelService travel = new TravelService(this);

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
                for (Path folder : folders.filter(p -> Files.isDirectory(p, LinkOption.NOFOLLOW_LINKS))
                                          .sorted().toList()) {
                    load(data, folder);
                }
            }
            getServer().getPluginManager().registerEvents(this, this);
        } catch (IOException error) {
            getLogger().log(Level.SEVERE, "Не удалось открыть каталог плагинов Gazan.", error);
            getServer().getPluginManager().disablePlugin(this);
        }
    }

    private void load(Path data, Path folder) {
        var staged = new ArrayList<Command>();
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
            if (vm.handlers().stream().anyMatch(handler -> handler.kind() == Gvm.Kind.REQUEST))
                throw new IOException("HTTP-модули запускаются отдельно через gazan serve.");
            if (vm.handlers().stream().anyMatch(handler -> handler.kind() == Gvm.Kind.MAIN))
                throw new IOException("Консольные программы запускаются отдельно через gazan run.");
            for (var handler : vm.handlers()) {
                if (handler.kind() == Gvm.Kind.COMMAND) staged.add(register(vm, handler));
            }
            try {
                for (var handler : vm.handlers())
                    if (handler.kind() == Gvm.Kind.ENABLE) execute(vm, handler, null);
            } catch (RuntimeException error) {
                disable(vm);
                throw error;
            }
            modules.add(vm);
            commands.addAll(staged);
            getLogger().info("Загружен " + vm.name());
        } catch (InterruptedException error) {
            unregister(staged);
            Thread.currentThread().interrupt();
            getLogger().warning("Компиляция прервана.");
        } catch (IOException | RuntimeException error) {
            unregister(staged);
            getLogger().log(Level.WARNING, "Не удалось загрузить " + folder.getFileName(), error);
        }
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

    private Command register(Gvm vm, Gvm.Handler handler) {
        CommandMap map = getServer().getCommandMap();
        String label = handler.name();
        if (map.getCommand(label) != null || map.getCommand("gazan:" + label) != null)
            throw new IllegalArgumentException("Команда уже занята: /" + label);
        var command = new Command(label) {
            @Override
            public boolean execute(CommandSender sender, String commandLabel, String[] args) {
                if (!testPermission(sender)) return true;
                try {
                    GazanLoader.this.execute(vm, handler, sender);
                } catch (RuntimeException error) {
                    getLogger().log(Level.WARNING, "Ошибка команды /" + label, error);
                    sender.sendMessage("Ошибка выполнения команды Gazan.");
                }
                return true;
            }

            @Override
            public List<String> tabComplete(CommandSender sender, String alias, String[] args) {
                return List.of();
            }
        };
        if (!handler.permission().isEmpty()) command.setPermission(handler.permission());
        if (!map.register("gazan", command)) {
            unregister(List.of(command));
            throw new IllegalStateException("Не удалось зарегистрировать /" + label);
        }
        return command;
    }

    private void execute(Gvm vm, Gvm.Handler handler, CommandSender recipient) {
        if (!getServer().isPrimaryThread()) throw new IllegalStateException("Требуется поток сервера.");
        vm.execute(handler, new Gvm.Host(
            message -> getLogger().info("[" + vm.name() + "] " + message),
            recipient == null ? null : recipient::sendMessage,
            handler.kind() == Gvm.Kind.COMMAND ? new Gvm.Travel() {
                @Override public void spawn() { travel.spawn(recipient); }
                @Override public void random(int radius) { travel.random(recipient, radius); }
            } : null));
    }

    @EventHandler
    public void onPlayerJoin(PlayerJoinEvent event) {
        for (var vm : modules) {
            for (var handler : vm.handlers()) {
                if (handler.kind() == Gvm.Kind.JOIN) {
                    try {
                        execute(vm, handler, event.getPlayer());
                    } catch (RuntimeException error) {
                        getLogger().log(Level.WARNING, "Ошибка в событии ВходИгрока.", error);
                    }
                }
            }
        }
    }

    private void unregister(List<Command> registered) {
        if (registered.isEmpty()) return;
        CommandMap map = getServer().getCommandMap();
        for (Command command : registered) {
            map.getKnownCommands().values().removeIf(value -> value == command);
            command.unregister(map);
        }
    }

    private void disable(Gvm vm) {
        for (var handler : vm.handlers()) {
            if (handler.kind() == Gvm.Kind.DISABLE) {
                try {
                    execute(vm, handler, null);
                } catch (RuntimeException error) {
                    getLogger().log(Level.WARNING, "Ошибка при выключении " + vm.name(), error);
                }
            }
        }
    }

    @Override
    public void onDisable() {
        travel.close();
        HandlerList.unregisterAll((Listener) this);
        unregister(commands);
        commands.clear();
        Collections.reverse(modules);
        modules.forEach(this::disable);
        modules.clear();
    }
}
