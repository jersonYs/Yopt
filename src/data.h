/* A table loaded from CSV, Excel (.xlsx) or SQLite. Row 0 holds the column names. */
typedef struct { int rows, cols; char ***cell; } Table;
/* returns NULL on success, otherwise an error message */
const char *load_table(const char *source, const char *query, Table *t);
