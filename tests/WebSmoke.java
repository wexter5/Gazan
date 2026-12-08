import com.sun.net.httpserver.HttpServer;

import java.io.BufferedReader;
import java.io.InputStreamReader;
import java.net.InetSocketAddress;
import java.net.URI;
import java.net.http.HttpClient;
import java.net.http.HttpRequest;
import java.net.http.HttpResponse;
import java.nio.charset.StandardCharsets;
import java.time.Duration;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicReference;

class WebSmoke {
    private static final HttpClient CLIENT = HttpClient.newHttpClient();

    public static void main(String[] args) throws Exception {
        var modelRequest = new AtomicReference<String>();
        var model = HttpServer.create(new InetSocketAddress("127.0.0.1", 0), 0);
        model.createContext("/api/generate", exchange -> {
            try (exchange) {
                if (!exchange.getRequestMethod().equals("POST")) throw new AssertionError("Ожидался POST.");
                modelRequest.set(new String(exchange.getRequestBody().readAllBytes(), StandardCharsets.UTF_8));
                byte[] json = "{\"response\":\"Проверка модели\"}".getBytes(StandardCharsets.UTF_8);
                exchange.getResponseHeaders().set("Content-Type", "application/json");
                exchange.sendResponseHeaders(200, json.length);
                exchange.getResponseBody().write(json);
            }
        });
        model.start();
        try {
            var launch = new ProcessBuilder(args[0], "-jar", args[1], "--serve", args[2], "0");
            launch.environment().put("GAZAN_OLLAMA", "1");
            launch.environment().put("GAZAN_OLLAMA_PORT", Integer.toString(model.getAddress().getPort()));
            Process app = launch.redirectErrorStream(true).start();
            try (var log = new BufferedReader(new InputStreamReader(app.getInputStream(), StandardCharsets.UTF_8))) {
                URI base = waitForApp(log);
                verify(request(base, "/", null), 200, "text/html", "<h1>Веб-приложение на Gazan</h1>");
                verify(request(base, "/api/status", null), 200, "application/json", "\"готово\":true");
                verify(request(base, "/api/echo", "Привет"), 200, "text/plain", "Получено: Привет");
                verify(request(base, "/api/echo", "a".repeat(8193)), 413, "text/plain", "8192");
                verify(request(base, "/api/missing", null), 404, "text/plain", "не найден");
                var wrongMethod = request(base, "/api/echo", null);
                verify(wrongMethod, 405, "text/plain", "не поддерживается");
                expect(wrongMethod.headers().firstValue("Allow").orElse("").equals("POST"), wrongMethod);
                verify(request(base, "/api/ai", "Строка \"один\"\nдва"), 200, "application/json", "Проверка модели");
                String sent = modelRequest.get();
                expect(sent.contains("\"model\":\"llama3.2\"") && sent.contains("\"stream\":false")
                    && sent.contains("Строка \\\"один\\\"\\u000aдва"), sent);
            } finally {
                app.destroy();
                if (!app.waitFor(5, TimeUnit.SECONDS)) {
                    app.destroyForcibly();
                    app.waitFor(5, TimeUnit.SECONDS);
                }
            }
        } finally {
            model.stop(0);
        }
    }

    private static URI waitForApp(BufferedReader log) throws Exception {
        StringBuilder output = new StringBuilder();
        for (String line; (line = log.readLine()) != null;) {
            if (line.startsWith("Gazan HTTP: ")) return URI.create(line.substring("Gazan HTTP: ".length()));
            output.append(line).append('\n');
        }
        throw new AssertionError("Сервер не запустился: " + output);
    }

    private static HttpResponse<String> request(URI base, String path, String input) throws Exception {
        var request = HttpRequest.newBuilder(base.resolve(path)).timeout(Duration.ofSeconds(4));
        if (input != null) request.POST(HttpRequest.BodyPublishers.ofString(input));
        return CLIENT.send(request.build(), HttpResponse.BodyHandlers.ofString());
    }

    private static void verify(HttpResponse<String> response, int status, String media, String content) {
        expect(response.statusCode() == status && response.body().contains(content)
            && response.headers().firstValue("Content-Type").orElse("").startsWith(media),
            response + " " + response.body());
    }

    private static void expect(boolean condition, Object detail) {
        if (!condition) throw new AssertionError(detail);
    }
}
