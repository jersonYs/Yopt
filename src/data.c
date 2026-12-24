#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>
#include "../third_party/sqlite3.h"
#include "data.h"

static void *grow(void *p, size_t n) { p = realloc(p, n ? n : 1); if (!p) { fputs("out of memory\n", stderr); exit(1); } return p; }
static char *copy(const char *s, size_t n) { char *c = grow(NULL, n + 1); memcpy(c, s, n); c[n] = 0; return c; }

static void put(Table *t, int r, int c, const char *v) {
    if (c >= t->cols) {
        for (int i = 0; i < t->rows; i++) { t->cell[i] = grow(t->cell[i], (c + 1) * sizeof(char *)); for (int j = t->cols; j <= c; j++) t->cell[i][j] = NULL; }
        t->cols = c + 1;
    }
    while (r >= t->rows) { t->cell = grow(t->cell, (t->rows + 1) * sizeof *t->cell); t->cell[t->rows] = grow(NULL, t->cols * sizeof(char *)); memset(t->cell[t->rows], 0, t->cols * sizeof(char *)); t->rows++; }
    free(t->cell[r][c]); t->cell[r][c] = copy(v, strlen(v));
}
static char *slurp(const char *path, size_t *size) {
    FILE *f = fopen(path, "rb"); if (!f) return NULL;
    fseek(f, 0, SEEK_END); long n = ftell(f); rewind(f);
    char *b = grow(NULL, n + 1);
    if (fread(b, 1, n, f) != (size_t)n) { fclose(f); free(b); return NULL; }
    fclose(f); b[n] = 0; if (size) *size = n; return b;
}

/* ---------- CSV (comma or semicolon, quoted fields) ---------- */
static const char *csv(const char *path, Table *t) {
    char *s = slurp(path, NULL); if (!s) return "cannot open the file";
    char *p = s; if (!strncmp(p, "\xEF\xBB\xBF", 3)) p += 3;
    char sep = strcspn(p, ";") < strcspn(p, ",\n") ? ';' : ',';
    int r = 0, c = 0; char *field = grow(NULL, strlen(p) + 1);
    while (*p) {
        size_t n = 0; int quoted = 0;
        for (; *p && (quoted || (*p != sep && *p != '\n')); p++) {
            if (*p == '"') { if (quoted && p[1] == '"') field[n++] = *++p; else quoted = !quoted; }
            else if (*p != '\r') field[n++] = *p;
        }
        field[n] = 0;
        if (c || n || *p == sep) put(t, r, c, field);        /* skip blank lines */
        if (*p == sep) { c++; p++; } else { r++; c = 0; if (*p) p++; }
    }
    free(field); free(s); return NULL;
}

/* ---------- Excel: a zip file with XML inside ---------- */
static unsigned u16(const unsigned char *p) { return p[0] | p[1] << 8; }
static unsigned u32(const unsigned char *p) { return u16(p) | (unsigned)u16(p + 2) << 16; }
static char *unzip(const unsigned char *z, size_t n, const char *name) {
    if (n < 22) return NULL;
    size_t e = n - 22; while (e > 0 && u32(z + e) != 0x06054b50) e--;
    if (u32(z + e) != 0x06054b50) return NULL;
    size_t p = u32(z + e + 16);
    for (unsigned i = 0; i < u16(z + e + 10) && p + 46 <= n; i++) {
        unsigned method = u16(z + p + 10), csize = u32(z + p + 20), usize = u32(z + p + 24), nl = u16(z + p + 28), local = u32(z + p + 42);
        if (nl == strlen(name) && !memcmp(z + p + 46, name, nl)) {
            size_t data = local + 30 + u16(z + local + 26) + u16(z + local + 28);
            if (data + csize > n || usize > 200000000u) return NULL;
            char *out = grow(NULL, (size_t)usize + 1); out[usize] = 0;
            if (method == 0) memcpy(out, z + data, usize);
            else {
                z_stream st; memset(&st, 0, sizeof st);
                if (method != 8 || inflateInit2(&st, -MAX_WBITS) != Z_OK) return NULL;
                st.next_in = (Bytef *)(z + data); st.avail_in = csize; st.next_out = (Bytef *)out; st.avail_out = usize;
                int ok = inflate(&st, Z_FINISH); inflateEnd(&st);
                if (ok != Z_STREAM_END) return NULL;
            }
            return out;
        }
        p += 46 + nl + u16(z + p + 30) + u16(z + p + 32);
    }
    return NULL;
}
/* next <name ...> between p and end */
static char *tag(char *p, const char *end, const char *name) {
    size_t n = strlen(name);
    while (p && (p = strchr(p, '<')) && (!end || p < end)) {
        if (!strncmp(p + 1, name, n) && strchr(" />\r\n\t", p[1 + n])) return p;
        p++;
    }
    return NULL;
}
static int attr(const char *t, const char *name, char *out, size_t size) {
    const char *end = strchr(t, '>'); char key[64]; snprintf(key, 64, " %s=\"", name);
    const char *a = strstr(t, key); out[0] = 0;
    if (!a || !end || a > end) return 0;
    a += strlen(key); size_t n = strcspn(a, "\""); if (n >= size) n = size - 1;
    memcpy(out, a, n); out[n] = 0; return 1;
}
static void text(const char *from, const char *to, char *out, size_t *len, size_t max) {
    static const char *ent[] = { "&amp;", "&lt;", "&gt;", "&quot;", "&apos;" }; static const char ch[] = "&<>\"'";
    while (from < to && *len + 1 < max) {
        int k = 0; while (k < 5 && strncmp(from, ent[k], strlen(ent[k]))) k++;
        if (k < 5) { out[(*len)++] = ch[k]; from += strlen(ent[k]); } else out[(*len)++] = *from++;
    }
    out[*len] = 0;
}
/* all <t>...</t> pieces inside one element */
static void texts(char *p, char *end, char *out, size_t max) {
    size_t len = 0; out[0] = 0;
    while ((p = tag(p, end, "t"))) {
        char *a = strchr(p, '>'); if (!a) break;
        if (a[-1] == '/') { p = a; continue; }
        char *b = strstr(a, "</t>"); if (!b) break;
        text(a + 1, b, out, &len, max); p = b;
    }
}
static const char *xlsx(const char *path, const char *sheet, Table *t) {
    size_t n; unsigned char *z = (unsigned char *)slurp(path, &n); if (!z) return "cannot open the file";
    char *book = unzip(z, n, "xl/workbook.xml"), *rels = unzip(z, n, "xl/_rels/workbook.xml.rels");
    if (!book || !rels) return "this is not a valid .xlsx file";
    char rid[64] = "", name[256], id[64], target[256] = "", file[300];
    for (char *p = book; (p = tag(p, NULL, "sheet")); p++) {
        attr(p, "name", name, sizeof name);
        if (!sheet || !strcmp(name, sheet)) { attr(p, "r:id", rid, sizeof rid); break; }
    }
    if (!rid[0]) return "sheet not found in the Excel file";
    for (char *p = rels; (p = tag(p, NULL, "Relationship")); p++) {
        attr(p, "Id", id, sizeof id); if (!strcmp(id, rid)) { attr(p, "Target", target, sizeof target); break; }
    }
    if (target[0] == '/') snprintf(file, sizeof file, "%s", target + 1); else snprintf(file, sizeof file, "xl/%s", target);
    char *xml = unzip(z, n, file); if (!xml) return "cannot read the sheet";
    char **shared = NULL; int ns = 0; static char value[4096];
    char *ss = unzip(z, n, "xl/sharedStrings.xml");
    for (char *p = ss; p && (p = tag(p, NULL, "si")); ) {
        char *end = strstr(p, "</si>"); if (!end) end = p + 1;
        texts(p, end, value, sizeof value);
        shared = grow(shared, (ns + 1) * sizeof *shared); shared[ns++] = copy(value, strlen(value)); p = end;
    }
    int r = 0;
    for (char *row = xml; (row = tag(row, NULL, "row")); ) {
        char *gt = strchr(row, '>'), *end = gt && gt[-1] != '/' ? strstr(gt, "</row>") : NULL;
        if (!end) { row++; continue; }
        int next = 0; char rn[16]; if (attr(row, "r", rn, sizeof rn) && atoi(rn) > 0) r = atoi(rn) - 1;
        if (r >= 1048576) break;
        for (char *c = row; (c = tag(c, end, "c")); c++) {
            char ref[32], type[16]; char *cg = strchr(c, '>'); if (!cg || cg[-1] == '/') { next++; continue; }
            char *ce = strstr(cg, "</c>"); if (!ce) break;
            int col = next;
            if (attr(c, "r", ref, sizeof ref)) { col = 0; for (char *q = ref; *q >= 'A' && *q <= 'Z'; q++) col = col * 26 + *q - 'A' + 1; col--; }
            next = col + 1; attr(c, "t", type, sizeof type);
            size_t len = 0; value[0] = 0;
            char *v = tag(c, ce, "v");
            if (!strcmp(type, "inlineStr")) texts(c, ce, value, sizeof value);
            else if (v) { char *a = strchr(v, '>'), *b = a ? strstr(a, "</v>") : NULL; if (b) text(a + 1, b, value, &len, sizeof value); }
            if (!strcmp(type, "s")) { int k = atoi(value); snprintf(value, sizeof value, "%s", k >= 0 && k < ns ? shared[k] : ""); }
            if (value[0] && col >= 0 && col < 16384) { put(t, r, col, value); }
        }
        r++; row = end;
    }
    return NULL;
}

/* ---------- SQLite ---------- */
static const char *sql(const char *path, const char *query, Table *t) {
    static char err[300]; sqlite3 *db; sqlite3_stmt *st;
    if (!query) return "a database needs a query: from \"file.db\" query \"select ...\"";
    if (sqlite3_open_v2(path, &db, SQLITE_OPEN_READONLY, NULL) != SQLITE_OK) return "cannot open the database";
    if (sqlite3_prepare_v2(db, query, -1, &st, NULL) != SQLITE_OK) { snprintf(err, sizeof err, "SQL error: %s", sqlite3_errmsg(db)); return err; }
    int cols = sqlite3_column_count(st), r = 1, rc;
    for (int c = 0; c < cols; c++) put(t, 0, c, sqlite3_column_name(st, c));
    for (; (rc = sqlite3_step(st)) == SQLITE_ROW; r++)
        for (int c = 0; c < cols; c++) { const unsigned char *v = sqlite3_column_text(st, c); put(t, r, c, v ? (const char *)v : ""); }
    if (rc != SQLITE_DONE) { snprintf(err, sizeof err, "SQL error: %s", sqlite3_errmsg(db)); return err; }
    sqlite3_finalize(st); sqlite3_close(db); return NULL;
}

static int ends(const char *s, size_t n, const char *e) {
    size_t m = strlen(e); if (n < m) return 0;
    for (size_t i = 0; i < m; i++) if ((s[n - m + i] | 32) != (e[i] | 32)) return 0;
    return 1;
}
const char *load_table(const char *source, const char *query, Table *t) {
    memset(t, 0, sizeof *t);
    size_t n = strlen(source); const char *colon = strrchr(source, ':');
    if (colon && ends(source, colon - source, ".xlsx")) return xlsx(copy(source, colon - source), colon + 1, t);
    if (ends(source, n, ".xlsx")) return xlsx(source, NULL, t);
    if (ends(source, n, ".csv")) return csv(source, t);
    if (ends(source, n, ".db") || ends(source, n, ".sqlite")) return sql(source, query, t);
    return "unknown data format (use .csv, .xlsx, .db or .sqlite)";
}
