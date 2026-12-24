/* yoptc 0.11 - Yopt compiler (LP and MIP), by Yerson.  gcc -O3 -std=c99 yoptc.c -o yoptc -lm
   Usage: yoptc model.yopt [out.lp]                                          */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <ctype.h>
#include <math.h>
#include "data.h"

enum { SET, PAR, VAR };
typedef struct Sym { char name[64]; int kind, nd, dim[4], n, base, type; double lo, hi; char (*el)[64]; double *val; } Sym;
typedef struct Node { char op; double num; Sym *s; int nd, ix[4], hasvar; struct Node *a, *b; } Node;
typedef struct { Node *l, *r; int rel, nd, ix[4]; char name[64]; } Con;
typedef struct { int n, *col; double *v, rhs; int rel; char name[64]; int idx[4], nd, set[4]; } Row;

static Sym sym[512]; static int nsym, cur[512], bound[512], nvar;
static Con con[512]; static int ncon; static Row *row; static int nrow, rowcap;
static Node *obj; static int sense = 1;
static char *p, tok[64]; static int line = 1;

static void die(const char *f, ...) {
    va_list a; va_start(a, f);
    fprintf(stderr, "error, line %d: ", line); vfprintf(stderr, f, a); fputc('\n', stderr); exit(1);
}
static void *mem(size_t n) { void *m = calloc(n ? n : 1, 1); if (!m) die("out of memory"); return m; }

/* ---------- lexer ---------- */
static void next(void) {
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '#') {
        if (*p == '#') while (*p && *p != '\n') p++; else p++;
    }
    int n = 0;
    if (!*p) { tok[0] = 0; return; }
    if (isalnum((unsigned char)*p) || *p == '_')
        while (isalnum((unsigned char)*p) || *p == '_' || (*p == '.' && isdigit((unsigned char)tok[0]))) {
            if (n > 62) die("name too long");
            tok[n++] = *p++; tok[n] = 0;
        }
    else {
        tok[n++] = *p++;
        if (strchr("<>=", tok[0]) && *p == '=') tok[n++] = *p++;
    }
    tok[n] = 0;
}
static int is(const char *s) { return !strcmp(tok, s); }
static int eat(const char *s) { if (!is(s)) return 0; if (*s == '\n') line++; next(); return 1; }
static void need(const char *s) { if (!eat(s)) die("expected '%s', found '%s'", *s == '\n' ? "end of line" : s, tok); }
static void eol(void) { if (tok[0]) need("\n"); }
static double number(void) {
    int neg = eat("-"); char *end; double v = strtod(tok, &end);
    if (!tok[0] || *end) die("expected a number, found '%s'", tok);
    next(); return neg ? -v : v;
}

static Sym *find(const char *n) { for (int i = 0; i < nsym; i++) if (!strcmp(sym[i].name, n)) return &sym[i]; return NULL; }
static Sym *newsym(int kind) {
    if (!isalpha((unsigned char)tok[0])) die("expected a name");
    if (find(tok)) die("'%s' already declared", tok);
    if (nsym == 512) die("too many symbols");
    Sym *s = &sym[nsym++]; strcpy(s->name, tok); s->kind = kind; s->n = 1; next(); return s;
}
static int setref(void) {
    Sym *s = find(tok); if (!s || s->kind != SET) die("'%s' is not a set", tok);
    next(); return (int)(s - sym);
}
static int indexlist(int *ix) {
    int nd = 0;
    do { if (nd == 4) die("max 4 indices"); ix[nd++] = setref(); } while (eat(","));
    return nd;
}
static void dims(Sym *s) {
    if (!eat("[")) return;
    s->nd = indexlist(s->dim); need("]");
    for (int d = 0; d < s->nd; d++) s->n *= sym[s->dim[d]].n;
}

/* ---------- data from files and databases ---------- */
static const char *model_path;
static void clean(char *out, const char *in) {          /* element names: no spaces or symbols */
    int n = 0; while (*in == ' ') in++;
    for (; *in && n < 63; in++) out[n++] = isalnum((unsigned char)*in) || (unsigned char)*in >= 128 || *in == '.' ? *in : '_';
    while (n && out[n - 1] == '_') n--;
    out[n] = 0;
}
static char *quoted(void);
static const char *cellat(Table *t, int r, int c) { return r < t->rows && c < t->cols && t->cell[r][c] ? t->cell[r][c] : ""; }
static int blank(Table *t, int r) { for (int c = 0; c < t->cols; c++) if (*cellat(t, r, c)) return 0; return 1; }

enum { HEADER, LIST, MATRIX, VALUES };
typedef struct { Table t; int mode, r0, c0, r1, c1; char name[200]; } Data;
static int cellref(const char **p, int *r, int *c) {     /* "B12" -> row 11, column 1 */
    int col = 0, row = 0;
    while (isalpha((unsigned char)**p)) col = col * 26 + (toupper((unsigned char)*(*p)++) - 'A' + 1);
    while (isdigit((unsigned char)**p)) row = row * 10 + (*(*p)++ - '0');
    *r = row - 1; *c = col - 1; return col > 0 && row > 0 && col <= 16384 && row <= 1048576;
}
/* from "file" [query "sql"] [range|table|values "sheet!A1:C9"] */
static Data readdata(void) {
    Data d; memset(&d, 0, sizeof d);
    if (!eat("from")) die("expected 'from'");
    char *src = quoted(), *query = NULL, *cells = NULL; if (eat("query")) query = quoted();
    if (is("range") || is("table") || is("values")) { d.mode = is("range") ? LIST : is("table") ? MATRIX : VALUES; next(); cells = quoted(); }
    snprintf(d.name, sizeof d.name, "%s%s%s", src, cells ? " " : "", cells ? cells : "");
    const char *slash = strrchr(model_path, '/'), *back = strrchr(model_path, '\\'); if (back > slash) slash = back;
    char *bang = cells ? strrchr(cells, '!') : NULL;
    char *full = mem(strlen(model_path) + strlen(src) + (cells ? strlen(cells) : 0) + 2);   /* relative to the model file */
    if (slash && src[0] != '/' && src[0] != '\\' && !(src[0] && src[1] == ':')) memcpy(full, model_path, slash - model_path + 1);
    strcat(full, src);
    if (bang) { *bang = 0; strcat(full, ":"); strcat(full, cells); }
    const char *err = load_table(full, query, &d.t);
    if (err) die("%s: %s", d.name, err);
    if (cells) {
        const char *p = bang ? bang + 1 : cells;
        int ok = cellref(&p, &d.r0, &d.c0); d.r1 = d.r0; d.c1 = d.c0;
        if (ok && *p == ':') { p++; ok = cellref(&p, &d.r1, &d.c1); }
        if (!ok || *p || d.r1 < d.r0 || d.c1 < d.c0) die("%s: wrong cell range, use for example \"Sheet1!A2:B10\"", d.name);
    } else {                                              /* header mode: ignore blank rows */
        int n = 0; for (int r = 0; r < d.t.rows; r++) if (!blank(&d.t, r)) d.t.cell[n++] = d.t.cell[r];
        d.t.rows = n;
        if (n < 2) die("%s: no data (the first row must hold the column names)", d.name);
        d.r0 = 1; d.r1 = n - 1; d.c1 = d.t.cols - 1;
    }
    return d;
}
static void addelement(Sym *s, const char *raw) {
    char e[64]; clean(e, raw); if (!e[0]) return;
    for (int k = 0; k < s->n; k++) if (!strcmp(s->el[k], e)) return;
    s->el = realloc(s->el, (s->n + 1) * 64); if (!s->el) die("out of memory");
    strcpy(s->el[s->n++], e);
}
static void loadset(Sym *s) {
    Data d = readdata(); s->n = 0;
    if (d.mode == HEADER) {
        int col = 0; for (int c = 0; c < d.t.cols; c++) if (!strcmp(cellat(&d.t, 0, c), s->name)) col = c;
        d.c0 = d.c1 = col;
    }
    for (int r = d.r0; r <= d.r1; r++) for (int c = d.c0; c <= d.c1; c++) addelement(s, cellat(&d.t, r, c));
    if (!s->n) die("set '%s' is empty: check %s", s->name, d.name);
}
static int position(Sym *s, int dim, const char *raw, Data *d) {
    Sym *set = &sym[s->dim[dim]]; char e[64]; clean(e, raw);
    for (int k = 0; k < set->n; k++) if (!strcmp(set->el[k], e)) return k;
    die("'%s': '%s' is not in set '%s' (%s)", s->name, e, set->name, d->name); return 0;
}
static void store(Sym *s, int o, const char *v, char *seen, Data *d) {
    while (*v == ' ') v++;
    if (!*v) return;                                      /* empty cell: stays 0 */
    char *end; double x = strtod(v, &end); while (*end == ' ') end++;
    if (end == v || *end) die("'%s': '%s' is not a number (%s)", s->name, v, d->name);
    if (seen[o]) die("'%s': repeated key (%s)", s->name, d->name);
    s->val[o] = x; seen[o] = 1;
}
static void loadparam(Sym *s) {
    Data d = readdata(); char *seen = mem(s->n); int got = 0;
    if (d.mode == VALUES) {                               /* numbers only, in set order */
        int count = (d.r1 - d.r0 + 1) * (d.c1 - d.c0 + 1), o = 0;
        if (count != s->n) die("'%s' needs %d cells and the range has %d (%s)", s->name, s->n, count, d.name);
        for (int r = d.r0; r <= d.r1; r++) for (int c = d.c0; c <= d.c1; c++, o++) store(s, o, cellat(&d.t, r, c), seen, &d);
    } else if (d.mode == MATRIX) {                        /* row keys on the left, column keys on top */
        if (s->nd != 2) die("'table' needs a parameter with two indices");
        for (int r = d.r0 + 1; r <= d.r1; r++) for (int c = d.c0 + 1; c <= d.c1; c++) {
            if (!*cellat(&d.t, r, d.c0)) continue;
            int i = position(s, 0, cellat(&d.t, r, d.c0), &d), j = position(s, 1, cellat(&d.t, d.r0, c), &d);
            store(s, i * sym[s->dim[1]].n + j, cellat(&d.t, r, c), seen, &d);
        }
    } else {                                              /* one column per index, then the value */
        int val = d.c0 + s->nd;
        if (d.mode == HEADER) for (int c = 0; c < d.t.cols; c++) if (!strcmp(cellat(&d.t, 0, c), s->name)) val = c;
        if (val > d.c1) die("'%s': no column with its values (%s)", s->name, d.name);
        for (int r = d.r0; r <= d.r1; r++) {
            if (s->nd && !*cellat(&d.t, r, d.c0)) continue;
            int o = 0;
            for (int k = 0; k < s->nd; k++) o = o * sym[s->dim[k]].n + position(s, k, cellat(&d.t, r, d.c0 + k), &d);
            store(s, o, cellat(&d.t, r, val), seen, &d);
        }
    }
    for (int k = 0; k < s->n; k++) got += seen[k];
    if (got < s->n) fprintf(stderr, "warning: '%s': %d values missing in the data, using 0\n", s->name, s->n - got);
    free(seen);
}

/* ---------- parser (builds a tree) ---------- */
static Node *expr(void);
static Node *node(char op, Node *a, Node *b) {
    Node *n = mem(sizeof *n); n->op = op; n->a = a; n->b = b;
    n->hasvar = (a && a->hasvar) || (b && b->hasvar); return n;
}
static Node *factor(void) {
    if (eat("-")) return node('~', factor(), NULL);
    if (eat("(")) { Node *n = expr(); need(")"); return n; }
    if (isdigit((unsigned char)tok[0])) { Node *n = node('n', NULL, NULL); n->num = number(); return n; }
    if (eat("sum")) {                       /* sum(body for i, j) */
        need("(");
        char *save = p, t[64]; strcpy(t, tok); int l = line, depth = 0;
        while (tok[0] && !(depth == 0 && is("for"))) { if (is("(")) depth++; if (is(")")) depth--; next(); }
        need("for");
        Node *n = node('s', NULL, NULL); int was[4];
        n->nd = indexlist(n->ix);
        char *after = p, at[64]; strcpy(at, tok);
        for (int d = 0; d < n->nd; d++) { was[d] = bound[n->ix[d]]; bound[n->ix[d]] = 1; }
        p = save; strcpy(tok, t); line = l;
        n->a = expr(); n->hasvar = n->a->hasvar;
        if (!is("for")) die("expected 'for' inside sum");
        for (int d = 0; d < n->nd; d++) bound[n->ix[d]] = was[d];
        p = after; strcpy(tok, at); need(")"); return n;
    }
    Sym *s = find(tok); if (!s || s->kind == SET) die("unknown parameter or variable '%s'", tok);
    next();
    Node *n = node(s->kind == VAR ? 'v' : 'p', NULL, NULL); n->s = s; n->hasvar = s->kind == VAR;
    if (s->nd) {
        need("["); n->nd = indexlist(n->ix); need("]");
        if (n->nd != s->nd) die("'%s' needs %d indices", s->name, s->nd);
        for (int d = 0; d < n->nd; d++) {
            if (n->ix[d] != s->dim[d]) die("'%s': wrong index '%s'", s->name, sym[n->ix[d]].name);
            if (!bound[n->ix[d]]) die("index '%s' has no sum or constraint", sym[n->ix[d]].name);
        }
    }
    return n;
}
static Node *term(void) {
    Node *n = factor();
    while (is("*") || is("/")) {
        char op = tok[0]; next(); Node *r = factor();
        if ((op == '*' && n->hasvar && r->hasvar) || (op == '/' && r->hasvar)) die("model is not linear");
        n = node(op, n, r);
    }
    return n;
}
static Node *expr(void) {
    Node *n = term();
    while (is("+") || is("-")) { char op = tok[0]; next(); n = node(op, n, term()); }
    return n;
}

/* ---------- expansion ---------- */
static double *acc, konst; static int *used, nused; static char *mark;
static int offset(Sym *s) { int o = 0; for (int d = 0; d < s->nd; d++) o = o * sym[s->dim[d]].n + cur[s->dim[d]]; return o; }
static double value(Node *n) {
    double t = 0;
    switch (n->op) {
    case 'n': return n->num;
    case 'p': return n->s->val[offset(n->s)];
    case '~': return -value(n->a);
    case '+': return value(n->a) + value(n->b);
    case '-': return value(n->a) - value(n->b);
    case '*': return value(n->a) * value(n->b);
    case '/': t = value(n->b); if (t == 0) die("division by zero"); return value(n->a) / t;
    }
    int total = 1, was[4];
    for (int d = 0; d < n->nd; d++) { total *= sym[n->ix[d]].n; was[d] = cur[n->ix[d]]; }
    for (int k = 0; k < total; k++) {
        for (int d = n->nd - 1, r = k; d >= 0; d--) { cur[n->ix[d]] = r % sym[n->ix[d]].n; r /= sym[n->ix[d]].n; }
        t += value(n->a);
    }
    for (int d = 0; d < n->nd; d++) cur[n->ix[d]] = was[d];
    return t;
}
static void linear(Node *n, double k) {
    if (!n->hasvar) { konst += k * value(n); return; }
    switch (n->op) {
    case 'v': { int c = n->s->base + offset(n->s); if (!mark[c]) { mark[c] = 1; used[nused++] = c; } acc[c] += k; return; }
    case '~': linear(n->a, -k); return;
    case '+': linear(n->a, k); linear(n->b, k); return;
    case '-': linear(n->a, k); linear(n->b, -k); return;
    case '*': if (n->a->hasvar) linear(n->a, k * value(n->b)); else linear(n->b, k * value(n->a)); return;
    case '/': { double d = value(n->b); if (d == 0) die("division by zero"); linear(n->a, k / d); return; }
    }
    int total = 1, was[4];
    for (int d = 0; d < n->nd; d++) { total *= sym[n->ix[d]].n; was[d] = cur[n->ix[d]]; }
    for (int i = 0; i < total; i++) {
        for (int d = n->nd - 1, r = i; d >= 0; d--) { cur[n->ix[d]] = r % sym[n->ix[d]].n; r /= sym[n->ix[d]].n; }
        linear(n->a, k);
    }
    for (int d = 0; d < n->nd; d++) cur[n->ix[d]] = was[d];
}
static void flush(Row *r) {
    r->n = nused; r->col = mem(nused * sizeof(int)); r->v = mem(nused * sizeof(double));
    for (int i = 0; i < nused; i++) { int c = used[i]; r->col[i] = c; r->v[i] = acc[c]; acc[c] = 0; mark[c] = 0; }
    nused = 0; r->rhs = -konst; konst = 0;
}
static void build(void) {
    acc = mem(nvar * sizeof *acc); used = mem(nvar * sizeof *used); mark = mem(nvar);
    for (int c = 0; c < ncon; c++) {
        Con *q = &con[c]; int total = 1;
        for (int d = 0; d < q->nd; d++) total *= sym[q->ix[d]].n;
        for (int i = 0; i < total; i++) {
            for (int d = q->nd - 1, r = i; d >= 0; d--) { cur[q->ix[d]] = r % sym[q->ix[d]].n; r /= sym[q->ix[d]].n; }
            if (nrow == rowcap) { rowcap = rowcap ? rowcap * 2 : 1024; row = realloc(row, rowcap * sizeof *row); if (!row) die("out of memory"); }
            Row *r = &row[nrow++]; size_t len = snprintf(r->name, 64, "%s", q->name); r->rel = q->rel;
            for (int d = 0; d < q->nd && len < 64; d++) len += snprintf(r->name + len, 64 - len, "_%s", sym[q->ix[d]].el[cur[q->ix[d]]]);
            linear(q->l, 1); linear(q->r, -1); flush(r);
        }
    }
}

/* ---------- output ---------- */
static void varname(int c, char *out, size_t size) {
    for (Sym *s = sym; s < sym + nsym; s++) if (s->kind == VAR && c >= s->base && c < s->base + s->n) {
        int e[4], r = c - s->base; size_t len = snprintf(out, size, "%s", s->name);
        for (int d = s->nd - 1; d >= 0; d--) { e[d] = r % sym[s->dim[d]].n; r /= sym[s->dim[d]].n; }
        for (int d = 0; d < s->nd && len < size; d++) len += snprintf(out + len, size - len, "_%s", sym[s->dim[d]].el[e[d]]);
        return;
    }
}
static void terms(FILE *f, Row *r) {
    char n[400];
    for (int i = 0; i < r->n; i++) { varname(r->col[i], n, sizeof n); fprintf(f, " %+.17g %s%s", r->v[i], n, i % 5 == 4 ? "\n" : ""); }
}
static char *isint; static int *neg;
static void writelp(const char *path, Row *o) {
    FILE *f = fopen(path, "w"); if (!f) die("cannot write %s", path);
    fprintf(f, "%s\n obj:", sense > 0 ? "Minimize" : "Maximize"); terms(f, o);
    fprintf(f, "\nSubject To\n");
    for (int i = 0; i < nrow; i++) {
        fprintf(f, " %s:", row[i].name); terms(f, &row[i]);
        fprintf(f, " %s %.17g\n", row[i].rel < 0 ? "<=" : row[i].rel > 0 ? ">=" : "=", row[i].rhs);
    }
    fprintf(f, "Bounds\n");
    for (int c = 0; c < nvar; c++) if (neg[c] >= 0) { char n[400]; varname(c, n, sizeof n); fprintf(f, " %s free\n", n); }
    fprintf(f, "General\n");
    for (int c = 0; c < nvar; c++) if (isint[c]) { char n[400]; varname(c, n, sizeof n); fprintf(f, " %s\n", n); }
    fprintf(f, "End\n"); fclose(f);
}

/* ---------- built-in dense two-phase simplex (small and medium models) ---------- */
static double *T; static int m, width, *basis;
static int *freevar, nfree;
#define A(i,j) T[(size_t)(i) * width + (j)]
/* only the nonzero columns of the pivot row are updated: much faster on sparse models */
static int *nz; static int nzcap;
static void pivot(int r, int c) {
    if (width > nzcap) { nzcap = width; free(nz); nz = mem(nzcap * sizeof *nz); }
    double *restrict pr = &A(r, 0), d = pr[c]; int cnt = 0;
    for (int j = 0; j < width; j++) if (pr[j] != 0) { pr[j] /= d; if (fabs(pr[j]) < 1e-12) pr[j] = 0; else nz[cnt++] = j; }
    for (int i = 0; i <= m; i++) {
        double *restrict row_i = &A(i, 0), k = row_i[c];
        if (i == r || fabs(k) <= 1e-12) continue;
        for (int t = 0; t < cnt; t++) row_i[nz[t]] -= k * pr[nz[t]];
        row_i[c] = 0;
    }
    basis[r] = c;
}
static int iterate(int cols) {
    for (long it = 0;; it++) {
        int c = -1, r = -1; double best = -1e-9, ratio = 0;
        for (int j = 0; j < cols; j++) if (A(m, j) < best) { c = j; if (it > 5000) break; best = A(m, j); }
        if (c < 0) return 1;
        for (int i = 0; i < m; i++) if (A(i, c) > 1e-9) {
            double q = A(i, width - 1) / A(i, c);
            if (r < 0 || q < ratio - 1e-12 || (q <= ratio + 1e-12 && basis[i] < basis[r])) { r = i; ratio = q; }
        }
        if (r < 0) return 0;
        pivot(r, c);
    }
}
static void stop(const char *msg) { fprintf(stderr, "error: %s\n", msg); exit(1); }
static int lp(Row *o, double *x, double *val) {
    m = nrow; int slack = nvar + nfree, art = slack + m; width = art + m + 1;
    if ((double)(m + 1) * width > 5e7) die("model too large for the built-in solver: run 'yoptc model.yopt out.lp' and use HiGHS");
    free(T); free(basis);
    T = mem((size_t)(m + 1) * width * sizeof *T); basis = mem(m * sizeof *basis);
    for (int i = 0; i < m; i++) {
        double sg = row[i].rhs < 0 ? -1 : 1;
        for (int k = 0; k < row[i].n; k++) A(i, row[i].col[k]) = sg * row[i].v[k];
        if (row[i].rel) A(i, slack + i) = sg * (row[i].rel < 0 ? 1 : -1);
        for (int k = 0; k < nfree; k++) A(i, nvar + k) = -A(i, freevar[k]);
        A(i, art + i) = 1; A(i, width - 1) = sg * row[i].rhs; basis[i] = art + i;
    }
    for (int i = 0; i < m; i++) for (int j = 0; j < width; j++) if (j < art || j == width - 1) A(m, j) -= A(i, j);
    iterate(art);
    if (A(m, width - 1) < -1e-7) return 0;
    for (int i = 0; i < m; i++) if (basis[i] >= art)
        for (int j = 0; j < art; j++) if (fabs(A(i, j)) > 1e-9) { pivot(i, j); break; }
    memset(&A(m, 0), 0, width * sizeof *T);
    for (int k = 0; k < o->n; k++) A(m, o->col[k]) = sense * o->v[k];
    for (int i = 0; i < m; i++) { double k = A(m, basis[i]); if (k != 0) for (int j = 0; j < width; j++) A(m, j) -= k * A(i, j); }
    for (int k = 0; k < nfree; k++) A(m, nvar + k) = -A(m, freevar[k]);
    for (int i = 0; i < m; i++) { if (basis[i] < nvar || basis[i] >= slack) continue;
        double k = A(m, basis[i]); if (k != 0) for (int j = 0; j < width; j++) A(m, j) -= k * A(i, j); }
    if (!iterate(art)) stop("the model is unbounded: the objective can grow forever. Is a constraint missing?");
    *val = -sense * A(m, width - 1) - o->rhs;
    memset(x, 0, nvar * sizeof *x);
    for (int i = 0; i < m; i++) if (basis[i] < nvar) x[basis[i]] += A(i, width - 1);
        else if (basis[i] < slack) x[freevar[basis[i] - nvar]] -= A(i, width - 1);
    return 1;
}

/* ---------- branch and bound for integer and binary variables ---------- */
static double *bestx, best; static int found; static long nodes;
static void addbound(int c, int rel, double rhs) {
    if (nrow == rowcap) { rowcap = rowcap ? rowcap * 2 : 1024; row = realloc(row, rowcap * sizeof *row); if (!row) die("out of memory"); }
    Row *r = &row[nrow++]; memset(r, 0, sizeof *r);
    r->n = 1; r->col = mem(sizeof(int)); r->v = mem(sizeof(double));
    r->col[0] = c; r->v[0] = 1; r->rel = rel; r->rhs = rhs; snprintf(r->name, 64, "bound_%d", nrow);
}
static void dropbound(void) { nrow--; free(row[nrow].col); free(row[nrow].v); }
typedef struct { int parent, depth, state; double val; char label[96], sol[96]; } BB;
static BB *bb; static int nbb, bbcap;
enum { BRANCHED, INTEGER, INFEASIBLE, PRUNED };
static void prepare(void) {
    neg = mem(nvar * sizeof *neg); freevar = mem(nvar * sizeof *freevar);
    for (Sym *v = sym; v < sym + nsym; v++) if (v->kind == VAR)
        for (int c = v->base; c < v->base + v->n; c++) {
            neg[c] = -1;
            if (v->lo < 0) { freevar[nfree] = c; neg[c] = nfree++; }     /* x = x+ - x- */
            if (v->lo != 0 && !isinf(v->lo)) addbound(c, 1, v->lo);
            if (!isinf(v->hi)) addbound(c, -1, v->hi);
        }
}
static void branch(Row *o, int parent, const char *label) {
    if (++nodes > 100000) die("node limit reached: export the .lp file and use HiGHS");
    if (nbb == bbcap) { bbcap = bbcap ? bbcap * 2 : 256; bb = realloc(bb, bbcap * sizeof *bb); if (!bb) die("out of memory"); }
    int me = nbb++; bb[me].parent = parent; bb[me].depth = parent < 0 ? 0 : bb[parent].depth + 1;
    snprintf(bb[me].label, 96, "%s", label); bb[me].val = 0; bb[me].state = INFEASIBLE;
    double *x = mem(nvar * sizeof *x), v; int c = -1;
    if (lp(o, x, &v)) {
        bb[me].val = v; bb[me].sol[0] = 0;
        for (int j = 0, k = 0; j < nvar && k < 4; j++) if (isint[j] && fabs(x[j]) > 1e-6) {
            char n[64]; varname(j, n, sizeof n); size_t len = strlen(bb[me].sol);
            if (k++ == 3) snprintf(bb[me].sol + len, 96 - len, "...");
            else snprintf(bb[me].sol + len, 96 - len, "%s=%.4g ", n, x[j]);
        }
        if (found && sense * v >= sense * best - 1e-9) bb[me].state = PRUNED;
        else {
            for (int j = 0; j < nvar && c < 0; j++) if (isint[j] && fabs(x[j] - floor(x[j] + 0.11)) > 1e-6) c = j;
            if (c < 0) { bb[me].state = INTEGER; found = 1; best = v; for (int j = 0; j < nvar; j++) bestx[j] = fabs(x[j]) < 1e-9 ? 0.0 : x[j]; }
            else {
                char n[64], l[96]; bb[me].state = BRANCHED; varname(c, n, sizeof n);
                snprintf(l, 96, "%s <= %g", n, floor(x[c])); addbound(c, -1, floor(x[c])); branch(o, me, l); dropbound();
                snprintf(l, 96, "%s >= %g", n, ceil(x[c])); addbound(c, 1, ceil(x[c])); branch(o, me, l); dropbound();
            }
        }
    }
    free(x);
}

#ifdef USE_HIGHS
/* ---------- external solver: HiGHS (MIT), used unless the B&B tree is requested ---------- */
#include <interfaces/highs_c_api.h>
static void highs_solve(Row *o) {
    HighsInt nnz = 0; for (int i = 0; i < nrow; i++) nnz += row[i].n;
    double *cost = mem(nvar * sizeof *cost), *lo = mem(nvar * sizeof *lo), *up = mem(nvar * sizeof *up);
    double *rlo = mem(nrow * sizeof *rlo), *rup = mem(nrow * sizeof *rup), *val = mem(nnz * sizeof *val);
    HighsInt *start = mem((nrow + 1) * sizeof *start), *index = mem(nnz * sizeof *index), *type = mem(nvar * sizeof *type);
    void *h = Highs_create(); if (!h) die("cannot start HiGHS");
    Highs_setBoolOptionValue(h, "output_flag", 0);
    Highs_setDoubleOptionValue(h, "mip_rel_gap", 0.0);
    double inf = Highs_getInfinity(h);
    for (int c = 0; c < nvar; c++) { lo[c] = neg[c] >= 0 ? -inf : 0; up[c] = inf; type[c] = isint[c] ? 1 : 0; }
    for (int k = 0; k < o->n; k++) cost[o->col[k]] = o->v[k];
    for (int i = 0, z = 0; i < nrow; i++) {
        start[i] = z;
        for (int k = 0; k < row[i].n; k++, z++) { index[z] = row[i].col[k]; val[z] = row[i].v[k]; }
        rlo[i] = row[i].rel < 0 ? -inf : row[i].rhs;
        rup[i] = row[i].rel > 0 ? inf : row[i].rhs;
    }
    if (Highs_passMip(h, nvar, nrow, nnz, 2 /* row-wise */, sense > 0 ? 1 : -1, -o->rhs,
                      cost, lo, up, rlo, rup, start, index, val, type) == -1) die("HiGHS rejected the model");
    Highs_run(h);
    HighsInt status = Highs_getModelStatus(h);
    if (status == 8) stop("the model is infeasible: no point satisfies all the constraints");
    if (status == 9 || status == 10) stop("the model is unbounded or infeasible");
    if (status != 7) stop("HiGHS could not solve the model to optimality");
    Highs_getSolution(h, bestx, NULL, NULL, NULL);
    for (int c = 0; c < nvar; c++) { if (isint[c]) bestx[c] = round(bestx[c]); if (fabs(bestx[c]) < 1e-9) bestx[c] = 0; }
    best = Highs_getObjectiveValue(h); found = 1;
    Highs_destroy(h);
    free(cost); free(lo); free(up); free(rlo); free(rup); free(val); free(start); free(index); free(type);
}
#endif

/* ---------- branch and bound tree as SVG (tidy layout, textbook style) ---------- */
typedef struct { int n; double *l, *r; } Shape;       /* left and right outline by depth */
static int (*kid)[2]; static double *rel;
static Shape layout(int i) {
    Shape s = { 1, mem(sizeof(double)), mem(sizeof(double)) };
    if (!kid[i][0]) return s;
    Shape a = layout(kid[i][0]), b = layout(kid[i][1]);
    double gap = 0; int common = a.n < b.n ? a.n : b.n, deep = a.n > b.n ? a.n : b.n;
    for (int d = 0; d < common; d++) if (a.r[d] - b.l[d] + 2 > gap) gap = a.r[d] - b.l[d] + 2;
    rel[kid[i][0]] = -gap / 2; rel[kid[i][1]] = gap / 2;
    s.n = deep + 1; s.l = realloc(s.l, s.n * sizeof(double)); s.r = realloc(s.r, s.n * sizeof(double));
    for (int d = 0; d < deep; d++) {
        s.l[d + 1] = d < a.n ? a.l[d] - gap / 2 : b.l[d] + gap / 2;
        s.r[d + 1] = d < b.n ? b.r[d] + gap / 2 : a.r[d] - gap / 2;
    }
    free(a.l); free(a.r); free(b.l); free(b.r); return s;
}
static void xml(FILE *f, const char *t, int n) {
    for (int i = 0; i < n && t[i]; i++)
        if (t[i] == '<') fputs("&#8804;", f); else if (t[i] == '>') fputs("&#8805;", f); else fputc(t[i], f);
}
static void edgelabel(FILE *f, const char *t) {          /* x_1 <= 0  ->  x with subscript 1 */
    const char *sp = strchr(t, ' '), *us = strchr(t, '_');
    if (!us || us > sp) us = sp;
    fputs("<tspan font-style='italic'>", f); xml(f, t, (int)(us - t)); fputs("</tspan>", f);
    if (us != sp) { fputs("<tspan font-size='15' dy='5'>", f); xml(f, us + 1, (int)(sp - us - 1)); fputs("</tspan><tspan dy='-5'>", f); }
    else fputs("<tspan>", f);
    fputc(' ', f); if (sp[1] == '<') fputs("&#8804; ", f); else fputs("&#8805; ", f);
    fputs(sp + 4, f); fputs("</tspan>", f);
}
/* approximate width in pixels, so left labels do not depend on text-anchor support */
static double labelwidth(const char *t) {
    const char *sp = strchr(t, ' '), *us = strchr(t, '_');
    if (!us || us > sp) us = sp;
    return 12.0 * (us - t) + (us != sp ? 9.5 * (sp - us - 1) : 0) + 16 + 12.5 * (strlen(sp + 4) + 1);
}
static void writetree(const char *path) {
    if (nbb > 500) { printf("tree not drawn: %d nodes (limit 500)\n", nbb); return; }
    kid = mem(nbb * sizeof *kid); rel = mem(nbb * sizeof *rel);
    for (int i = 1; i < nbb; i++) kid[bb[i].parent][kid[bb[i].parent][0] ? 1 : 0] = i;
    int *order = mem(nbb * sizeof *order), *num = mem(nbb * sizeof *num), tail = 1, opt = -1;
    for (int h = 0; h < tail; h++) {                        /* number the nodes level by level */
        int i = order[h]; num[i] = h;
        if (kid[i][0]) { order[tail++] = kid[i][0]; order[tail++] = kid[i][1]; }
    }
    Shape sh = layout(0); double *px = mem(nbb * sizeof *px), lo = 0, hi = 0; int depth = 0;
    for (int i = 0; i < nbb; i++) {                         /* parents come before children */
        if (i) px[i] = px[bb[i].parent] + 150 * rel[i];
        if (px[i] < lo) lo = px[i];
        if (px[i] > hi) hi = px[i];
        if (bb[i].depth > depth) depth = bb[i].depth;
        if (bb[i].state == INTEGER) opt = i;                /* the last incumbent is optimal */
    }
    FILE *f = fopen(path, "w"); if (!f) die("cannot write %s", path);
    double w = hi - lo + 440, h = 170 * depth + 130;
    fprintf(f, "<svg xmlns='http://www.w3.org/2000/svg' width='%g' height='%g' viewBox='0 0 %g %g' font-family='DejaVu Serif, Cambria, Times New Roman, serif' font-size='20'>\n<rect width='100%%' height='100%%' fill='white'/>\n", w, h, w, h);
    for (int i = 1; i < nbb; i++) {
        int q = bb[i].parent, left = kid[q][0] == i;
        double x1 = px[q] - lo + 220, y1 = 170 * bb[q].depth + 50, x2 = px[i] - lo + 220, y2 = y1 + 170;
        fprintf(f, "<line x1='%g' y1='%g' x2='%g' y2='%g' stroke='black' stroke-width='2.5'/>\n<text x='%g' y='%g' text-anchor='start'>", x1, y1, x2, y2, (x1 + x2) / 2 + (left ? -20 - labelwidth(bb[i].label) : 14), (y1 + y2) / 2);
        edgelabel(f, bb[i].label); fputs("</text>\n", f);
    }
    for (int i = 0; i < nbb; i++) {
        double x = px[i] - lo + 220, y = 170 * bb[i].depth + 50;
        int left = i && kid[bb[i].parent][0] == i; double tx = x + (left ? -38 : 38); const char *an = left ? "end" : "start";
        fprintf(f, "<circle cx='%g' cy='%g' r='30' fill='%s' stroke='black' stroke-width='2.5'/>\n", x, y, i == opt ? "#bbf7d0" : "white");
        fprintf(f, "<text x='%g' y='%g' text-anchor='middle' font-size='26'><tspan font-style='italic'>P</tspan><tspan font-size='17' dy='6'>%d</tspan></text>\n", x, y + 7, num[i]);
        if (bb[i].state == INFEASIBLE) fprintf(f, "<text x='%g' y='%g' text-anchor='%s' font-size='15' fill='#b91c1c'>infeasible</text>\n", tx, y + 5, an);
        else {
            fprintf(f, "<text x='%g' y='%g' text-anchor='%s' font-size='15' fill='#1d4ed8'>z = %.6g%s</text>\n", tx, y - 6, an, bb[i].val, i == opt ? " (optimal)" : bb[i].state == PRUNED ? " (pruned)" : bb[i].state == INTEGER ? " (integer)" : "");
            fprintf(f, "<text x='%g' y='%g' text-anchor='%s' font-size='13' fill='#444'>", tx, y + 14, an); xml(f, bb[i].sol, 96); fputs("</text>\n", f);
        }
    }
    fputs("</svg>\n", f); fclose(f);
    free(px); free(order); free(num); free(kid); free(rel); free(sh.l); free(sh.r);
    printf("branch and bound tree (%d nodes) saved to %s\n", nbb, path);
}

/* ---------- sensitivity analysis (LP, or LP relaxation of a MIP) ---------- */
static void range(const char *what, double c, double lo, double hi, int es) {
    char a[48], b[48];
    if (isinf(lo)) strcpy(a, es ? "sin limite" : "no limit"); else snprintf(a, 48, "%.6g", c + lo);
    if (isinf(hi)) strcpy(b, es ? "sin limite" : "no limit"); else snprintf(b, 48, "%.6g", c + hi);
    printf("     %s %.6g | %s: %s | %s: %s\n", what, c, es ? "minimo" : "lowest", a, es ? "maximo" : "highest", b);
}
static void sensitivity(Row *o, int es) {
    #define T_(en, sp) (es ? (sp) : (en))
    double *x = mem(nvar * sizeof *x), *c = mem(nvar * sizeof *c), v, top = 0; int key = -1, mip = 0;
    if (!lp(o, x, &v)) stop("the model is infeasible: no point satisfies all the constraints");
    for (int k = 0; k < o->n; k++) c[o->col[k]] = o->v[k];
    for (int j = 0; j < nvar; j++) mip |= isint[j];
    int art = nvar + nfree + m;
    printf("\n================ %s ================\n", T_("SENSITIVITY ANALYSIS", "ANALISIS DE SENSIBILIDAD"));
    printf("%s z = %.10g\n", T_("Best value:", "Mejor valor:"), v);
    if (mip) printf("%s\n", T_("NOTE: this analysis allows fractions (LP relaxation). It does not describe the integer solution exactly.",
                                "OJO: este analisis permite fracciones (relajacion lineal). No describe exactamente la solucion entera."));
    printf("\n1) %s\n", T_("DECISIONS (variables)", "DECISIONES (variables)"));
    for (int j = 0; j < nvar; j++) {
        char n[400]; varname(j, n, sizeof n);
        int other = neg[j] < 0 ? -1 : nvar + neg[j], r = -1, flip = 0;
        for (int i = 0; i < m; i++) { if (basis[i] == j) r = i; else if (basis[i] == other) { r = i; flip = 1; } }
        double lo = -INFINITY, hi = INFINITY;
        if (r < 0) { lo = -A(m, j); if (other >= 0) hi = A(m, other); }
        else {
            for (int k = 0; k < art; k++) {
                if (k == j || k == other || fabs(A(r, k)) < 1e-9) continue;
                double q = A(m, k) / A(r, k);
                if (A(r, k) > 0) { if (q < hi) hi = q; } else if (q > lo) lo = q;
            }
            if (flip) { double t = lo; lo = -hi; hi = -t; }
        }
        if (sense < 0) { double t = lo; lo = -hi; hi = -t; }
        double rc = sense * A(m, j) + 0.0;
        printf("\n   %s = %.6g\n", n, x[j] + 0.0);
        if (fabs(x[j]) > 1e-9) printf("     %s\n", T_("It is part of the plan.", "Forma parte del plan."));
        else if (fabs(rc) > 1e-9) printf("     %s %+.6g (%s)\n", T_("Not used. Forcing 1 unit would change z by", "No se usa. Obligar 1 unidad cambiaria z en"), rc, T_("reduced cost", "costo reducido"));
        else printf("     %s\n", T_("Not used, but it could be without changing z.", "No se usa, pero podria usarse sin cambiar z."));
        printf("     %s\n", T_("The plan stays optimal while its objective coefficient is in this range:", "El plan sigue siendo optimo mientras su coeficiente en el objetivo este en este rango:"));
        range(T_("now", "actual"), c[j], lo, hi, es);
    }
    printf("\n2) %s\n", T_("LIMITS (constraints)", "LIMITES (restricciones)"));
    for (int i = 0; i < m; i++) {
        double sg = row[i].rhs < 0 ? -1 : 1, lo = -INFINITY, hi = INFINITY, lhs = 0;
        for (int k = 0; k < row[i].n; k++) lhs += row[i].v[k] * x[row[i].col[k]];
        for (int r = 0; r < m; r++) {
            double d = sg * A(r, art + i);
            if (fabs(d) < 1e-9) continue;
            double q = -A(r, width - 1) / d;
            if (d > 0) { if (q > lo) lo = q; } else if (q < hi) hi = q;
        }
        double gap = fabs(row[i].rhs - lhs), price = -sense * sg * A(m, art + i) + 0.0;
        printf("\n   %s:  %.6g %s %.6g\n", row[i].name, lhs + 0.0, row[i].rel < 0 ? "<=" : row[i].rel > 0 ? ">=" : "=", row[i].rhs);
        if (gap > 1e-7) printf("     %s %.6g. %s\n", row[i].rel < 0 ? T_("NOT TIGHT. Unused amount:", "NO ES CRITICA. Sobra:") : T_("NOT TIGHT. Above the minimum by:", "NO ES CRITICA. Se supera el minimo en:"), gap,
                               T_("A small change in this limit does not change z.", "Un cambio pequeno en este limite no cambia z."));
        else printf("     %s %+.6g (%s)\n", T_("TIGHT. For each extra unit on the right-hand side, z changes by", "CRITICA. Por cada unidad que aumente el lado derecho, z cambia en"), price, T_("shadow price", "precio sombra"));
        printf("     %s\n", T_("This price holds while the right-hand side is in this range:", "Este precio vale mientras el lado derecho este en este rango:"));
        range(T_("now", "actual"), row[i].rhs, lo, hi, es);
        if (fabs(price) > top) { top = fabs(price); key = i; }
    }
    if (key >= 0) printf("\n3) %s %s (%s %.6g).\n", T_("SUMMARY: the limit with the largest effect per unit is", "RESUMEN: el limite con mayor efecto por unidad es"), row[key].name, T_("shadow price", "precio sombra"), -sense * (row[key].rhs < 0 ? -1 : 1) * A(m, art + key));
    free(x); free(c);
}

#ifdef USE_HIGHS
#define BANNER "Yopt compiler 0.11 (HiGHS) - created by Yerson"
#else
#define BANNER "Yopt compiler 0.11 - created by Yerson"
#endif
static const char *HELP =
    "usage: yoptc model.yopt [out.lp]\n       yoptc --version | --help\n\n"
    "statements: set, scalar, param, table, var, minimize, maximize, st,\n"
    "            solve, show, display, print, export, sensitivity, sensibilidad, tree, graph\n";
typedef struct { int kind; Sym *s; char *text; } Act;
static Act act[256]; static int nact;
static char *quoted(void) {
    if (tok[0] != '"') die("expected text between double quotes");
    char *e = p; while (*e && *e != '"' && *e != '\n') e++;
    if (*e != '"') die("missing closing quote");
    char *t = mem(e - p + 1); memcpy(t, p, e - p); p = e + 1; next(); return t;
}
static void display(Sym *s) {
    if (s->kind == SET) { printf("%s =", s->name); for (int i = 0; i < s->n; i++) printf(" %s", s->el[i]); putchar('\n'); return; }
    for (int k = 0; k < s->n; k++) {
        int e[4], r = k;
        for (int d = s->nd - 1; d >= 0; d--) { e[d] = r % sym[s->dim[d]].n; r /= sym[s->dim[d]].n; }
        printf("%s", s->name);
        for (int d = 0; d < s->nd; d++) printf("%s%s", d ? ", " : "[", sym[s->dim[d]].el[e[d]]);
        printf("%s = %.10g\n", s->nd ? "]" : "", (s->kind == VAR ? bestx[s->base + k] : s->val[k]) + 0.0);
    }
}

/* ---------- graphical method (two variables) ---------- */
typedef struct { double a, b, r; int rel; } Line;
static int meet(Line p, Line q, double *x, double *y) {
    double d = p.a * q.b - q.a * p.b; if (fabs(d) < 1e-12) return 0;
    *x = (p.r * q.b - q.r * p.b) / d; *y = (p.a * q.r - q.a * p.r) / d; return 1;
}
static int inside(const Line *l, int n, double x, double y) {
    for (int i = 0; i < n; i++) {
        double v = l[i].a * x + l[i].b * y - l[i].r, e = 1e-7 * (1 + fabs(l[i].r));
        if ((l[i].rel <= 0 && v > e) || (l[i].rel >= 0 && v < -e)) return 0;
    }
    return 1;
}
static void graph(const char *path, Row *o) {
    if (nvar != 2) { printf("graph not drawn: it needs exactly 2 variables (this model has %d)\n", nvar); return; }
    Line *l = mem((nrow + 6) * sizeof *l); int n = 0;
    for (int i = 0; i < nrow; i++) {
        Line q = { 0, 0, row[i].rhs, row[i].rel };
        for (int k = 0; k < row[i].n; k++) if (row[i].col[k]) q.b += row[i].v[k]; else q.a += row[i].v[k];
        if (q.a != 0 || q.b != 0) l[n++] = q;
    }
    int shown = n;
    if (neg[0] < 0) l[n++] = (Line){ 1, 0, 0, 1 };
    if (neg[1] < 0) l[n++] = (Line){ 0, 1, 0, 1 };
    double x0 = 0, y0 = 0, x1 = fmax(bestx[0], 1), y1 = fmax(bestx[1], 1), x, y;
    for (int i = 0; i < n; i++) for (int j = i + 1; j < n; j++) if (meet(l[i], l[j], &x, &y) && inside(l, n, x, y)) {
        x0 = fmin(x0, x); y0 = fmin(y0, y); x1 = fmax(x1, x); y1 = fmax(y1, y);
    }
    x0 = fmin(x0, bestx[0]); y0 = fmin(y0, bestx[1]); x1 += (x1 - x0) * 0.25; y1 += (y1 - y0) * 0.25;
    int real = n;
    l[n++] = (Line){ 1, 0, x0, 1 }; l[n++] = (Line){ 1, 0, x1, -1 }; l[n++] = (Line){ 0, 1, y0, 1 }; l[n++] = (Line){ 0, 1, y1, -1 };
    double *px = mem((size_t)n * n * sizeof *px), *py = mem((size_t)n * n * sizeof *py), cx = 0, cy = 0; int np = 0;
    for (int i = 0; i < n; i++) for (int j = i + 1; j < n; j++) if (meet(l[i], l[j], &x, &y) && inside(l, n, x, y)) {
        int dup = 0; for (int k = 0; k < np; k++) if (fabs(px[k] - x) < 1e-6 && fabs(py[k] - y) < 1e-6) dup = 1;
        if (!dup) { px[np] = x; py[np] = y; np++; cx += x; cy += y; }
    }
    if (np) { cx /= np; cy /= np; }
    for (int i = 1; i < np; i++) for (int j = i; j > 0 && atan2(py[j] - cy, px[j] - cx) < atan2(py[j-1] - cy, px[j-1] - cx); j--) {
        double t = px[j]; px[j] = px[j-1]; px[j-1] = t; t = py[j]; py[j] = py[j-1]; py[j-1] = t;
    }
    #define SX(v) (60 + 520 * ((v) - x0) / (x1 - x0))
    #define SY(v) (460 - 420 * ((v) - y0) / (y1 - y0))
    FILE *f = fopen(path, "w"); if (!f) die("cannot write %s", path);
    fprintf(f, "<svg xmlns='http://www.w3.org/2000/svg' width='800' height='500' font-family='DejaVu Sans, Arial, sans-serif' font-size='12'>\n<rect width='800' height='500' fill='white'/>\n<polygon fill='#bfdbfe' stroke='#1d4ed8' stroke-width='2' points='");
    for (int i = 0; i < np; i++) fprintf(f, "%g,%g ", SX(px[i]), SY(py[i]));
    fprintf(f, "'/>\n<path stroke='black' fill='none' d='M%g 30V460 M50 %gH590'/>\n", SX(0), SY(0));
    char nx[400], ny[400]; varname(0, nx, sizeof nx); varname(1, ny, sizeof ny);
    fprintf(f, "<text x='590' y='%g'>%s</text>\n<text x='%g' y='22'>%s</text>\n", SY(0) + 18, nx, SX(0) - 10, ny);
    const char *color[] = { "#b91c1c", "#15803d", "#7e22ce", "#c2410c", "#0f766e", "#a16207" };
    double c0 = 0, c1 = 0; for (int k = 0; k < o->n; k++) if (o->col[k]) c1 = o->v[k]; else c0 = o->v[k];
    for (int i = 0; i <= shown; i++) {          /* the last one is the objective line */
        Line q = i < shown ? l[i] : (Line){ c0, c1, c0 * bestx[0] + c1 * bestx[1], 0 };
        double ex[8], ey[8]; int e = 0;
        for (int j = real; j < n; j++) if (meet(q, l[j], &x, &y) && x >= x0 - 1e-7 && x <= x1 + 1e-7 && y >= y0 - 1e-7 && y <= y1 + 1e-7 && e < 8) { ex[e] = x; ey[e] = y; e++; }
        int far = 0; for (int k = 1; k < e; k++) if (hypot(ex[k] - ex[0], ey[k] - ey[0]) > hypot(ex[far] - ex[0], ey[far] - ey[0])) far = k;
        if (!far) continue;
        const char *col = i < shown ? color[i % 6] : "black";
        fprintf(f, "<line x1='%g' y1='%g' x2='%g' y2='%g' stroke='%s' stroke-width='1.5'%s/>\n", SX(ex[0]), SY(ey[0]), SX(ex[far]), SY(ey[far]), col, i < shown ? "" : " stroke-dasharray='8 5'");
        if (i < 14) fprintf(f, "<text x='610' y='%d' fill='%s'>%.4g %s %+.4g %s %s %.6g</text>\n", 60 + 22 * i, col, q.a, nx, q.b, ny, i == shown ? "=" : q.rel < 0 ? "&#8804;" : q.rel > 0 ? "&#8805;" : "=", q.r);
    }
    for (int i = 0; i < np; i++) fprintf(f, "<circle cx='%g' cy='%g' r='3'/>\n<text x='%g' y='%g'>(%.4g, %.4g)</text>\n", SX(px[i]), SY(py[i]), SX(px[i]) + 6, SY(py[i]) - 6, px[i] + 0.0, py[i] + 0.0);
    fprintf(f, "<circle cx='%g' cy='%g' r='7' fill='#22c55e' stroke='black'/>\n<text x='60' y='490' font-size='14'>Optimum: %s = %.6g, %s = %.6g, z = %.6g</text>\n</svg>\n", SX(bestx[0]), SY(bestx[1]), nx, bestx[0], ny, bestx[1], best);
    fclose(f); free(l); free(px); free(py);
    printf("graph saved to %s\n", path);
}

/* ---------- statements ---------- */
int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "%s\n%s", BANNER, HELP); return 1; }
    if (!strcmp(argv[1], "--version")) { puts(BANNER); return 0; }
    if (!strcmp(argv[1], "--help")) { printf("%s\n%s", BANNER, HELP); return 0; }
    FILE *f = fopen(argv[1], "rb"); if (!f) { perror(argv[1]); return 1; }
    fseek(f, 0, SEEK_END); long size = ftell(f); rewind(f);
    model_path = argv[1];
    char *src = mem(size + 1); if (fread(src, 1, size, f) != (size_t)size) die("read failed");
    fclose(f); p = src; next();
    int dosolve = 0;
    while (tok[0]) {
        if (eat("\n")) continue;
        if (eat("set")) {
            Sym *s = newsym(SET); s->n = 0; int cap = 0;
            if (is("from")) loadset(s);
            else { need("="); do {
                if (s->n == cap) { cap = cap ? cap * 2 : 8; s->el = realloc(s->el, cap * 64); if (!s->el) die("out of memory"); }
                if (!isalnum((unsigned char)tok[0])) die("bad set element '%s'", tok);
                strcpy(s->el[s->n++], tok); next();
            } while (eat(",")); }
        } else if (eat("param")) {
            Sym *s = newsym(PAR); dims(s); s->val = mem(s->n * sizeof(double));
            if (is("from")) { loadparam(s); eol(); continue; }
            need("=");
            for (int i = 0; i < s->n; i++) { if (i) need(","); s->val[i] = number(); }
        } else if (eat("table")) {
            Sym *s = newsym(PAR); dims(s); need(":"); eol();
            if (s->nd != 2) die("a table needs two indices");
            Sym *r = &sym[s->dim[0]], *c = &sym[s->dim[1]];
            s->val = mem(s->n * sizeof(double)); int *col = mem(c->n * sizeof(int));
            for (int j = 0; j < c->n; j++) { for (col[j] = 0; col[j] < c->n && strcmp(c->el[col[j]], tok); col[j]++); if (col[j] == c->n) die("unknown column '%s'", tok); next(); }
            eol();
            while (!eat("end")) {
                if (eat("\n")) continue;
                int i = 0; while (i < r->n && strcmp(r->el[i], tok)) i++;
                if (i == r->n) die("unknown row '%s'", tok);
                next(); for (int j = 0; j < c->n; j++) s->val[i * c->n + col[j]] = number();
                eol();
            }
        } else if (eat("var")) {
            Sym *s = newsym(VAR); dims(s); s->lo = 0; s->hi = INFINITY;
            while (tok[0] && !is("\n")) {
                if (eat(">=")) s->lo = number();
                else if (eat("<=")) s->hi = number();
                else if (eat("free")) s->lo = -INFINITY;
                else if (eat("integer")) s->type = 1;
                else if (eat("binary")) { s->type = 2; s->lo = 0; s->hi = 1; }
                else die("after a variable use: >= n, <= n, free, integer or binary");
            }
            if (s->lo > s->hi) die("'%s': lower bound is greater than upper bound", s->name);
            s->base = nvar; nvar += s->n;
        } else if (is("minimize") || is("maximize")) {
            sense = is("minimize") ? 1 : -1; next(); need(":"); obj = expr();
        } else if (eat("st")) {
            if (ncon == 512) die("too many constraints");
            Con *q = &con[ncon++]; strcpy(q->name, tok); next();
            if (eat("[")) { q->nd = indexlist(q->ix); need("]"); }
            need(":"); for (int d = 0; d < q->nd; d++) bound[q->ix[d]] = 1;
            q->l = expr(); q->rel = is("<=") ? -1 : is(">=") ? 1 : 0;
            if (!q->rel && !is("==")) die("expected <=, >= or ==");
            next(); q->r = expr();
            for (int d = 0; d < q->nd; d++) bound[q->ix[d]] = 0;
        } else if (eat("scalar")) {
            Sym *v = newsym(PAR); v->val = mem(sizeof(double));
            if (is("from")) loadparam(v); else { need("="); v->val[0] = number(); }
        } else if (is("solve") || is("show") || is("display") || is("print") || is("export") || is("sensitivity") || is("tree") || is("graph") || is("sensibilidad")) {
            if (nact == 256) die("too many output commands");
            Act *c = &act[nact++];
            if (eat("solve")) { c->kind = 0; dosolve = 1; }
            else if (eat("print")) { c->kind = 3; c->text = quoted(); }
            else if (eat("export")) { c->kind = 4; c->text = quoted(); }
            else if (eat("sensitivity")) c->kind = 5;
            else if (eat("sensibilidad")) c->kind = 8;
            else if (eat("graph")) { c->kind = 7; if (!dosolve) die("use 'graph' after 'solve'"); c->text = quoted(); }
            else if (eat("tree")) { c->kind = 6; if (!dosolve) die("use 'tree' after 'solve'"); c->text = quoted(); }
            else {
                c->kind = eat("show") ? 1 : (next(), 2);
                c->s = find(tok); if (!c->s || (c->kind == 1 && c->s->kind != VAR)) die("cannot show '%s'", tok);
                if (c->s->kind == VAR && !dosolve) die("'%s' has no value before solve", tok);
                next();
            }
        }
        else die("unknown statement '%s'", tok);
        eol();
    }
    if (!obj) die("missing minimize or maximize");
    build();
    Row o = {0}; linear(obj, 1); flush(&o);
    isint = mem(nvar); bestx = mem(nvar * sizeof *bestx);
    for (Sym *v = sym; v < sym + nsym; v++) if (v->kind == VAR && v->type)
        for (int k = 0; k < v->n; k++) { isint[v->base + k] = 1; }
    prepare();
    if (argc > 2) { writelp(argv[2], &o); printf("%s: %d variables, %d constraints\n", argv[2], nvar, nrow); return 0; }
    for (int a = 0; a < nact; a++) {
        Act *c = &act[a];
        if (c->kind == 0) {
            found = 0; nodes = 0; nbb = 0;
#ifdef USE_HIGHS
            int want_tree = 0; for (int k = 0; k < nact; k++) if (act[k].kind == 6) want_tree = 1;
            if (!want_tree) highs_solve(&o); else
#endif
            branch(&o, -1, "");
            if (!found) stop("the model is infeasible: no point satisfies all the constraints");
            printf("Optimal objective: %.10g\n", best);
        } else if (c->kind == 1) {
            for (int j = c->s->base; j < c->s->base + c->s->n; j++)
                if (fabs(bestx[j]) > 1e-9) { char n[400]; varname(j, n, sizeof n); printf("  %s = %.10g\n", n, bestx[j]); }
        } else if (c->kind == 2) display(c->s);
        else if (c->kind == 3) puts(c->text);
        else if (c->kind == 4) writelp(c->text, &o);
        else if (c->kind == 5) sensitivity(&o, 0);
        else if (c->kind == 8) sensitivity(&o, 1);
        else if (c->kind == 7) graph(c->text, &o);
        else writetree(c->text);
    }
    return 0;
}
