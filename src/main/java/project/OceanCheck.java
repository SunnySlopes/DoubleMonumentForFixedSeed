package project;

/**
 * Computes the ocean biome label of one result record on demand, for searches that ran without
 * the biome check. The point is the dual midpoint when the record has two dummy points, the
 * single point otherwise - the same convention the search uses when it classifies eagerly.
 */
final class OceanCheck {

    private OceanCheck() {
    }

    /** Localized ocean label of the record, or {@code null} when it cannot be computed. */
    static String label(String[] record, int mc) {
        long seed = seedOf(record);
        int[] point = point(record);
        if (seed < 0 || point == null) {
            return null;
        }
        String key = MonumentFinderBridge.oceanTypeLabel(seed, mc, point[0], point[1]);
        return key == null || key.isEmpty() ? null : I18n.get("result.oceanType." + key);
    }

    /**
     * Distinct surface biomes in the spawning boxes of the record's monuments (the 58x58 block
     * box around each of them), comma separated - or null when it cannot be computed. The
     * recorded point is no use here: it is where the player stands, some 76 blocks away from a
     * lone monument and the midpoint for a pair.
     */
    static String biomeList(String[] record, int mc) {
        long seed = seedOf(record);
        int[] monuments = ResultTable.monuments(record);
        if (seed < 0 || monuments == null) {
            return null;
        }
        int n = monuments.length / 2;
        int[] xs = new int[n];
        int[] zs = new int[n];
        for (int i = 0; i < n; i++) {
            xs[i] = monuments[2 * i];
            zs[i] = monuments[2 * i + 1];
        }
        try {
            return localize(MonumentFinderBridge.listBiomes(seed, mc, xs, zs));
        } catch (RuntimeException e) {
            return null;
        }
    }

    /** Maps cubiomes biome names to the current language; unknown names are kept verbatim. */
    static String localize(String names) {
        if (names == null || names.isBlank()) {
            return names;
        }
        StringBuilder sb = new StringBuilder();
        for (String raw : names.split(",")) {
            String name = raw.trim();
            if (name.isEmpty()) {
                continue;
            }
            String key = "biome." + name;
            String label = I18n.get(key);
            if (label.equals(key)) {
                label = name; // no translation for this biome: keep the registry name
            }
            if (sb.length() > 0) {
                sb.append(", ");
            }
            sb.append(label);
        }
        return sb.toString();
    }

    /** The record's seed, or -1 when it cannot be parsed. */
    private static long seedOf(String[] record) {
        try {
            return Long.parseLong(ResultTable.cell(record, ResultTable.SEED).trim());
        } catch (RuntimeException e) {
            return -1L;
        }
    }

    /** Ocean point of the record: dual midpoint when present, the single point otherwise. */
    private static int[] point(String[] record) {
        int[] d1 = parseXz(ResultTable.cell(record, ResultTable.D1));
        if (d1 == null) {
            return null;
        }
        int[] d2 = parseXz(ResultTable.cell(record, ResultTable.D2));
        if (d2 == null) {
            return d1;
        }
        return new int[]{(d1[0] + d2[0]) / 2, (d1[1] + d2[1]) / 2};
    }

    /** Parses an "x z" table cell, or {@code null} for "-"/empty. */
    static int[] parseXz(String cell) {
        if (cell == null) {
            return null;
        }
        String text = cell.trim();
        if (text.isEmpty() || "-".equals(text)) {
            return null;
        }
        int split = text.indexOf(' ');
        if (split <= 0) {
            return null;
        }
        try {
            return new int[]{Integer.parseInt(text.substring(0, split).trim()),
                    Integer.parseInt(text.substring(split + 1).trim())};
        } catch (NumberFormatException e) {
            return null;
        }
    }
}
