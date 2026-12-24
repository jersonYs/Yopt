# Yopt

An algebraic modeling language for **linear and mixed-integer (MIP) optimization**, with its own compiler and solver written in C. Created by Yerson.

**Version 0.11 (alpha).** [Downloads](https://github.com/jersonYs/Yopt/releases/latest)

Write a problem almost as you would in math. Yopt solves it, explains its sensitivity and draws the branch and bound tree.

## Contents
1. [Installation](#installation)
2. [Your first model](#your-first-model)
3. [Usage](#usage)
4. [The language](#the-language)
5. [Data from CSV, Excel and SQLite](#data-from-csv-excel-and-sqlite)
6. [Analysis and graphics](#analysis-and-graphics)
7. [HiGHS solver (optional)](#highs-solver-optional)
8. [Troubleshooting](#troubleshooting)
9. [Limits](#limits)

## Installation

### Windows (64-bit)
1. Download [yopt-setup-windows.exe](https://github.com/jersonYs/Yopt/releases/latest/download/yopt-setup-windows.exe) and open it.
2. If SmartScreen appears (the installer is not signed), choose **More info → Run anyway**.
3. Accept the license and install.
4. Open a **new** terminal and run `yoptc --version`.

The examples are installed in `%LOCALAPPDATA%\Programs\Yopt\examples`.

### Ubuntu and Debian (64-bit)
Download [yopt-linux-amd64.deb](https://github.com/jersonYs/Yopt/releases/latest/download/yopt-linux-amd64.deb) and, in that folder, run:

    sudo apt install ./yopt-linux-amd64.deb

### Fedora (from source)

    sudo dnf install git gcc make zlib-devel
    git clone https://github.com/jersonYs/Yopt.git
    cd Yopt
    make
    make test
    sudo install -m 755 yoptc /usr/local/bin/

On other distributions, install `git`, `gcc`, `make` and the zlib development files, then continue from `git clone`.

### Uninstall
- Windows: **Settings → Apps**, or run `uninstall.exe` in the installation folder.
- Ubuntu/Debian: `sudo apt remove yopt`
- Built from source: `sudo rm /usr/local/bin/yoptc`

## Your first model
A workshop wants to know how much furniture to make for the highest profit. Save this as `workshop.yopt`:

```
# Furniture workshop
set p = tables, chairs, shelves
param profit[p] = 70, 40, 55
param wood[p] = 9, 4, 7
param hours[p] = 5, 4, 3
var x[p] integer
maximize: sum(profit[p] * x[p] for p)
st boards: sum(wood[p] * x[p] for p) <= 100
st labor: sum(hours[p] * x[p] for p) <= 67
solve
show x
tree "workshop_tree.svg"
```

Run it:

    yoptc workshop.yopt

Output:

```
Optimal objective: 855
  x_tables = 1
  x_chairs = 10
  x_shelves = 7
branch and bound tree (33 nodes) saved to workshop_tree.svg
```

Open `workshop_tree.svg` in a web browser.

## Usage

| Command | What it does |
|---|---|
| `yoptc model.yopt` | Runs the model |
| `yoptc model.yopt out.lp` | Exports to LP format (for HiGHS or another solver) without solving |
| `yoptc --help` | Shows help |
| `yoptc --version` | Shows the version |

## The language
One statement per line. `#` starts a comment.

| Purpose | Example |
|---|---|
| Set | `set i = seattle, sandiego` |
| Parameter | `param a[i] = 350, 600` |
| Constant | `scalar lumber = 45` |
| Continuous variable (≥ 0) | `var x[i, j] >= 0` |
| Integer variable | `var y[k] integer` |
| Binary variable | `var z binary` |
| Free or bounded variable | `var x free`, `var y >= -5 <= 10` |
| Objective | `minimize: ...` or `maximize: ...` |
| Constraint (`<=`, `>=`, `==`) | `st supply[i]: sum(x[i, j] for j) <= a[i]` |
| Solve | `solve` |
| Show nonzero variables | `show x` |
| Show sets, data or variables | `display a` |
| Print text | `print "Result"` |
| Export | `export "model.lp"` |

In `sum(... for i, j)`, indices have the same names as their sets.

Two-dimensional tables are written like this:

```
table c[i, j]:
              newyork  chicago  topeka
    seattle       225      153     162
    sandiego      225      162     126
end
```

## Data from CSV, Excel and SQLite

    set i from "data.csv"
    param a[i] from "data.xlsx:plants"
    param c[i, j] from "data.db" query "select i, j, c from costs"

The first row (or the query) gives the column names. A parameter uses one column per index, followed by the value. Paths are relative to the model file.

For Excel and CSV you can also give exact cells:

| Statement | Reads |
|---|---|
| `set i from "f.xlsx" range "Sheet!A4:A5"` | Set elements |
| `param a[i] from "f.xlsx" range "Sheet!A4:B5"` | Key columns and value |
| `param b[j] from "f.xlsx" values "Sheet!B9:D9"` | Numbers only, in set order |
| `param c[i, j] from "f.xlsx" table "Sheet!A12:D14"` | Matrix with headers |
| `scalar m from "f.xlsx" values "Sheet!B16"` | A single cell |

## Analysis and graphics
All of these go **after `solve`**.

| Statement | Result |
|---|---|
| `sensitivity` | Sensitivity analysis in English |
| `sensibilidad` | Sensitivity analysis explained in Spanish |
| `tree "tree.svg"` | Branch and bound tree (up to 500 nodes) |
| `graph "graph.svg"` | Graphical method (two-variable models) |

## Examples
The `examples/` folder covers transportation, knapsack, production, analysis, the graphical method and data loading.

    yoptc examples/transport.yopt
    yoptc examples/graph.yopt

## HiGHS solver (optional)
Yopt has its own solver. For harder models you can build it with [HiGHS](https://highs.dev). On Fedora:

    sudo dnf install coin-or-HiGHS-devel pkgconf-pkg-config
    make clean
    make HIGHS=1
    make HIGHS=1 test
    sudo install -m 755 yoptc /usr/local/bin/

`yoptc --version` then shows `(HiGHS)`.

- If the model uses `tree`, Yopt solves it with its own branch and bound so it can draw the tree.
- The prebuilt Windows and `.deb` downloads do not include HiGHS.

## Troubleshooting
| Message or symptom | Solution |
|---|---|
| `yoptc` is not recognized | Open a new terminal. If you built without installing, use `./yoptc` |
| `zlib.h: No such file or directory` | Install `zlib-devel` (Fedora) or `zlib1g-dev` (Ubuntu) |
| `'i' is not a set` | The `sum` index must be named after its set |
| `use 'tree' after 'solve'` | Put `tree` or `graph` below `solve` |
| `the model is infeasible` | The constraints contradict each other |

## Limits
- Linear and mixed-integer models only.
- The built-in solver (dense simplex and basic branch and bound) is meant for small models. Use the HiGHS build for harder ones.
- No conditions, loops or nonlinear functions yet.

Future ideas: HiGHS in the prebuilt downloads, filters and nonlinear models.

## License
[MIT](LICENSE) © 2026 Yerson. Uses SQLite (public domain), zlib and, optionally, HiGHS (MIT).
