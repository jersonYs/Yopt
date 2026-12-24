# Yopt

A small, open source algebraic modeling language with its own compiler written in C, created by Yerson.
**Status: alpha (0.11).**

## Build and run
    make
    make test
    ./yoptc examples/transport.yopt           # solve
    ./yoptc examples/transport.yopt out.lp    # export for HiGHS or another solver

## Language
| Statement | Example |
|---|---|
| Set | `set i = seattle, sandiego` |
| Parameter | `param a[i] = 350, 600` |
| 2D table | `table c[i, j]:` ... `end` |
| Variable | `var x[i, j] >= 0`, `var y[k] integer`, `var z binary` |
| Objective | `minimize: sum(c[i, j] * x[i, j] for i, j)` |
| Constraint | `st supply[i]: sum(x[i, j] for j) <= a[i]` |
| Run | `solve`, `show x` |
| Constant | `scalar lumber = 45` |
| Output | `display x`, `print "text"`, `export "m.lp"` |
| Analysis | `sensitivity`, `tree "tree.svg"` (after `solve`) |
| Bounds | `var x free`, `var y >= -5 <= 10` |
| Graphical method | `graph "g.svg"` (two variables, after `solve`) |
| Explained in Spanish | `sensibilidad` |
| Help | `yoptc --help`, `yoptc --version` |

One statement per line. `#` starts a comment.

## Current limits
- Linear and mixed-integer models only; variables are nonnegative unless declared `free` or with bounds.
- The built-in solver (dense simplex and basic branch and bound) is meant for small models.
- No conditions, loops or nonlinear functions yet.

## Roadmap
HiGHS integration, filters, CSV input, nonlinear models (Ipopt).

## License
MIT

## Data from CSV, Excel and SQLite
    set i from "data.csv"
    param a[i] from "data.xlsx:plants"
    param c[i, j] from "data.db" query "select i, j, c from costs"

The first row (or the query) gives column names. Parameters use one column per index, then the value
(the column named like the parameter, otherwise the next one). Paths are relative to the model file.

Third party: SQLite (public domain) and zlib.

### Exact cell positions (Excel and CSV)
    set i from "f.xlsx" range "Sheet!A4:A5"            # elements
    param a[i] from "f.xlsx" range "Sheet!A4:B5"       # key columns, then value
    param b[j] from "f.xlsx" values "Sheet!B9:D9"      # numbers only, in set order
    param c[i, j] from "f.xlsx" table "Sheet!A12:D14"  # row keys left, column keys on top
    scalar m from "f.xlsx" values "Sheet!B16"
