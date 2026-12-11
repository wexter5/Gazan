package dev.gazan.vm;

import java.nio.file.Path;
import java.sql.Connection;
import java.sql.DriverManager;
import java.sql.PreparedStatement;
import java.sql.SQLException;
import java.util.LinkedHashMap;
import java.util.Map;
import java.util.UUID;

/** SQLite access for any Gazan server module. */
public final class SqlDatabase {
    private final String url;

    public SqlDatabase(Path path) throws SQLException {
        try {
            Class.forName("org.sqlite.JDBC");
        } catch (ClassNotFoundException error) {
            throw new SQLException("Среда исполнения не предоставила SQLite JDBC.", error);
        }
        url = "jdbc:sqlite:" + path.toAbsolutePath();
        open().close();
    }

    private Connection open() throws SQLException {
        var connection = DriverManager.getConnection(url);
        try (var statement = connection.createStatement()) {
            statement.execute("PRAGMA busy_timeout = 1500");
            return connection;
        } catch (SQLException failure) {
            connection.close();
            throw failure;
        }
    }

    public int execute(String sql, Object... values) throws SQLException {
        try (var connection = open(); var statement = connection.prepareStatement(sql)) {
            bind(statement, values);
            return statement.execute() ? 0 : statement.getUpdateCount();
        }
    }

    public Map<String, Object> first(String sql, Object... values) throws SQLException {
        try (var connection = open(); var statement = connection.prepareStatement(sql)) {
            bind(statement, values);
            try (var rows = statement.executeQuery()) {
                if (!rows.next()) return null;
                var columns = rows.getMetaData();
                Map<String, Object> result = new LinkedHashMap<>();
                for (int i = 1; i <= columns.getColumnCount(); i++)
                    result.put(columns.getColumnLabel(i), rows.getObject(i));
                return result;
            }
        }
    }

    private static void bind(PreparedStatement statement, Object[] values) throws SQLException {
        for (int i = 0; i < values.length; i++) {
            var value = values[i];
            statement.setObject(i + 1, value instanceof UUID uuid ? uuid.toString() : value);
        }
    }
}
