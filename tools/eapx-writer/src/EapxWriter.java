import com.healthmarketscience.jackcess.Column;
import com.healthmarketscience.jackcess.ColumnBuilder;
import com.healthmarketscience.jackcess.DataType;
import com.healthmarketscience.jackcess.Database;
import com.healthmarketscience.jackcess.DatabaseBuilder;
import com.healthmarketscience.jackcess.IndexBuilder;
import com.healthmarketscience.jackcess.PropertyMap;
import com.healthmarketscience.jackcess.Row;
import com.healthmarketscience.jackcess.Table;
import com.healthmarketscience.jackcess.TableBuilder;

import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Objects;
import java.util.Set;

/**
 * Clean-room MS Access (.eapx/.eap) surgical row synchronizer for onlyArchitect.
 *
 * Uses Apache-2.0 Jackcess to apply INSERT / UPDATE / DELETE changes to an
 * existing user-owned .eapx/.eap file while preserving all untouched tables
 * and columns intact. Contains zero reflection so GraalVM native-image builds
 * a fast, self-contained native binary with zero Java runtime dependency.
 */
public final class EapxWriter {

    private static final String VERSION = "eapx-writer 1.0.8 (Jackcess 4.0.8)";

    public static void main(String[] args) {
        if (args.length == 1 && ("--version".equals(args[0]) || "-v".equals(args[0]))) {
            System.out.println(VERSION);
            return;
        }
        if (args.length == 1 && "--self-test".equals(args[0])) {
            runSelfTest();
            return;
        }
        if (args.length != 2) {
            System.err.println("Usage: eapx-writer <target.eapx> <manifest.json>");
            System.exit(2);
        }

        final File targetFile = new File(args[0]);
        final Path jsonPath = Path.of(args[1]);
        if (!targetFile.isFile()) {
            System.err.println("ERROR: Target .eapx file does not exist: " + targetFile);
            System.exit(1);
        }
        if (!Files.isRegularFile(jsonPath)) {
            System.err.println("ERROR: Manifest JSON file does not exist: " + jsonPath);
            System.exit(1);
        }

        try {
            final String jsonText = Files.readString(jsonPath, StandardCharsets.UTF_8);
            final Object parsed = new MiniJson(jsonText).parse();
            if (!(parsed instanceof Map<?, ?> root)) {
                throw new IllegalArgumentException("Manifest root must be a JSON object");
            }
            @SuppressWarnings("unchecked")
            final List<Object> tables = (List<Object>) root.get("tables");
            if (tables == null) {
                throw new IllegalArgumentException("Manifest missing 'tables' array");
            }

            int totalUpdated = 0;
            int totalInserted = 0;
            int totalDeleted = 0;

            try (Database db = new DatabaseBuilder(targetFile)
                    .setReadOnly(false)
                    .setAutoSync(true)
                    .open()) {
                db.setAllowAutoNumberInsert(true);

                for (Object tObj : tables) {
                    if (!(tObj instanceof Map<?, ?> tSpec)) continue;
                    final String tableName = asString(tSpec.get("name"));
                    @SuppressWarnings("unchecked")
                    final List<Object> keyObjs = (List<Object>) tSpec.get("keys");
                    @SuppressWarnings("unchecked")
                    final List<Object> rowObjs = (List<Object>) tSpec.get("rows");
                    if (tableName == null || keyObjs == null || rowObjs == null) continue;

                    final Table table = findTableIgnoreCase(db, tableName);
                    if (table == null) {
                        System.err.println("WARN: Table not found in .eapx, skipping: " + tableName);
                        continue;
                    }

                    final List<String> keys = new ArrayList<>();
                    for (Object k : keyObjs) {
                        if (k != null) keys.add(k.toString());
                    }

                    final int[] counts = syncTable(table, keys, rowObjs);
                    totalUpdated += counts[0];
                    totalInserted += counts[1];
                    totalDeleted += counts[2];
                }
                db.flush();
            }

            System.out.println("OK updated=" + totalUpdated + " inserted=" + totalInserted + " deleted=" + totalDeleted);
        } catch (Exception ex) {
            System.err.println("ERROR: " + ex.getClass().getSimpleName() + ": " + ex.getMessage());
            ex.printStackTrace(System.err);
            System.exit(1);
        }
    }

    private static void runSelfTest() {
        Path tmp = null;
        try {
            tmp = Files.createTempFile("eapx_writer_selftest_", ".mdb");
            Files.deleteIfExists(tmp);
            try (Database db = DatabaseBuilder.create(Database.FileFormat.V2000, tmp.toFile())) {
                Table t = new TableBuilder("t_object")
                        .addColumn(new ColumnBuilder("Object_ID", DataType.LONG).setAutoNumber(true))
                        .addColumn(new ColumnBuilder("Name", DataType.TEXT))
                        .addColumn(new ColumnBuilder("Note", DataType.MEMO))
                        .addColumn(new ColumnBuilder("IsActive", DataType.BOOLEAN))
                        .addIndex(new IndexBuilder(IndexBuilder.PRIMARY_KEY_NAME).addColumns("Object_ID").setPrimaryKey())
                        .addIndex(new IndexBuilder("idx_name").addColumns("Name"))
                        .toTable(db);
                t.addRow(1, "DiseñoOriginal", "Nota inicial", false);
                t.addRow(2, "ParaBorrar", null, true);
            }
            try (Database db = new DatabaseBuilder(tmp.toFile()).setReadOnly(false).open()) {
                db.setAllowAutoNumberInsert(true);
                Table t = db.getTable("t_object");
                List<Object> desired = List.of(
                        Map.of("Object_ID", 1L, "Name", "DiseñoEditado", "Note", "", "IsActive", 1L),
                        Map.of("Object_ID", 3L, "Name", "ClaseNuevaÑ", "Note", "Acentos áéíóú", "IsActive", 0L)
                );
                int[] counts = syncTable(t, List.of("Object_ID"), desired);
                if (counts[0] != 1 || counts[1] != 1 || counts[2] != 1) {
                    throw new IllegalStateException("Unexpected self-test counts: "
                            + counts[0] + "/" + counts[1] + "/" + counts[2]);
                }
            }
            try (Database db = new DatabaseBuilder(tmp.toFile()).setReadOnly(true).open()) {
                Table t = db.getTable("t_object");
                if (t.getRowCount() != 2) {
                    throw new IllegalStateException("Expected 2 rows after self-test, got " + t.getRowCount());
                }
            }
            System.out.println("SELF-TEST OK (" + VERSION + ")");
        } catch (Exception ex) {
            System.err.println("SELF-TEST FAILED: " + ex.getMessage());
            ex.printStackTrace(System.err);
            System.exit(1);
        } finally {
            if (tmp != null) {
                try { Files.deleteIfExists(tmp); } catch (IOException ignored) {}
            }
        }
    }

    private static Table findTableIgnoreCase(Database db, String name) throws IOException {
        Table direct = db.getTable(name);
        if (direct != null) return direct;
        for (String existing : db.getTableNames()) {
            if (existing.equalsIgnoreCase(name)) {
                return db.getTable(existing);
            }
        }
        return null;
    }

    private static int[] syncTable(Table table, List<String> keyCols, List<Object> desiredRows) throws IOException {
        // Map lowercase column name -> real Access Column
        final Map<String, Column> colByLower = new HashMap<>();
        for (Column c : table.getColumns()) {
            colByLower.put(c.getName().toLowerCase(Locale.ROOT), c);
        }

        // Resolve actual key column names in the Access table
        final List<Column> resolvedKeys = new ArrayList<>();
        for (String k : keyCols) {
            final Column col = colByLower.get(k.toLowerCase(Locale.ROOT));
            if (col == null) {
                throw new IllegalArgumentException(
                        "Key column '" + k + "' not found in Access table '" + table.getName() + "'");
            }
            resolvedKeys.add(col);
        }

        // Index desired rows by composite key string
        final Map<String, Map<String, Object>> desiredByKey = new LinkedHashMap<>();
        for (Object rObj : desiredRows) {
            if (!(rObj instanceof Map<?, ?> rawMap)) continue;
            final Map<String, Object> normalized = new LinkedHashMap<>();
            for (Map.Entry<?, ?> e : rawMap.entrySet()) {
                if (e.getKey() == null) continue;
                final Column col = colByLower.get(e.getKey().toString().toLowerCase(Locale.ROOT));
                if (col != null) {
                    normalized.put(col.getName(), e.getValue());
                }
            }
            final String compositeKey = buildKeyFromMap(resolvedKeys, normalized);
            if (compositeKey != null) {
                desiredByKey.put(compositeKey, normalized);
            }
        }

        int updated = 0;
        int inserted = 0;
        int deleted = 0;
        final Set<String> seenKeys = new HashSet<>();

        // Pass 1: Walk existing Access rows — update only modified rows, delete removed ones
        final List<Row> toDelete = new ArrayList<>();
        for (Row row : table) {
            final String key = buildKeyFromRow(resolvedKeys, row);
            if (key == null) continue;
            final Map<String, Object> target = desiredByKey.get(key);
            if (target == null) {
                toDelete.add(row);
                continue;
            }
            seenKeys.add(key);

            boolean dirty = false;
            for (Map.Entry<String, Object> entry : target.entrySet()) {
                final String colName = entry.getKey();
                final Column col = colByLower.get(colName.toLowerCase(Locale.ROOT));
                if (col == null || col.isAutoNumber()) continue;

                final Object newVal = coerceValue(col, entry.getValue());
                final Object curVal = row.get(colName);
                if (!valuesEqual(curVal, newVal, col.getType())) {
                    row.put(colName, newVal);
                    dirty = true;
                }
            }
            if (dirty) {
                table.updateRow(row);
                updated++;
            }
        }

        for (Row row : toDelete) {
            table.deleteRow(row);
            deleted++;
        }

        // Pass 2: Insert newly created rows
        for (Map.Entry<String, Map<String, Object>> entry : desiredByKey.entrySet()) {
            if (seenKeys.contains(entry.getKey())) continue;
            final Map<String, Object> insertMap = new LinkedHashMap<>();
            for (Map.Entry<String, Object> colEntry : entry.getValue().entrySet()) {
                final Column col = colByLower.get(colEntry.getKey().toLowerCase(Locale.ROOT));
                if (col == null) continue;
                final Object coerced = coerceValue(col, colEntry.getValue());
                if (coerced != null) {
                    insertMap.put(col.getName(), coerced);
                }
            }
            table.addRowFromMap(insertMap);
            inserted++;
        }

        return new int[]{updated, inserted, deleted};
    }

    private static String buildKeyFromRow(List<Column> keyCols, Row row) {
        final StringBuilder sb = new StringBuilder();
        for (int i = 0; i < keyCols.size(); i++) {
            if (i > 0) sb.append('\u001F');
            final Column col = keyCols.get(i);
            final Object v = row.get(col.getName());
            if (v == null) return null;
            sb.append(normalizeKeyPart(v));
        }
        return sb.toString();
    }

    private static String buildKeyFromMap(List<Column> keyCols, Map<String, Object> map) {
        final StringBuilder sb = new StringBuilder();
        for (int i = 0; i < keyCols.size(); i++) {
            if (i > 0) sb.append('\u001F');
            final Column col = keyCols.get(i);
            final Object v = map.get(col.getName());
            if (v == null) return null;
            sb.append(normalizeKeyPart(v));
        }
        return sb.toString();
    }

    private static String normalizeKeyPart(Object v) {
        if (v instanceof Number n) {
            return Long.toString(n.longValue());
        }
        return v.toString().toLowerCase(Locale.ROOT);
    }

    private static boolean valuesEqual(Object cur, Object next, DataType type) {
        if (cur == null && next == null) return true;
        // Treat null and empty string as equivalent for TEXT/MEMO so untouched empty EA fields don't churn
        if ((type == DataType.TEXT || type == DataType.MEMO)) {
            final String s1 = cur == null ? "" : cur.toString();
            final String s2 = next == null ? "" : next.toString();
            return s1.equals(s2);
        }
        if (cur == null || next == null) return false;
        if (cur instanceof Number n1 && next instanceof Number n2) {
            if (type == DataType.DOUBLE || type == DataType.FLOAT) {
                return Double.compare(n1.doubleValue(), n2.doubleValue()) == 0;
            }
            return n1.longValue() == n2.longValue();
        }
        return Objects.equals(cur, next);
    }

    private static Object coerceValue(Column col, Object val) {
        if (val == null) return null;
        final DataType type = col.getType();
        try {
            return switch (type) {
                case BOOLEAN -> {
                    if (val instanceof Boolean b) yield b;
                    if (val instanceof Number n) yield n.longValue() != 0;
                    final String s = val.toString().trim().toLowerCase(Locale.ROOT);
                    yield "1".equals(s) || "true".equals(s) || "yes".equals(s);
                }
                case BYTE -> (byte) toLong(val);
                case INT -> (short) toLong(val);
                case LONG -> (int) toLong(val);
                case FLOAT -> (float) toDouble(val);
                case DOUBLE -> toDouble(val);
                case TEXT -> {
                    String s = val.toString();
                    if (s.isEmpty() && !allowsZeroLength(col)) yield null;
                    final int maxChars = col.getLengthInUnits();
                    if (maxChars > 0 && s.length() > maxChars) {
                        s = s.substring(0, maxChars);
                    }
                    yield s;
                }
                case MEMO -> {
                    final String s = val.toString();
                    if (s.isEmpty() && !allowsZeroLength(col)) yield null;
                    yield s;
                }
                default -> val;
            };
        } catch (NumberFormatException ignored) {
            return null;
        }
    }

    private static boolean allowsZeroLength(Column col) {
        try {
            final PropertyMap props = col.getProperties();
            if (props != null) {
                final Object v = props.getValue(PropertyMap.ALLOW_ZERO_LEN_PROP);
                if (v instanceof Boolean b) return b;
            }
        } catch (Exception ignored) {
        }
        return false;
    }

    private static long toLong(Object val) {
        if (val instanceof Number n) return n.longValue();
        if (val instanceof Boolean b) return b ? 1L : 0L;
        final String s = val.toString().trim();
        if (s.isEmpty()) return 0L;
        if ("true".equalsIgnoreCase(s)) return 1L;
        if ("false".equalsIgnoreCase(s)) return 0L;
        return Long.parseLong(s);
    }

    private static double toDouble(Object val) {
        if (val instanceof Number n) return n.doubleValue();
        if (val instanceof Boolean b) return b ? 1.0 : 0.0;
        final String s = val.toString().trim();
        return s.isEmpty() ? 0.0 : Double.parseDouble(s);
    }

    private static String asString(Object o) {
        return o == null ? null : o.toString();
    }

    /**
     * Minimal RFC-8259 JSON parser (zero external dependencies, zero reflection).
     */
    private static final class MiniJson {
        private final String s;
        private int pos;

        MiniJson(String s) {
            this.s = s;
        }

        Object parse() {
            skipWs();
            final Object v = parseValue();
            skipWs();
            return v;
        }

        private Object parseValue() {
            skipWs();
            if (pos >= s.length()) throw new IllegalArgumentException("Unexpected end of JSON");
            final char c = s.charAt(pos);
            return switch (c) {
                case '{' -> parseObject();
                case '[' -> parseArray();
                case '"' -> parseString();
                case 't' -> { expect("true"); yield Boolean.TRUE; }
                case 'f' -> { expect("false"); yield Boolean.FALSE; }
                case 'n' -> { expect("null"); yield null; }
                default -> parseNumber();
            };
        }

        private Map<String, Object> parseObject() {
            pos++; // '{'
            final Map<String, Object> map = new LinkedHashMap<>();
            skipWs();
            if (pos < s.length() && s.charAt(pos) == '}') {
                pos++;
                return map;
            }
            while (true) {
                skipWs();
                final String key = parseString();
                skipWs();
                if (pos >= s.length() || s.charAt(pos) != ':') {
                    throw new IllegalArgumentException("Expected ':' at " + pos);
                }
                pos++;
                final Object val = parseValue();
                map.put(key, val);
                skipWs();
                if (pos >= s.length()) throw new IllegalArgumentException("Unterminated object");
                final char next = s.charAt(pos++);
                if (next == '}') break;
                if (next != ',') throw new IllegalArgumentException("Expected ',' or '}' at " + (pos - 1));
            }
            return map;
        }

        private List<Object> parseArray() {
            pos++; // '['
            final List<Object> list = new ArrayList<>();
            skipWs();
            if (pos < s.length() && s.charAt(pos) == ']') {
                pos++;
                return list;
            }
            while (true) {
                list.add(parseValue());
                skipWs();
                if (pos >= s.length()) throw new IllegalArgumentException("Unterminated array");
                final char next = s.charAt(pos++);
                if (next == ']') break;
                if (next != ',') throw new IllegalArgumentException("Expected ',' or ']' at " + (pos - 1));
            }
            return list;
        }

        private String parseString() {
            if (s.charAt(pos) != '"') throw new IllegalArgumentException("Expected '\"' at " + pos);
            pos++;
            final StringBuilder sb = new StringBuilder();
            while (pos < s.length()) {
                final char c = s.charAt(pos++);
                if (c == '"') return sb.toString();
                if (c == '\\') {
                    if (pos >= s.length()) throw new IllegalArgumentException("Unterminated escape");
                    final char e = s.charAt(pos++);
                    switch (e) {
                        case '"', '\\', '/' -> sb.append(e);
                        case 'b' -> sb.append('\b');
                        case 'f' -> sb.append('\f');
                        case 'n' -> sb.append('\n');
                        case 'r' -> sb.append('\r');
                        case 't' -> sb.append('\t');
                        case 'u' -> {
                            final String hex = s.substring(pos, pos + 4);
                            pos += 4;
                            sb.append((char) Integer.parseInt(hex, 16));
                        }
                        default -> throw new IllegalArgumentException("Invalid escape \\" + e);
                    }
                } else {
                    sb.append(c);
                }
            }
            throw new IllegalArgumentException("Unterminated string");
        }

        private Number parseNumber() {
            final int start = pos;
            if (pos < s.length() && s.charAt(pos) == '-') pos++;
            boolean isFloat = false;
            while (pos < s.length()) {
                final char c = s.charAt(pos);
                if (c >= '0' && c <= '9') {
                    pos++;
                } else if (c == '.' || c == 'e' || c == 'E' || c == '+' || c == '-') {
                    if ((c == '+' || c == '-') && pos > start && s.charAt(pos - 1) != 'e' && s.charAt(pos - 1) != 'E') {
                        break;
                    }
                    isFloat = true;
                    pos++;
                } else {
                    break;
                }
            }
            final String num = s.substring(start, pos);
            return isFloat ? Double.parseDouble(num) : Long.parseLong(num);
        }

        private void expect(String lit) {
            if (!s.startsWith(lit, pos)) {
                throw new IllegalArgumentException("Expected '" + lit + "' at " + pos);
            }
            pos += lit.length();
        }

        private void skipWs() {
            while (pos < s.length()) {
                final char c = s.charAt(pos);
                if (c == ' ' || c == '\t' || c == '\r' || c == '\n') pos++;
                else break;
            }
        }
    }
}
