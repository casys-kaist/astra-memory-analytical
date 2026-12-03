# Analytical Memory Backend

## Tests

`tests/run_tests.sh [ASTRA_SIM_ROOT]` builds and runs the PIM queue regression
tests. It needs only a C++17 compiler: the tests drive `AnalyticalMemory` with a
stub `Sys` and a deterministic event queue. `ASTRA_SIM_ROOT` defaults to the
astra-sim checkout this repository is checked out in, as
`extern/memory_backend/analytical`.
