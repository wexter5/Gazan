package dev.gazan.loader;

import org.bukkit.HeightMap;
import org.bukkit.Location;
import org.bukkit.Material;
import org.bukkit.World;
import org.bukkit.command.CommandSender;
import org.bukkit.entity.Player;
import org.bukkit.event.player.PlayerTeleportEvent;
import org.bukkit.plugin.java.JavaPlugin;
import org.bukkit.scheduler.BukkitTask;

import java.lang.reflect.Method;
import java.util.EnumSet;
import java.util.HashMap;
import java.util.Map;
import java.util.UUID;
import java.util.concurrent.CompletableFuture;
import java.util.concurrent.ThreadLocalRandom;
import java.util.concurrent.TimeUnit;
import java.util.logging.Level;

final class TravelService {
    private static final long COOLDOWN = TimeUnit.SECONDS.toNanos(30);
    private static final int MAX_REQUESTS = 4;
    private static final int ATTEMPTS = 16;
    private static final Method ASYNC_CHUNK = asyncChunkMethod();
    private static final EnumSet<Material> HAZARDS = EnumSet.of(
        Material.LAVA, Material.FIRE, Material.SOUL_FIRE, Material.MAGMA_BLOCK, Material.CACTUS,
        Material.CAMPFIRE, Material.SOUL_CAMPFIRE, Material.POWDER_SNOW, Material.SWEET_BERRY_BUSH,
        Material.WITHER_ROSE, Material.POINTED_DRIPSTONE, Material.END_PORTAL, Material.NETHER_PORTAL);

    private final JavaPlugin plugin;
    private final Map<UUID, Request> active = new HashMap<>();
    private final Map<UUID, Long> cooldowns = new HashMap<>();

    private static final class Request {
        final Player player;
        final World origin;
        BukkitTask timeout;

        Request(Player player) {
            this.player = player;
            this.origin = player.getWorld();
        }
    }

    TravelService(JavaPlugin plugin) {
        this.plugin = plugin;
    }

    void random(CommandSender sender, int radius) {
        Player player = requirePlayer(sender);
        if (player == null) return;
        World world = player.getWorld();
        if (world.getEnvironment() != World.Environment.NORMAL) {
            player.sendMessage("/rtp доступна в обычном мире. Используйте /spawn для возвращения.");
            return;
        }
        if (radius < 64 || radius > 3000) {
            player.sendMessage("Радиус /rtp должен быть от 64 до 3000 блоков.");
            return;
        }

        long now = System.nanoTime();
        cooldowns.values().removeIf(until -> until - now <= 0);
        Long until = cooldowns.get(player.getUniqueId());
        if (until != null) {
            long seconds = TimeUnit.NANOSECONDS.toSeconds(until - now - 1) + 1;
            player.sendMessage("Повторить /rtp можно через " + seconds + " сек.");
            return;
        }
        Request request = begin(player);
        if (request == null) return;
        cooldowns.put(player.getUniqueId(), now + COOLDOWN);
        player.sendMessage("Ищем безопасную точку…");
        search(request, world.getSpawnLocation(), radius, ATTEMPTS);
    }

    void spawn(CommandSender sender) {
        Player player = requirePlayer(sender);
        if (player == null) return;
        var world = plugin.getServer().getWorlds().stream()
            .filter(candidate -> candidate.getEnvironment() == World.Environment.NORMAL)
            .findFirst();
        if (world.isEmpty()) {
            player.sendMessage("Обычный мир недоступен.");
            return;
        }
        Request request = begin(player);
        if (request == null) return;
        Location destination = world.get().getSpawnLocation();
        load(request, destination, () -> teleport(request, destination, "Вы на точке появления."));
    }

    private static Player requirePlayer(CommandSender sender) {
        if (sender instanceof Player player) return player;
        sender.sendMessage("Эта команда доступна игроку в Minecraft.");
        return null;
    }

    private Request begin(Player player) {
        if (active.containsKey(player.getUniqueId())) {
            player.sendMessage("Подождите завершения текущей телепортации.");
            return null;
        }
        if (active.size() >= MAX_REQUESTS) {
            player.sendMessage("Телепортации заняты. Повторите команду чуть позже.");
            return null;
        }
        var request = new Request(player);
        request.timeout = plugin.getServer().getScheduler().runTaskLater(plugin,
            () -> finish(request, "Не удалось загрузить точку вовремя. Попробуйте позже."), 200);
        active.put(player.getUniqueId(), request);
        return request;
    }

    private void search(Request request, Location center, int radius, int remaining) {
        World world = center.getWorld();
        while (remaining > 0) {
            remaining--;
            var random = ThreadLocalRandom.current();
            double angle = random.nextDouble(2 * Math.PI);
            int inner = Math.min(64, radius / 2);
            double distance = Math.sqrt(random.nextDouble(inner * inner, radius * radius));
            int x = (int) Math.floor(center.getX() + distance * Math.cos(angle));
            int z = (int) Math.floor(center.getZ() + distance * Math.sin(angle));
            var column = new Location(world, x + 0.5, center.getY(), z + 0.5);
            // Keep the landing and its neighboring blocks in the same loaded chunk.
            if (edge(x) || edge(z) || !world.getWorldBorder().isInside(column)) continue;

            int attemptsLeft = remaining;
            load(request, column, () -> {
                Location landing = safeLanding(column);
                if (landing == null) {
                    search(request, center, radius, attemptsLeft);
                } else {
                    teleport(request, landing, "Случайная телепортация: X "
                        + landing.getBlockX() + ", Y " + landing.getBlockY() + ", Z " + landing.getBlockZ() + ".");
                }
            });
            return;
        }
        finish(request, "В данном радиусе не нашлось безопасного места. Попробуйте позже.");
    }

    private static boolean edge(int coordinate) {
        int position = Math.floorMod(coordinate, 16);
        return position == 0 || position == 15;
    }

    private static Location safeLanding(Location column) {
        World world = column.getWorld();
        int x = column.getBlockX();
        int z = column.getBlockZ();
        var ground = world.getHighestBlockAt(x, z, HeightMap.MOTION_BLOCKING_NO_LEAVES);
        if (ground.getType().isAir() && ground.getY() > world.getMinHeight())
            ground = ground.getRelative(0, -1, 0);
        int y = ground.getY() + 1;
        Material floor = ground.getType();
        if (y + 1 >= world.getMaxHeight() || !floor.isOccluding() || HAZARDS.contains(floor))
            return null;
        if (!world.getBlockAt(x, y, z).getType().isAir()
            || !world.getBlockAt(x, y + 1, z).getType().isAir())
            return null;

        for (int dx = -1; dx <= 1; dx++) {
            for (int dz = -1; dz <= 1; dz++) {
                for (int dy = -1; dy <= 1; dy++) {
                    if (HAZARDS.contains(world.getBlockAt(x + dx, y + dy, z + dz).getType()))
                        return null;
                }
            }
        }
        return new Location(world, column.getX(), y, column.getZ());
    }

    private void load(Request request, Location location, Runnable onLoaded) {
        chunk(location).whenComplete((chunk, error) -> {
            if (active.get(request.player.getUniqueId()) != request) return;
            if (!request.player.isOnline() || request.player.isDead() || request.player.getWorld() != request.origin) {
                finish(request, null);
                return;
            }
            if (error != null || chunk == null) {
                finish(request, "Не удалось загрузить точку телепортации.");
                return;
            }
            try {
                onLoaded.run();
            } catch (RuntimeException failure) {
                plugin.getLogger().log(Level.WARNING, "Ошибка при телепортации Gazan.", failure);
                finish(request, "Не удалось завершить телепортацию.");
            }
        });
    }

    private static Method asyncChunkMethod() {
        try {
            return World.class.getMethod("getChunkAtAsync", Location.class);
        } catch (NoSuchMethodException absentOnSpigot) {
            return null;
        }
    }

    private CompletableFuture<?> chunk(Location location) {
        if (ASYNC_CHUNK != null) {
            try {
                return (CompletableFuture<?>) ASYNC_CHUNK.invoke(location.getWorld(), location);
            } catch (ReflectiveOperationException error) {
                return CompletableFuture.failedFuture(error);
            }
        }
        var result = new CompletableFuture<org.bukkit.Chunk>();
        plugin.getServer().getScheduler().runTask(plugin, () -> {
            try {
                result.complete(location.getChunk());
            } catch (RuntimeException error) {
                result.completeExceptionally(error);
            }
        });
        return result;
    }

    private void teleport(Request request, Location destination, String success) {
        var from = request.player.getLocation();
        destination.setYaw(from.getYaw());
        destination.setPitch(from.getPitch());
        if (destination.getWorld().getWorldBorder().isInside(destination)
            && request.player.teleport(destination, PlayerTeleportEvent.TeleportCause.PLUGIN)) {
            request.player.setFallDistance(0);
            finish(request, success);
        } else {
            finish(request, "Телепортация отменена.");
        }
    }

    private void finish(Request request, String message) {
        if (!active.remove(request.player.getUniqueId(), request)) return;
        request.timeout.cancel();
        if (message != null && request.player.isOnline()) request.player.sendMessage(message);
    }

    void close() {
        for (Request request : active.values()) request.timeout.cancel();
        active.clear();
        cooldowns.clear();
    }
}
