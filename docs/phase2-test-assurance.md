# Phase 2 test assurance record

## Increment status

| Finding | Status | Closure evidence |
|---|---|---|
| F-01 — Test processes always succeeded | Closed for the five test binaries | Clean build, five passing summaries, one isolated false assertion per binary, and GNU Make propagation of assertion, build, and sanitizer failures. All six Phase 1 audit mutations also fail the Phase 2 suite. |
| F-02 — Atmosphere test blocked on input | Closed for the Debian test runner | All five binaries pass with an open, empty FIFO on standard input. `make tests </dev/null` passes with a per-binary timeout. A 30-second control process is terminated after the configured one-second deadline and GNU Make reports failure. |

These decisions cover the verification infrastructure for the legacy simulator.
Requirements, numerical-reference approval, and functional findings remain
part of the Phase 2 roadmap. [Phase 1 audit](audit-phase1.md) ·
[Development assurance roadmap](development-assurance.md)

## Starting point and environment

The local checkout started clean on `main` at `cd265a7`. The increment
started from `origin/p2/inc-01-test-failure-semantics` at
`df5edd1212511b4708d3c71c828b8bd5f1f5430a`. The branch already contained
the shared framework and the atmosphere and sensor migrations.

Checks were run on December 3, 2026 (UTC−05:00), with Debian 13.5
(trixie), x86-64 Linux under WSL2, GCC 14.2.0 (Debian 14.2.0-19),
GNU Make 4.4.1, GNU coreutils 9.7, and glibc 2.41. The regular test
build used `-std=c11 -Wall -Wextra -Wpedantic -g` and `-lm`.

Before editing, the following commands ran in an archive of the starting
SHA. The copy isolated the legacy logger's writes to `output/`.

```sh
base=$(mktemp -d /tmp/cadc-inc01-baseline.XXXXXX)
git archive df5edd1212511b4708d3c71c828b8bd5f1f5430a | tar -x -C "$base"
(
    cd "$base" || exit
    make clean
    timeout 30s make tests </dev/null
    for name in atmosphere sensors airdata cadc logger; do
        timeout 5s "./tests/test_$name" </dev/null
        printf '%s status=%s\n' "$name" "$?"
    done
)
```

`make clean`, the suite, and all five individual commands returned 0.
Atmosphere and sensors passed with 852 and 243 assertions, respectively. Air
data, CADC, and logger printed demonstrations and returned 0
unconditionally. For example, the old CADC test printed `INCORRECTO`
at Mach 1.50 (58.9° expected, 56.72° observed) while the suite passed. The
legacy logger wrote three fixed filenames under `output/`.

The annotated tag `v1.0.0-phase1` resolves to commit
`5751cdb784c66dc92849b1ac327f168573e1948b`.
`git diff --exit-code v1.0.0-phase1 -- src main.c` and
`git diff --exit-code main -- tools/audit docs/audit-phase1.md` both
returned 0. `AUDIT_OUT="$(mktemp -d /tmp/cadc-inc01-audit.XXXXXX)" tools/audit/run.sh`
returned 0 in the unrestricted run, with 50 checks reproduced, zero
unreproduced, and zero skipped. Phase 1 still exhibited F-01 and F-02.
[Historical audit procedure](../tools/audit/README.md)

## Test scope

Each executable initializes a `TestContext`, uses the shared
`TEST_CHECK_*` macros, and returns `test_summary` from `main`. A passing
summary requires a nonempty assertion set, zero failures, and consistent
counts. The provisional identifiers name behaviors checked at test level
and await mapping to reviewed requirements.

| Binary | Automatic verification |
|---|---|
| `test_atmosphere` | Independent ISA reference points, public API, altitude boundaries, derived properties, monotonicity, tropopause continuity, and unit conversions. |
| `test_sensors` | Defaults, profile entry and capacity, interpolation, endpoints, Pitot ratios, noiseless readings, fixed-seed noise, statistics, finite readings, and the measured pressure-difference identity. |
| `test_airdata` | Mach and pressure-altitude round trips, independent Mach and airspeed references, supported pressure and temperature rejections, noiseless cruise validity and VSI, and intercept speed invariants. |
| `test_cadc` | Simulator sweep schedule, constant-condition air data, startup timing, profile checkpoints, per-cycle timing, sweep and VSI, and automatic sweep limits and alerts in cases away from the Mach limit. Instrument-panel rendering remains a CLI demonstration available through `make run ARGS="--panel --no-csv"`. |
| `test_logger` | Diagnostic severities and first messages, Pitot fault counting and threshold, CSV open and close, on-disk header and record counts, cycle statistics, and temporary-file and directory removal. Each process uses its own directory under `TMPDIR` (default `/tmp`). |

### Numerical references

Air-data round trips pass production sensor or atmosphere output to its
inverse. They check consistency between modules. The independent references
use fixed inputs calculated without any simulator calls. Pressure references
use the geopotential hydrostatic equations with `g = 9.80665 m/s²`,
`R = 287.05287 J/(kg·K)`, `L = 0.0065 K/m`, `T0 = 288.15 K`,
and `P0 = 101325 Pa`. Mach references use `gamma = 1.4`, isentropic
stagnation in subsonic flow, and a normal shock followed by isentropic
stagnation in supersonic flow. TAS uses Mach times local sound speed, EAS
uses TAS scaled by the square root of the density ratio, and CAS uses the
subsonic sea-level equivalent of `Pt - Ps`. The two high-local-Mach
cases still have subsonic sea-level equivalent speeds.

Air-data and CADC use a 0.5 m altitude comparison at metre resolution.
The `1e-6` Mach tolerance allows for the inversion residual and reference
rounding. The independent airspeed tolerance is 0.01 m/s at centimetre-per-second
resolution, including the effect of the simulator's rounded gas constant.
The cruise VSI allowance of 0.02 m/s comes from two altitude samples each
allowed half a metre of error over 50 seconds. The simulator's documented
linear interpolation gives 56.71641791° and 63.43283582° at Mach 1.50
and 2.00. The sweep tests use those values with a `1e-8`° rounding allowance.
[Reference equations and sweep schedule](physics.md) ·
[Independent ISA audit calculation](../tools/audit/exp_atmosphere.c)

### Related functional findings

| Finding | Case and effect on verification |
|---|---|
| F-03, F-04 | The invalid-input assertions check the rejection flag. The noisy logger test checks CSV structure and counts, so the seven incompletely initialized fields and the mislabeled pressure fields still require separate verification and correction. |
| F-05, R-2 | Non-finite data and out-of-range saturation await defined validity semantics. Air-data rejection cases use `Pt < Ps`, nonpositive `Ps`, and nonpositive `T`. |
| F-06 | The VSI assertions use consecutive noiseless, valid samples and verify zero VSI at startup. History across invalid samples remains open. |
| F-07, R-3 | With seed 99 on this toolchain, the noisy logger profile had an invalid ground sample at `t = 0`. The logger checks its invalid count against observed CADC states. The ground invalid rate and cross-platform noise sequence are outside these assertions. |
| F-08 | A focused probe at 11,000 m produced 22,632.64636933 Pa and inverted to 10,999.83681733 m. The metre-level check covers altitude accuracy for the test cases. Tight forward/inverse constant consistency remains open. At the intercept peak (`t = 500 s`), bisection returned Mach 2.340000152588 and triggered the Mach alert at the nominal limit. The alert tests use Mach 2.4 and Mach 0.1, and the profile checkpoint checks the peak Mach value. |
| F-10 | Synthetic negative pressure exercises the logger's standalone plausibility diagnostic. The sustained Pitot test ends with bad input. In-flight reachability, fault feedback, and recovery of latched faults remain open. |
| F-11, R-1 | The simulator's wing schedule and alert tests cover modeled integration. Aircraft limit provenance, sensor and aircraft model boundaries, and supersonic sea-level-equivalent CAS remain separate work. |

The F-08 values above can be reproduced by building a small program with
`src/*.c` and `-Isrc -lm`. Pass `atmosphere_pressure(11000.0)` to
`airdata_calc_altitude`. Initialize the intercept profile with the
default noiseless CADC configuration and call `cadc_update` at
`t = 0, 5, ..., 500` to inspect `state.airdata.mach` and
`state.alerts.overspeed_mach`.

## Reproduction and results

### Clean suite and file isolation

```sh
make clean-tests
make tests </dev/null
git diff --check
```

Each command returned 0. The clean test build produced zero compiler
warnings. `make all` also built the application and all five test binaries.
`make tests` redirects each process's standard input from `/dev/null`, applies GNU
`timeout` with `TEST_TIMEOUT=10s` by default and a one-second grace
period before `SIGKILL`, and stops at the first nonzero test-process
status. `make clean-tests` clears the test binaries and can be used in a
checkout containing user reports.

| Binary | Assertions | Failed | Process status with suite input | Direct status with open, empty FIFO |
|---|---:|---:|---:|---:|
| `test_atmosphere` | 852 | 0 | 0 | 0 |
| `test_sensors` | 243 | 0 | 0 | 0 |
| `test_airdata` | 493 | 0 | 0 | 0 |
| `test_cadc` | 2323 | 0 | 0 | 0 |
| `test_logger` | 158 | 0 | 0 | 0 |

In the temporary copy below, touching `tests/test_framework.h` and then
`tests/test_framework.c` each caused all five executables to rebuild.
Three sentinel CSV files at the legacy output names kept their SHA-256
hashes. The cruise, intercept, and noisy runs verified 1401, 5401, and
2161 data records respectively, each after the header. Two concurrent
logger processes returned 0, opened different temporary directories,
and left their scratch directory empty.

Use a fresh copy for the runner controls and keep its logs outside the
working tree. Run the following from the increment checkout in Bash.

```bash
work=$(mktemp -d /tmp/cadc-inc01-controls.XXXXXX)
mkdir "$work/tree" "$work/tmp"
git archive HEAD | tar -x -C "$work/tree"
cp Makefile "$work/tree/"
cp tests/test_{airdata,cadc,logger}.c "$work/tree/tests/"
cd "$work/tree" || exit
export TMPDIR="$work/tmp"
for report in crucero ruidoso intercepcion; do
    printf 'user report %s\n' "$report" >"output/vuelo_$report.csv"
done
sha256sum output/*.csv >"$work/csv.sha256"
make tests </dev/null
(
    mkfifo "$work/stdin"
    exec 3<>"$work/stdin"
    for name in atmosphere sensors airdata cadc logger; do
        timeout 3s "./tests/test_$name" <&3 >"$work/fifo-$name.log" 2>&1
        printf '%s FIFO status=%s\n' "$name" "$?"
    done
)
for file in tests/test_framework.h tests/test_framework.c; do
    touch "$file"
    make tests </dev/null >"$work/rebuild-${file##*.}.log" 2>&1
    grep -c '^Compilado: test_' "$work/rebuild-${file##*.}.log"
done
./tests/test_logger </dev/null >"$work/logger-1.log" 2>&1 &
first=$!
./tests/test_logger </dev/null >"$work/logger-2.log" 2>&1 &
second=$!
wait "$first"; printf 'first logger status=%s\n' "$?"
wait "$second"; printf 'second logger status=%s\n' "$?"
grep -m1 'Archivo CSV abierto' "$work"/logger-{1,2}.log
sha256sum -c "$work/csv.sha256"
find "$TMPDIR" -mindepth 1 -print
```

### Assertion, compilation, and timeout controls

Before each negative run, insert one unconditional
`TEST_CHECK(..., "CTRL-FAIL", 0, "deliberately false assertion")` just
before the summary in one binary's source. Restore and rebuild that binary
before moving to the next. All five reported exactly one failed assertion
and `VERDICT: FAIL`.

| Injected binary | Assertions in control | Individual status | Recipe status | `make tests` status |
|---|---:|---:|---:|---:|
| `test_atmosphere` | 853 | 1 | 1 | 2 |
| `test_sensors` | 244 | 1 | 1 | 2 |
| `test_airdata` | 494 | 1 | 1 | 2 |
| `test_cadc` | 2324 | 1 | 1 | 2 |
| `test_logger` | 159 | 1 | 1 | 2 |

The timeout control inserted `sleep(30)` in `test_atmosphere`.
`timeout --kill-after=1s 1s` returned 124. With `TEST_TIMEOUT=1s`, the
suite reached the deadline in about one second, emitted `Error 124`, and
GNU Make returned 2. The compile control used `CC=false`, which returned 1.
Make returned 2 before starting any test. After restoration the suite
again returned 0.

```bash
# Continue in "$work/tree".
for name in atmosphere sensors airdata cadc logger; do
    source="tests/test_$name.c"
    cp "$source" "$work/original.c"
    sed -i -E '/return test_summary\(&([a-z]+)\);/s/^([[:space:]]*)(return test_summary\(&([a-z]+)\);)/\1TEST_CHECK(\&\3, "CTRL-FAIL", 0, "deliberately false assertion");\n\1\2/' "$source"
    make -s "test_$name"
    "./tests/test_$name" </dev/null >"$work/$name-negative.log" 2>&1
    printf '%s individual status=%s\n' "$name" "$?"
    make -s tests </dev/null >"$work/$name-suite-negative.log" 2>&1
    printf '%s make status=%s\n' "$name" "$?"
    cp "$work/original.c" "$source"
    make -s "test_$name"
done
cp tests/test_atmosphere.c "$work/original.c"
sed -i -e '1i#include <unistd.h>' \
    -e '/test_context_init(&context);/a\    sleep(30);' tests/test_atmosphere.c
make -s test_atmosphere
timeout --kill-after=1s 1s ./tests/test_atmosphere </dev/null
printf 'timeout status=%s\n' "$?"
timeout 5s make -s TEST_TIMEOUT=1s tests </dev/null
printf 'make timeout status=%s\n' "$?"
cp "$work/original.c" tests/test_atmosphere.c
make -s -B CC=false tests </dev/null
printf 'make compile-control status=%s\n' "$?"
make -s tests </dev/null
```

Applying the six mutations individually from the historical audit runner's
`mutant M1` through `mutant M6` calls to another temporary copy yielded
GNU Make status 2 for each. The first failed assertions, in order, were
`AIR-RT-ALT`, `AIR-REF-EAS`, `CADC-WING-SCHEDULE`, `AIR-REJECT`,
`ATM-REF-002`, and `ATM-REF-005`. [Exact mutation substitutions](../tools/audit/run.sh)

### Sanitizers

The combined ASan and UBSan build ran all five tests with leak detection
enabled and returned 0 with no sanitizer diagnostics. An earlier Phase 1
historical run under the restricted environment reported
`LeakSanitizer does not work under ptrace` and its OK-06 check failed.
After the environment was unrestricted, both the historical reproduction
and the Phase 2 sanitizer suite ran with leak detection enabled.

Use the same temporary tree, after restoring the controls. The runner
appends `halt_on_error=1` to the ASan and UBSan options passed to each
test. The UBSan control starts with recover mode enabled to exercise the
runner's setting.

```bash
flags="-std=c11 -Wall -Wextra -Wpedantic -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -fno-pie -no-pie"
ASAN_OPTIONS=detect_leaks=1 make -B CFLAGS_DBG="$flags" tests </dev/null
source=tests/test_atmosphere.c
cp "$source" "$work/original.c"

sed -i -e '1i#include <limits.h>' \
    -e '/test_context_init(&context);/a\    volatile int limit = INT_MAX;\n    limit += 1;' "$source"
make -s CFLAGS_DBG="$flags" test_atmosphere
UBSAN_OPTIONS=halt_on_error=0 ./tests/test_atmosphere </dev/null
printf 'UBSan recover-mode status=%s\n' "$?"
UBSAN_OPTIONS=halt_on_error=0 ASAN_OPTIONS=detect_leaks=1 \
    make -s CFLAGS_DBG="$flags" tests </dev/null
printf 'make UBSan-control status=%s\n' "$?"

cp "$work/original.c" "$source"
sed -i -e '1i#include <stdlib.h>' \
    -e '/^int main(void)/i\static __attribute__((noinline, noclone)) void write_byte(volatile char *buffer)\n{\n    buffer[8] = 1;\n}' \
    -e '/test_context_init(&context);/a\    char *buffer = malloc(8);\n    write_byte(buffer);\n    free(buffer);' "$source"
make -s CFLAGS_DBG="$flags" test_atmosphere
ASAN_OPTIONS=detect_leaks=1 ./tests/test_atmosphere </dev/null
printf 'ASan process status=%s\n' "$?"
ASAN_OPTIONS=detect_leaks=1 make -s CFLAGS_DBG="$flags" tests </dev/null
printf 'make ASan-control status=%s\n' "$?"

cp "$work/original.c" "$source"
ASAN_OPTIONS=detect_leaks=1 make -s CFLAGS_DBG="$flags" tests </dev/null
```

| Diagnostic control | Direct status | Recipe status | GNU Make status |
|---|---:|---:|---:|
| UBSan signed integer overflow | 0 in recover mode | 1 | 2 |
| ASan heap-buffer-overflow | 1 | 1 | 2 |

The restored sanitizer suite returned 0.
