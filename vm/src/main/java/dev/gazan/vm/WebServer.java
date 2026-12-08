package dev.gazan.vm;

import com.sun.net.httpserver.HttpExchange;
import com.sun.net.httpserver.HttpServer;

import java.io.IOException;
import java.net.InetSocketAddress;
import java.nio.ByteBuffer;
import java.nio.charset.CharacterCodingException;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;
import java.util.Map;
import java.util.TreeMap;
import java.util.concurrent.ArrayBlockingQueue;
import java.util.concurrent.ThreadPoolExecutor;
import java.util.concurrent.TimeUnit;
import java.util.function.Consumer;

final class WebServer {
    private static final int MAX_BODY = 8192;
    private static final String[] MEDIA = {"text/plain", "text/html", "application/json"};

    private WebServer() {}

    static void start(Gvm vm, int port, Consumer<String> log, Consumer<String> errors) throws IOException {
        if (port < 0 || port > 65535) throw new IllegalArgumentException("Порт должен быть от 0 до 65535.");

        var routes = new TreeMap<String, Map<String, Gvm.Handler>>();
        List<Gvm.Handler> onStart = new ArrayList<>();
        List<Gvm.Handler> onStop = new ArrayList<>();
        for (var handler : vm.handlers()) {
            switch (handler.kind()) {
                case REQUEST -> {
                    String[] parts = handler.name().split(" ", 2);
                    routes.computeIfAbsent(parts[1], key -> new TreeMap<>()).put(parts[0], handler);
                }
                case ENABLE -> onStart.add(handler);
                case DISABLE -> onStop.add(handler);
                default -> throw new IllegalArgumentException("HTTP-приложение не может содержать Minecraft-обработчики.");
            }
        }
        if (routes.isEmpty()) throw new IllegalArgumentException("В модуле нет HTTP-маршрутов.");

        Ollama ollama = Ollama.fromEnvironment();
        System.setProperty("sun.net.httpserver.maxReqTime", "8");
        System.setProperty("sun.net.httpserver.maxRspTime", ollama == null ? "8" : "60");
        var server = HttpServer.create(new InetSocketAddress("127.0.0.1", port), 32);
        var workers = new ThreadPoolExecutor(4, 4, 0, TimeUnit.SECONDS, new ArrayBlockingQueue<>(32));
        server.setExecutor(workers);
        int actualPort = server.getAddress().getPort();
        var lifecycle = new Gvm.Host(log, null);
        try {
            server.createContext("/", exchange -> dispatch(exchange, vm, routes, actualPort, ollama, log, errors));
            for (var handler : onStart) vm.execute(handler, lifecycle);
            Runtime.getRuntime().addShutdownHook(new Thread(() -> {
                server.stop(1);
                workers.shutdownNow();
                try {
                    for (var handler : onStop) vm.execute(handler, lifecycle);
                } catch (RuntimeException error) {
                    errors.accept(error.getMessage());
                }
            }, "gazan-web-shutdown"));
            server.start();
        } catch (RuntimeException error) {
            server.stop(0);
            workers.shutdownNow();
            throw error;
        }
        log.accept("Gazan HTTP: http://127.0.0.1:" + actualPort + "/");
    }

    private static void dispatch(HttpExchange exchange, Gvm vm, Map<String, Map<String, Gvm.Handler>> routes,
                                 int port, Ollama ollama, Consumer<String> log, Consumer<String> errors) throws IOException {
        try (exchange) {
            String host = exchange.getRequestHeaders().getFirst("Host");
            String origin = exchange.getRequestHeaders().getFirst("Origin");
            if (!allowedHost(host, port) || (origin != null && !origin.equals("http://" + host))) {
                send(exchange, 403, 0, "Этот сервер принимает локальные запросы.");
                return;
            }

            var handlers = routes.get(exchange.getRequestURI().getRawPath());
            if (handlers == null) {
                send(exchange, 404, 0, "Маршрут не найден.");
                return;
            }
            var handler = handlers.get(exchange.getRequestMethod());
            if (handler == null) {
                exchange.getResponseHeaders().set("Allow", String.join(", ", handlers.keySet()));
                send(exchange, 405, 0, "Метод не поддерживается для этого маршрута.");
                return;
            }

            byte[] data = exchange.getRequestBody().readNBytes(MAX_BODY + 1);
            if (data.length > MAX_BODY) {
                exchange.getResponseHeaders().set("Connection", "close");
                send(exchange, 413, 0, "Тело запроса превышает 8192 байта.");
                return;
            }
            String body;
            try {
                body = StandardCharsets.UTF_8.newDecoder().decode(ByteBuffer.wrap(data)).toString();
            } catch (CharacterCodingException error) {
                send(exchange, 400, 0, "Тело запроса должно быть в UTF-8.");
                return;
            }

            var request = new Request(body, ollama);
            try {
                vm.execute(handler, new Gvm.Host(log, null, null, request));
            } catch (RuntimeException error) {
                errors.accept(error.getMessage());
                send(exchange, 500, 0, "Ошибка выполнения Gazan.");
                return;
            }
            send(exchange, request.status, request.media, request.response);
        }
    }

    private static boolean allowedHost(String host, int port) {
        return ("127.0.0.1:" + port).equals(host) || ("localhost:" + port).equals(host)
            || (port == 80 && ("127.0.0.1".equals(host) || "localhost".equals(host)));
    }

    private static void send(HttpExchange exchange, int status, int media, String body) throws IOException {
        exchange.getResponseHeaders().set("Content-Type", MEDIA[media] + "; charset=UTF-8");
        exchange.getResponseHeaders().set("X-Content-Type-Options", "nosniff");
        byte[] response = body.getBytes(StandardCharsets.UTF_8);
        boolean hasBody = response.length > 0 && status != 204 && status != 205 && status != 304
            && !exchange.getRequestMethod().equals("HEAD");
        exchange.sendResponseHeaders(status, hasBody ? response.length : -1);
        if (hasBody) exchange.getResponseBody().write(response);
    }

    private static final class Request implements Gvm.Request {
        private final String body;
        private final Ollama ollama;
        private int status;
        private int media;
        private String response;

        Request(String body, Ollama ollama) {
            this.body = body;
            this.ollama = ollama;
        }

        @Override public String body() { return body; }

        @Override public void ask(String model, String prompt) {
            var result = ollama == null ? Ollama.error(503, "Интеграция Ollama выключена.")
                : ollama.generate(model, prompt);
            reply(result.status(), 2, result.json());
        }

        @Override public void reply(int status, int media, String body) {
            this.status = status;
            this.media = media;
            this.response = body;
        }
    }
}
