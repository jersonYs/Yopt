#!/bin/sh
fail=0
check() {
    out=$(./yoptc "examples/$1.yopt" 2>&1)
    if echo "$out" | grep -qx "Optimal objective: $2"; then echo "ok   $1"; else echo "FAIL $1: $out"; fail=1; fi
}
check transport 153675
check knapsack 10
check production 40
check yerson 40
check analysis 40
check binary 17
check graph 36
check bounds -7
check from_excel 153675
check from_csv 153675
check from_db 153675
check from_cells 153675
exit $fail
