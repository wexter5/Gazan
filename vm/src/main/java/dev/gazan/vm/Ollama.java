package dev.gazan.vm;

import java.io.IOException;
import java.net.HttpURLConnection;
import java.net.Proxy;
import java.net.SocketTimeoutException;
import java.net.URI;
import java.nio.charset.StandardCharsets;

final class Ollama {
    private static final int MAX_RESPONSE = 64 * 1024;
    private final URI endpoint;

    record Result(int status, String json) {}

    private Ollama(int port) {
        this.endpoint = URI.create("http://127.0.0.1:" + port + "/api/generate");
    }

    static Ollama fromEnvironment() {
        if (!"1".equals(System.getenv("GAZAN_OLLAMA"))) return null;
        String configured = System.getenv().getOrDefault("GAZAN_OLLAMA_PORT", "11434");
        int port = Integer.parseInt(configured);
        if (port < 1 || port > 65535) throw new IllegalArgumentException("Недопустимый порт Ollama.");
        return new Ollama(port);
    }

    Result generate(String model, String prompt) {
        if (prompt.isBlank()) return error(400, "Введите текст запроса.");
        HttpURLConnection connection = null;
        try {
            connection = (HttpURLConnection) endpoint.toURL().openConnection(Proxy.NO_PROXY);
            connection.setInstanceFollowRedirects(false);
            connection.setConnectTimeout(2000);
            connection.setReadTimeout(45000);
            connection.setRequestMethod("POST");
            connection.setRequestProperty("Content-Type", "application/json");
            connection.setRequestProperty("Accept", "application/json");
            connection.setDoOutput(true);

            String json = "{\"model\":" + quote(model) + ",\"prompt\":" + quote(prompt)
                + ",\"stream\":false,\"options\":{\"num_predict\":128}}";
            byte[] data = json.getBytes(StandardCharsets.UTF_8);
            connection.setFixedLengthStreamingMode(data.length);
            try (var output = connection.getOutputStream()) {
                output.write(data);
            }
            if (connection.getResponseCode() != 200)
                return error(502, "Ollama не смог обработать запрос. Проверьте имя и наличие модели.");
            String media = connection.getContentType();
            if (media == null || !media.split(";", 2)[0].strip().equalsIgnoreCase("application/json"))
                return error(502, "Ollama вернул ответ неизвестного формата.");
            try (var input = connection.getInputStream()) {
                byte[] result = input.readNBytes(MAX_RESPONSE + 1);
                if (result.length > MAX_RESPONSE)
                    return error(502, "Ответ Ollama превышает 64 КиБ.");
                return new Result(200, new String(result, StandardCharsets.UTF_8));
            }
        } catch (SocketTimeoutException error) {
            return error(504, "Ollama не ответил вовремя.");
        } catch (IOException error) {
            return error(502, "Локальный Ollama недоступен.");
        } finally {
            if (connection != null) connection.disconnect();
        }
    }

    static Result error(int status, String message) {
        return new Result(status, "{\"error\":" + quote(message) + "}");
    }

    private static String quote(String text) {
        var result = new StringBuilder(text.length() + 2).append('"');
        for (int i = 0; i < text.length(); i++) {
            char ch = text.charAt(i);
            if (ch == '"' || ch == '\\') result.append('\\').append(ch);
            else if (ch < 32) result.append("\\u00").append(Character.forDigit(ch >> 4, 16))
                .append(Character.forDigit(ch & 15, 16));
            else result.append(ch);
        }
        return result.append('"').toString();
    }
}
