# fflz4

fflz4 is a single-header C library for fast compression and decompression of
raw LZ4 blocks. It runs on x86-64 with AVX2 and exchanges blocks with upstream
LZ4. The header is MIT-licensed. See [fflz4.h](fflz4.h).

## Performance

With GCC and Clang on the Ryzen 9 9950X3D, Ryzen 9 7950X, and Core i5-11500,
fflz4 encoded 64 KiB Silesia blocks 12.4% to 25.0% faster than LZ4 v1.12.0.
The checksummed 64 KiB frame pipeline ran 9.9% to 21.5% faster.

| Workload | Earlier fflz4 vs LZ4 v1.11.1 | LZ4 v1.12.0 vs v1.11.1 | Current fflz4 vs LZ4 v1.12.0 |
| --- | ---: | ---: | ---: |
| Whole Silesia encode | +1.4% to +8.5% | 0.0% to +1.8% | +1.1% to +6.8% |
| 64 KiB Silesia encode | +12.6% to +27.8% | −1.0% to +4.0% | +12.4% to +25.0% |
| 256 KiB X-ray encode | +6.1% to +34.9% | −1.6% to +0.9% | +14.2% to +40.0% |
| 64 KiB Silesia frame encode and decode | +11.3% to +18.8% | −6.3% to +10.1% | +9.9% to +21.5% |

Whole-Silesia raw decode was 0.8% to 7.9% faster with current fflz4.
All four builds used identical inputs, and every raw decoder read the same
upstream-encoded blocks. [Release comparison and methodology](#lz4-release-comparison)

## Usage

Copy `fflz4.h` into your project and create `fflz4.c` for the implementation.

```c
#define FFLZ4_IMPLEMENTATION
#include "fflz4.h"
```

Compile that file with AVX2 enabled, for example
`cc -std=c99 -O2 -mavx2 -c fflz4.c`. Include `fflz4.h` normally wherever
you call the library.

GCC builds tuned for Zen 4 select a specialized decoder loop at compile
time. Add `-mtune=znver4` when building for that CPU.

Set `FFLZ4_LARGE_HASH_EXTRA_BITS` when compiling the implementation to choose
the parser for inputs larger than 32 KiB. Use `0` for the default, `1` for the
one-bit variant, or `3` for the throughput-first variant. For example, add
`-DFFLZ4_LARGE_HASH_EXTRA_BITS=3` to the compile command. All three produce
standard LZ4 blocks. With the default setting and acceleration one, blocks
larger than 64 KiB can select the one-bit parser automatically.

- Use `fflz4_compress_bound` to size the compression buffer.
- Use `fflz4_compress_default` to compress a block, or `fflz4_compress_fast`
  to set the acceleration. Both return the compressed byte count, or `0`
  on failure.
- Give `fflz4_decompress_safe` the compressed byte count and destination
  capacity. It returns the decoded byte count, or `-1` on failure.

If you store blocks in a file or send them over a stream, record the
compressed and uncompressed sizes alongside each block.

## Tests

The tests and benchmarks use a separate checkout of upstream LZ4. From the
repository root, fetch it once and build.

```sh
git clone --depth 1 --branch v1.12.0 https://github.com/lz4/lz4.git upstream-lz4
./build.sh
/tmp/fflz4-build/test_lz4
```

The tests check round trips and compatibility with upstream LZ4 in both
directions. Pass file paths to `test_lz4` to test your own data.

## Why it is fast

At 64 KiB, Clang uses a 16 KiB match-position table and checks the fifth
match byte directly in the input. GCC on Zen 5 uses the stored absolute
position to index the input, removing offset reconstruction from the
candidate search. [Encoder analysis](#64-kib-match-search)

The GCC Zen 4 and Zen 5 decoder loads the tail of a short non-overlapping
match before its vector store. This keeps the tail load independent of
that store when the padding overlaps. On Zen 5, the change cut retired
instructions by 4.8% and dispatched loads by 12.1% in a 4 KiB decode test
on upstream-encoded binaries. [Decoder analysis](#short-match-decoding)

## Benchmarks

### LZ4 release comparison

The earlier fflz4 build is `0a5b061` and the current build is `c689886`.
Both headers were rebuilt alongside LZ4 v1.11.1 and v1.12.0 with the same
compiler and flags on each CPU. The figures show throughput changes from
the three comparisons in the headline table.
[Recorded throughput and packed sizes](benchmarks/lz4-release-comparison.csv) · [LZ4 v1.11.1](https://github.com/lz4/lz4/releases/tag/v1.11.1) · [LZ4 v1.12.0](https://github.com/lz4/lz4/releases/tag/v1.12.0)

#### Raw blocks

<picture>
	<source media="(prefers-color-scheme: dark)" srcset="graphs/fflz4-silesia-encode.png">
	<source media="(prefers-color-scheme: light)" srcset="graphs/fflz4-silesia-encode-light.png">
	<img src="graphs/fflz4-silesia-encode-light.png" alt="Whole and 64 KiB Silesia encoding throughput changes for both fflz4 revisions and both LZ4 releases on three CPUs">
</picture>

<picture>
	<source media="(prefers-color-scheme: dark)" srcset="graphs/fflz4-silesia-decode.png">
	<source media="(prefers-color-scheme: light)" srcset="graphs/fflz4-silesia-decode-light.png">
	<img src="graphs/fflz4-silesia-decode-light.png" alt="Whole and 64 KiB Silesia decoding throughput changes for both fflz4 revisions and both LZ4 releases on three CPUs">
</picture>

Comparing the fflz4 revisions directly, whole-input encode fell 2.5% with GCC
on the 9950X3D while LZ4 gained 1.8%. That narrowed fflz4's lead from 8.5% to
3.9%. GCC 64 KiB decode on the i5-11500 was 1.0% behind v1.12.0 in the main
run and effectively tied on repeat at 4,110 MB/s and 4,108 MB/s.

<picture>
	<source media="(prefers-color-scheme: dark)" srcset="graphs/fflz4-xray.svg">
	<source media="(prefers-color-scheme: light)" srcset="graphs/fflz4-xray-light.svg">
	<img src="graphs/fflz4-xray-light.svg" alt="256 KiB X-ray encoding and decoding throughput changes for both fflz4 revisions and both LZ4 releases on three CPUs">
</picture>

For a given build and compiler, packed byte counts agreed across all three
CPUs. The two fflz4 revisions also produced the same sizes as each other,
as did the two LZ4 releases. Relative to LZ4, fflz4 produced 1.14% smaller
whole-Silesia blocks and 0.37% smaller X-ray output. At 64 KiB it produced
0.98% larger output with GCC and 0.09% smaller output with Clang.

#### Checksummed 64 KiB frames

Each throughput cell shows LZ4 / fflz4 in decimal MB/s of original input.

| CPU | Compiler | v1.11.1 comparison | v1.12.0 comparison |
| --- | --- | ---: | ---: |
| Ryzen 9 9950X3D | GCC | 711 / 844 | 775 / 920 |
| Ryzen 9 9950X3D | Clang | 703 / 834 | 746 / 906 |
| Ryzen 9 7950X | GCC | 740 / 824 | 719 / 790 |
| Ryzen 9 7950X | Clang | 726 / 817 | 680 / 770 |
| Core i5-11500 | GCC | 499 / 559 | 549 / 627 |
| Core i5-11500 | Clang | 492 / 557 | 537 / 621 |

<picture>
	<source media="(prefers-color-scheme: dark)" srcset="graphs/fflz4-silesia-frame.svg">
	<source media="(prefers-color-scheme: light)" srcset="graphs/fflz4-silesia-frame-light.svg">
	<img src="graphs/fflz4-silesia-frame-light.svg" alt="Throughput changes for 64 KiB checksummed Silesia frame encoding and decoding on three CPUs">
</picture>

When both fflz4 revisions used the v1.12.0 frame library, the newer codec
raised throughput by 0.8% to 2.1% in five of six builds. The 7950X GCC
build fell 1.5%. The framed fflz4 output was 0.10% smaller with Clang and
0.97% larger with GCC than LZ4's output.

#### Release comparison methodology

GCC 16.2.0 and Clang 23.1.8 built all four codecs with
`-O2 -march=x86-64-v3` and the following CPU tuning. Tests used one
thread, `SCHED_OTHER`, the performance governor, and CPU boost enabled.

| CPU | Tuning | Benchmark CPU | Controller CPU | Linux kernel |
| --- | --- | ---: | ---: | --- |
| Ryzen 9 9950X3D | `-mtune=znver5` | 9 | 11 | 7.3.4-arch1-1 |
| Ryzen 9 7950X | `-mtune=znver4` | 1 | 11 | 7.3.10-arch1-1 |
| Core i5-11500 | `-mtune=rocketlake` | 3 | 0 | 7.3.10-arch1-1 |

Each rate is the median of three interleaved runs. The order was LZ4
v1.11.1, earlier fflz4, LZ4 v1.12.0, and current fflz4, reversed for the
middle run. Throughput changes divide the medians. Each run timed five passes
over the Silesia tar or 32 passes over X-ray. The tar was 211,957,760 bytes
with SHA-256 `4befd27dce69edd6d1778f653f1e3d2eaa29e19734eae019362a03f928341fe1`.
X-ray was 8,474,240 bytes with MD5 `9baec32ad14ec3eff487d254382cb91c`.
[Silesia corpus](https://sun.aei.polsl.pl/~sdeor/index.php?page=silesia)

Raw blocks used acceleration one. Both LZ4 releases produced byte-identical
blocks on every tested input, and all four decoders read those streams.
Both fflz4 revisions passed `test_lz4` against v1.12.0, including Dickens
and X-ray round trips.
[Raw-block driver](bench_lz4.c)

The in-memory frame test set the content size and enabled the XXH32 content
checksum, independent 64 KiB blocks, and auto-flush. Each pass fed the frame
header, each encoded block, and the footer directly to `LZ4F_decompress`.
The timing includes encoding, decoding, framing, and checksum work. The
driver warmed and reused the frame contexts and checked the decoded output.
The earlier and current fflz4 builds used their respective LZ4 frame
libraries, with only the raw codec calls redirected to fflz4. The CSV also
records the control run with v1.12.0 framing for both fflz4 revisions.

Run `python3 benchmarks/plot.py` with Matplotlib installed to regenerate
both chart themes from the recorded measurements.
[Plotting script](benchmarks/plot.py)

### Silesia compression across compilers

This compiler matrix compares fflz4 `0a5b061` against an upstream
development revision and its acceleration-one specialization. The table
gives the range of median throughput changes across 24 configurations at
each block size. Positive values favor fflz4.

| LZ4 baseline | 4 KiB | 64 KiB |
| --- | ---: | ---: |
| Upstream `707de205aac1` | +2.12% to +17.48% | +5.94% to +29.48% |
| Upstream with patch 0001 | +0.65% to +11.59% | +6.16% to +25.00% |

Against either baseline, total packed size was 2.64% larger at 4 KiB
and ranged from 0.12% smaller to 0.95% larger at 64 KiB.
Patch 0001 specializes upstream's acceleration-one search by fixing the
acceleration and table mode for the short-block path. Against that baseline,
fflz4 led in all 24 configurations at both block sizes.
[Patch 0001](patches/0001-specialize-acceleration-one.patch)

<picture>
	<source media="(prefers-color-scheme: dark)" srcset="graphs/fflz4-vs-lz4-matrix.png">
	<source media="(prefers-color-scheme: light)" srcset="graphs/fflz4-vs-lz4-matrix-light.png">
	<img src="graphs/fflz4-vs-lz4-matrix-light.png" alt="Silesia encoding throughput changes against LZ4 707de205aac1 by CPU, compiler, optimization level, and block size">
</picture>

<picture>
	<source media="(prefers-color-scheme: dark)" srcset="graphs/fflz4-vs-lz4-0001-matrix.png">
	<source media="(prefers-color-scheme: light)" srcset="graphs/fflz4-vs-lz4-0001-matrix-light.png">
	<img src="graphs/fflz4-vs-lz4-0001-matrix-light.png" alt="Silesia encoding throughput changes against LZ4 707de205aac1 with patch 0001">
</picture>

#### Silesia compiler matrix methodology

The matrix uses the default encoder from fflz4 `0a5b061`, upstream LZ4
`707de205aac1f161be4cddb23d364e45bb566650`, and lzbench
`3d95d124c2d31def214796cf93fc92ee27775ca4`. The second comparison applies
patch 0001 to that same upstream revision. The corpus is the 12 individual
Silesia files, totaling 211,938,580 bytes. Both encoders use their default
compression mode. lzbench uses the upstream decoder to validate both encoders.
[Silesia corpus](https://sun.aei.polsl.pl/~sdeor/index.php?page=silesia)

| CPU | Target | Benchmark CPU | Controller CPU |
| --- | --- | ---: | ---: |
| AMD Ryzen 9 7950X | `-march=znver4` | 1 | 11 |
| AMD Ryzen 9 9950X3D | `-march=znver5` | 9 | 11 |

Both hosts used `SCHED_OTHER`, the performance governor, and boost enabled.
Each comparison linked both codec implementations into one single-threaded
lzbench executable. The codec objects used matching compilers, targets,
optimization levels, and 32-byte branch-boundary mitigation. The compilers
were GCC 14.4.1, 15.3.0, and 16.2.1, and Clang 21.1.8, 22.1.8, and 23.1.5.
Each compiler used `-O2` and `-O3` at 4 KiB and 64 KiB.
Both sets of matrix binaries were built with the same six toolchains and
executed on their target CPU. The 7950X ran Linux 7.3.5-arch1-1 with
microcode `0xa60120c`. The 9950X3D ran Linux 7.3.4-arch1-1 with microcode
`0xb404023`. The encoder header used in both suites has SHA-256
`f9c809b8698bea0ec37664fab0073b31df9d9d8dceadd6f3f8547a59782c1016`.

The runner sorted the corpus filenames, shuffled compiler and optimization
configurations using Python's `random.Random(707)`, and used three paired
runs per configuration. The codec order was LZ4 then fflz4, fflz4 then LZ4,
and LZ4 then fflz4. Each run used five compression passes and one
decompression pass per file. Each lzbench invocation used
`-x -o4 -p3 -t0,0 -i5,1 -e<codec>,0 -b<block_kib>` followed by the 12 paths.

Each CSV row contains one file and pair, with each encoder's measured
compression throughput in decimal MB/s and exact packed byte count. For each
file, compute `100 × (fflz4 MB/s ÷ LZ4 MB/s − 1)` in each of its three
pairs and take the median. Each chart cell is the median of those 12
per-file values. Packed-size changes compare the sum of each encoder's
packed bytes across the 12 files.

| Raw data | Ryzen 9 7950X | Ryzen 9 9950X3D |
| --- | --- | --- |
| Upstream LZ4 | [CSV](benchmarks/silesia-compiler-matrix/stock-zen4-folded.csv) | [CSV](benchmarks/silesia-compiler-matrix/stock-zen5-folded.csv) |
| Upstream with patch 0001 | [CSV](benchmarks/silesia-compiler-matrix/patch-0001-zen4-folded.csv) | [CSV](benchmarks/silesia-compiler-matrix/patch-0001-zen5-folded.csv) |

##### Building the paired lzbench executable

Run from the fflz4 repository root. Use a fresh build directory for each
baseline. The adapter registers `fflz4` with `fflz4_compress_default` and
the same LZ4 decoder used by the reference codec. [lzbench adapter](benchmarks/register-lzbench-fflz4.py)

```sh
bench_dir=$(mktemp -d)
mkdir "$bench_dir/lzbench" "$bench_dir/lz4" "$bench_dir/link"
curl -fsSL https://codeload.github.com/inikep/lzbench/tar.gz/3d95d124c2d31def214796cf93fc92ee27775ca4 |
    tar -xz --strip-components=1 -C "$bench_dir/lzbench"
curl -fsSL https://codeload.github.com/lz4/lz4/tar.gz/707de205aac1f161be4cddb23d364e45bb566650 |
    tar -xz --strip-components=1 -C "$bench_dir/lz4"
git show 0a5b061:fflz4.h > "$bench_dir/fflz4.h"
python3 benchmarks/register-lzbench-fflz4.py "$bench_dir/lzbench"
cp "$bench_dir/fflz4.h" "$bench_dir/lzbench/bench/"
```

For the patched baseline, apply patch 0001 before building.

```sh
patch -d "$bench_dir/lz4" -p1 < patches/0001-specialize-acceleration-one.patch
```

The example builds the GCC 16.2.1 `-O2` configuration for Zen 5 with GNU
make. For another matrix cell, select its codec compiler, optimization level,
and CPU target. With Clang, set `branch_alignment=-mbranches-within-32B-boundaries`.
The lzbench harness itself uses GCC 16.2.1 and G++ 16.2.1 for every cell.

```sh
codec_cc=gcc
opt=-O2
target=-march=znver5
branch_alignment=-Wa,-mbranches-within-32B-boundaries

cp -R "$bench_dir/lz4/lib/." "$bench_dir/lzbench/lz/lz4/lib/"
printf '%s\n' '#define FFLZ4_IMPLEMENTATION' '#include "fflz4.h"' > "$bench_dir/fflz4-impl.c"
CFLAGS="$opt $target -Werror" make -C "$bench_dir/lz4/tests" -j2 V=1 CC="$codec_cc" fullbench
"$codec_cc" "$opt" "$target" -Werror "$branch_alignment" -std=c99 -Wall -Wextra -DNDEBUG \
    -c "$bench_dir/fflz4-impl.c" -o "$bench_dir/fflz4.o"

lz4_obj_dir=$(dirname "$(dirname "$(readlink -f "$bench_dir/lz4/tests/fullbench")")")/__/lib
lz4_objects="$lz4_obj_dir/lz4.o $lz4_obj_dir/lz4hc.o $lz4_obj_dir/lz4frame.o $lz4_obj_dir/xxhash.o"
make -C "$bench_dir/link" -f "$bench_dir/lzbench/Makefile" -j4 V=1 BUILD_ONLY=LZ4 DISABLE_THREADING=1 \
    CC=gcc CXX=g++ LZ4_OBJS="$lz4_objects $bench_dir/fflz4.o" -W "$lz4_obj_dir/lz4.o" lzbench
"$bench_dir/link/lzbench" -l
```

The codec list includes both `lz4` and `fflz4`. Use the recorded arguments
and pairing order to run them against the same 12 files at both block sizes.

##### 64 KiB match search

At 64 KiB, fflz4's Clang encoder uses a 16 KiB position table and verifies
the fifth match byte directly from the input. The GCC Zen 5 encoder uses
absolute positions for those blocks and avoids reconstructing the match
position from a wrapped offset. In the GCC 16.2.1 Zen 5 tuning test for
`6853310`, that change raised 64 KiB Silesia encode throughput from
1,143 to 1,225 MB/s at `-O2 -fPIC -march=x86-64-v3 -mtune=znver5`.
[Match search implementation](fflz4.h#L169-L207)

A bounded Clang path packs the token and offset into one store for short
matches with no literals. The isolated change in `c689886` improved framed
throughput by 1.4% to 1.8% on the 9950X3D, 0.4% to 1.2% on the 7950X, and
about 0.5% on the i5-11500. In the same comparison, raw whole-input encode
fell 1.3% on the 7950X and 64 KiB encode fell 0.9% to 1.1% on the i5-11500.
[Sequence writer](fflz4.h#L347-L358)

### Additional raw-block workloads

These block sizes and inputs were measured with fflz4 `0a5b061`
against LZ4 v1.11.1.

#### Methodology

GCC 16.2.1 and Clang 23.1.5 built both codecs on each host with
`-O2 -march=x86-64-v3` and `-mtune=znver4` or `-mtune=znver5`. The
CPU affinity, scheduling, governor, and boost settings match the compiler
matrix. Each throughput is the median of three interleaved runs, in decimal
GB/s of uncompressed data. Ratios divide those medians. Each run used five
timed passes for the Silesia tar and 32 for individual files and synthetic
inputs. The codec order was LZ4 then fflz4, reversed for the middle run.

Both encoders used acceleration one. Both decoders read the same upstream
blocks. The driver verified decoded bytes before timing. Each packed size
comes from its encoder's own output. The Silesia tar was 211,957,760 bytes,
SHA-256 `4befd27dce69edd6d1778f653f1e3d2eaa29e19734eae019362a03f928341fe1`.
The pseudorandom and 4 KiB repeat inputs came from
[generate_corpus.c](generate_corpus.c). The 8 KiB pattern repeats the first
8,192 pseudorandom bytes. The 13-byte pattern repeats bytes 0 through 12.

The CSVs contain the three runs for every charted case and both codecs.
[7950X raw data](benchmarks/raw-zen4-folded.csv) · [9950X3D raw data](benchmarks/raw-zen5-folded.csv) · [Plotting script](benchmarks/plot.py) · [LZ4 v1.11.1](https://github.com/lz4/lz4/releases/tag/v1.11.1)

##### Running a fixed-block comparison

Use an upstream LZ4 checkout at `upstream-lz4`, then build all three
drivers with the same compiler and flags. Use `gcc` or `clang` for `cc`.
The example uses 64 KiB blocks and Zen 5 tuning. On the 7950X use
`-mtune=znver4`. Set `input` to the input file, `passes`
to the number of timed passes per run, and `cpu` to the logical CPU to use
for all four timed commands. Repeat the comparison in interleaved order and
report the median of three runs for each configuration.

```sh
bench_dir=$(mktemp -d)
cc -std=c99 -O2 -march=x86-64-v3 -mtune=znver5 bench_lz4.c -o "$bench_dir/lz4"
cc -std=c99 -O2 -march=x86-64-v3 -mtune=znver5 -DFFLZ4_CANDIDATE bench_lz4.c -o "$bench_dir/fflz4"
cc -std=c99 -O2 -march=x86-64-v3 -mtune=znver5 -DFFLZ4_CANDIDATE -DFFLZ4_REFERENCE_ENCODER bench_lz4.c -o "$bench_dir/fflz4-reference-stream"

taskset -c "$cpu" "$bench_dir/lz4" compress "$input" 65536 "$passes"
taskset -c "$cpu" "$bench_dir/fflz4" compress "$input" 65536 "$passes"
taskset -c "$cpu" "$bench_dir/lz4" decompress "$input" 65536 "$passes"
taskset -c "$cpu" "$bench_dir/fflz4-reference-stream" decompress "$input" 65536 "$passes"
```

The driver also accepts `whole` in place of a numeric block size to encode
the entire file as one raw block.

#### Silesia

Throughput and packed sizes are shown as stock LZ4 → fflz4. Throughput
changes are ratios and packed size changes are percentages.

<details>
<summary>Ryzen 9 9950X3D measurements</summary>

| Input | Block size | Compiler | Encode (GB/s) | Decode (GB/s) | Packed bytes |
| --- | --- | --- | ---: | ---: | ---: |
| Silesia | 4 KiB | GCC | 1.040 → 1.215 (1.17×) | 6.268 → 6.649 (1.06×) | 122,315,804 → 125,566,305 (+2.66%) |
| Silesia | 4 KiB | Clang | 1.144 → 1.216 (1.06×) | 6.060 → 6.215 (1.03×) | 122,315,804 → 125,566,305 (+2.66%) |
| Silesia | 16 KiB | GCC | 0.980 → 1.118 (1.14×) | 6.199 → 6.488 (1.05×) | 109,909,778 → 112,908,072 (+2.73%) |
| Silesia | 16 KiB | Clang | 1.063 → 1.136 (1.07×) | 6.021 → 6.084 (1.01×) | 109,909,778 → 112,908,072 (+2.73%) |
| Silesia | 256 KiB | GCC | 1.119 → 1.228 (1.10×) | 7.376 → 7.688 (1.04×) | 101,036,241 → 100,544,551 (-0.49%) |
| Silesia | 256 KiB | Clang | 1.155 → 1.227 (1.06×) | 7.259 → 7.228 (1.00×) | 101,036,241 → 100,544,498 (-0.49%) |

</details>

<details>
<summary>Ryzen 9 7950X measurements</summary>

| Input | Block size | Compiler | Encode (GB/s) | Decode (GB/s) | Packed bytes |
| --- | --- | --- | ---: | ---: | ---: |
| Silesia | 4 KiB | GCC | 1.042 → 1.196 (1.15×) | 5.906 → 6.205 (1.05×) | 122,315,804 → 125,566,305 (+2.66%) |
| Silesia | 4 KiB | Clang | 1.042 → 1.139 (1.09×) | 5.812 → 5.937 (1.02×) | 122,315,804 → 125,566,305 (+2.66%) |
| Silesia | 16 KiB | GCC | 1.004 → 1.131 (1.13×) | 5.761 → 6.085 (1.06×) | 109,909,778 → 112,908,072 (+2.73%) |
| Silesia | 16 KiB | Clang | 1.007 → 1.089 (1.08×) | 5.700 → 5.825 (1.02×) | 109,909,778 → 112,908,072 (+2.73%) |
| Silesia | 256 KiB | GCC | 1.058 → 1.129 (1.07×) | 6.647 → 7.098 (1.07×) | 101,036,241 → 100,544,551 (-0.49%) |
| Silesia | 256 KiB | Clang | 1.077 → 1.132 (1.05×) | 6.697 → 6.830 (1.02×) | 101,036,241 → 100,544,498 (-0.49%) |

</details>

##### Individual Silesia files

On X-ray, the previous Zen 5 default emitted 147,242 matches, including
142,030 of exactly five bytes. Stock emitted 60,913 matches. With the new
default the encoder compares bytes two positions apart in its existing
two 32-byte samples. If at least 18 of 28 pairs match in one byte lane
and at most four match in the other, it uses one bit of the sixth byte in
the hash. Dispatch happens once per block. The match loop keeps a constant
hash width.

The test selected 31 of the 33 X-ray blocks, four blocks from `mr` and one
from `ooffice` across the 12 Silesia files at 256 KiB. X-ray grew from
8,224,290 bytes with the preceding default to 8,362,395 with automatic
selection. Stock produced 8,393,128 bytes. On the 9950X3D, the preceding
default measured 3.152 GB/s with GCC and 3.216 GB/s with Clang in the
selector comparison. The integrated encoder reached 4.986 and 5.062 GB/s.

The one-bit match loop now reuses the 8-byte hash input to finish matches of
4–7 bytes. On the 9950X3D, this change alone accelerated 256 KiB X-ray encoding
by 4.3% with GCC 16.2.0 and 2.6% with Clang 23.1.8.
[Short-match extension](fflz4.h#L245-L269)

The large-block hash folds the shift into the multiplication constant. Both
expressions yield the same hash. With GCC 16.2.1 on the 7950X, the change
removed a dependent shift from the match search and raised whole-Silesia
encode throughput from 1.051 to 1.113 GB/s in a direct comparison. Across
the full driver invocation, retired instructions fell 3.33% and cycles
fell 5.62%. In the raw-block suite, GCC X-ray throughput rose another 5.9%
on both CPUs over the preceding autoselect build. All measured packed sizes
matched that build. [Large-block hash](fflz4.h#L78-L85) · [Previous 7950X measurements](benchmarks/raw-zen4.csv) · [Previous 9950X3D measurements](benchmarks/raw-zen5.csv)

<details>
<summary>Ryzen 9 9950X3D measurements</summary>

| Input | Block size | Compiler | Encode (GB/s) | Decode (GB/s) | Packed bytes |
| --- | --- | --- | ---: | ---: | ---: |
| Mozilla archive | 256 KiB | GCC | 1.192 → 1.320 (1.11×) | 6.713 → 7.199 (1.07×) | 26,477,197 → 26,478,134 (+0.00%) |
| Mozilla archive | 256 KiB | Clang | 1.241 → 1.322 (1.07×) | 6.589 → 6.640 (1.01×) | 26,477,197 → 26,478,140 (+0.00%) |
| Samba source archive | 256 KiB | GCC | 1.178 → 1.331 (1.13×) | 7.997 → 8.351 (1.04×) | 7,721,449 → 7,814,280 (+1.20%) |
| Samba source archive | 256 KiB | Clang | 1.217 → 1.341 (1.10×) | 7.750 → 7.872 (1.02×) | 7,721,449 → 7,814,280 (+1.20%) |
| XML collection | 256 KiB | GCC | 1.452 → 1.617 (1.11×) | 8.029 → 8.232 (1.03×) | 1,200,123 → 1,237,306 (+3.10%) |
| XML collection | 256 KiB | Clang | 1.499 → 1.621 (1.08×) | 7.804 → 7.527 (0.96×) | 1,200,123 → 1,237,306 (+3.10%) |

</details>

<details>
<summary>Ryzen 9 7950X measurements</summary>

| Input | Block size | Compiler | Encode (GB/s) | Decode (GB/s) | Packed bytes |
| --- | --- | --- | ---: | ---: | ---: |
| Mozilla archive | 256 KiB | GCC | 1.116 → 1.203 (1.08×) | 6.058 → 6.343 (1.05×) | 26,477,197 → 26,478,134 (+0.00%) |
| Mozilla archive | 256 KiB | Clang | 1.141 → 1.209 (1.06×) | 5.986 → 6.202 (1.04×) | 26,477,197 → 26,478,140 (+0.00%) |
| Samba source archive | 256 KiB | GCC | 1.157 → 1.271 (1.10×) | 7.401 → 7.784 (1.05×) | 7,721,449 → 7,814,280 (+1.20%) |
| Samba source archive | 256 KiB | Clang | 1.172 → 1.263 (1.08×) | 7.309 → 7.503 (1.03×) | 7,721,449 → 7,814,280 (+1.20%) |
| XML collection | 256 KiB | GCC | 1.456 → 1.528 (1.05×) | 7.533 → 7.867 (1.04×) | 1,200,123 → 1,237,306 (+3.10%) |
| XML collection | 256 KiB | Clang | 1.475 → 1.524 (1.03×) | 7.551 → 7.421 (0.98×) | 1,200,123 → 1,237,306 (+3.10%) |

</details>

##### Short-match decoding

In the GCC fast loop tuned for Zen 4 or Zen 5, a short non-overlapping
match uses a 16-byte store and a two-byte tail. Loading the tail first
removes the load's dependency on the padded vector store. In the Zen 5
tuning test for `f6f886b`, 4 KiB toolchain binary blocks encoded by
upstream LZ4 retired 4.8% fewer instructions and dispatched 12.1% fewer
loads than the preceding fflz4 revision. The test used GCC 16.2.1 at
`-O2 -fPIC -march=x86-64-v3 -mtune=znver5`. [Short-match implementation](fflz4.h#L1335-L1341)

#### Synthetic inputs

Each input is 32 MiB. The chart shows the same six configurations on both CPUs.

<picture>
	<source media="(prefers-color-scheme: dark)" srcset="graphs/fflz4-synthetic-throughput.png">
	<source media="(prefers-color-scheme: light)" srcset="graphs/fflz4-synthetic-throughput-light.png">
	<img src="graphs/fflz4-synthetic-throughput-light.png" alt="Synthetic raw-block throughput for fflz4 0a5b061 and LZ4 v1.11.1">
</picture>

<details>
<summary>Ryzen 9 9950X3D measurements</summary>

| Input | Block size | Compiler | Encode (GB/s) | Decode (GB/s) | Packed bytes |
| --- | --- | --- | ---: | ---: | ---: |
| Pseudorandom bytes | 4 KiB | GCC | 6.604 → 11.943 (1.81×) | 20.627 → 21.614 (1.05×) | 33,701,888 (same size) |
| Pseudorandom bytes | 4 KiB | Clang | 8.450 → 11.171 (1.32×) | 16.773 → 21.274 (1.27×) | 33,701,888 (same size) |
| Pseudorandom bytes | 64 KiB | GCC | 16.879 → 18.821 (1.12×) | 25.833 → 27.210 (1.05×) | 33,686,528 (same size) |
| Pseudorandom bytes | 64 KiB | Clang | 18.021 → 19.140 (1.06×) | 26.007 → 27.382 (1.05×) | 33,686,528 (same size) |
| Pseudorandom bytes | 256 KiB | GCC | 20.674 → 22.338 (1.08×) | 27.995 → 28.587 (1.02×) | 33,686,144 (same size) |
| Pseudorandom bytes | 256 KiB | Clang | 20.863 → 22.108 (1.06×) | 27.821 → 28.761 (1.03×) | 33,686,144 (same size) |
| Pseudorandom bytes | Whole input | GCC | 26.853 → 28.012 (1.04×) | 27.781 → 28.643 (1.03×) | 33,686,019 (same size) |
| Pseudorandom bytes | Whole input | Clang | 27.268 → 28.034 (1.03×) | 27.815 → 28.591 (1.03×) | 33,686,019 (same size) |
| Repeating 4 KiB pattern | 16 KiB | GCC | 10.316 → 22.356 (2.17×) | 26.098 → 37.372 (1.43×) | 8,542,208 → 8,630,272 (+1.03%) |
| Repeating 4 KiB pattern | 16 KiB | Clang | 19.952 → 20.770 (1.04×) | 30.834 → 37.002 (1.20×) | 8,542,208 → 8,630,272 (+1.03%) |
| Repeating 4 KiB pattern | 64 KiB | GCC | 16.399 → 35.944 (2.19×) | 41.718 → 57.235 (1.37×) | 2,233,856 (same size) |
| Repeating 4 KiB pattern | 64 KiB | Clang | 29.139 → 47.434 (1.63×) | 41.359 → 57.102 (1.38×) | 2,233,856 (same size) |
| Repeating 4 KiB pattern | 256 KiB | GCC | 21.649 → 73.742 (3.41×) | 51.048 → 74.984 (1.47×) | 657,152 → 662,784 (+0.86%) |
| Repeating 4 KiB pattern | 256 KiB | Clang | 37.676 → 74.470 (1.98×) | 52.234 → 74.666 (1.43×) | 657,152 → 662,784 (+0.86%) |
| Repeating 4 KiB pattern | Whole input | GCC | 22.407 → 93.861 (4.19×) | 59.703 → 84.640 (1.42×) | 135,692 → 135,736 (+0.03%) |
| Repeating 4 KiB pattern | Whole input | Clang | 41.973 → 93.072 (2.22×) | 59.097 → 84.497 (1.43×) | 135,692 → 135,736 (+0.03%) |
| Repeating 8 KiB pattern | 16 KiB | GCC | 10.798 → 20.267 (1.88×) | 24.411 → 24.617 (1.01×) | 16,930,816 (same size) |
| Repeating 8 KiB pattern | 16 KiB | Clang | 16.768 → 19.614 (1.17×) | 29.046 → 25.046 (0.86×) | 16,930,816 (same size) |
| Repeating 8 KiB pattern | 256 KiB | GCC | 20.687 → 50.785 (2.45×) | 52.228 → 75.641 (1.45×) | 1,181,440 (same size) |
| Repeating 8 KiB pattern | 256 KiB | Clang | 32.909 → 51.135 (1.55×) | 51.477 → 75.513 (1.47×) | 1,181,440 (same size) |
| Repeating 8 KiB pattern | Whole input | GCC | 22.536 → 89.684 (3.98×) | 64.141 → 87.088 (1.36×) | 139,788 (same size) |
| Repeating 8 KiB pattern | Whole input | Clang | 41.165 → 89.605 (2.18×) | 62.331 → 87.193 (1.40×) | 139,788 (same size) |
| Repeating 13-byte pattern | 16 KiB | GCC | 16.140 → 34.206 (2.12×) | 68.670 → 67.349 (0.98×) | 178,176 (same size) |
| Repeating 13-byte pattern | 16 KiB | Clang | 31.202 → 33.897 (1.09×) | 54.575 → 65.630 (1.20×) | 178,176 (same size) |
| Repeating 13-byte pattern | 64 KiB | GCC | 16.825 → 68.174 (4.05×) | 65.591 → 71.935 (1.10×) | 142,848 (same size) |
| Repeating 13-byte pattern | 64 KiB | Clang | 38.087 → 77.391 (2.03×) | 65.088 → 73.638 (1.13×) | 142,848 (same size) |
| Repeating 13-byte pattern | 256 KiB | GCC | 22.332 → 88.406 (3.96×) | 66.399 → 82.072 (1.24×) | 134,400 (same size) |
| Repeating 13-byte pattern | 256 KiB | Clang | 40.370 → 85.936 (2.13×) | 64.476 → 81.279 (1.26×) | 134,400 (same size) |
| All zeroes | 16 KiB | GCC | 17.625 → 33.588 (1.91×) | 62.321 → 80.254 (1.29×) | 153,600 (same size) |
| All zeroes | 16 KiB | Clang | 33.924 → 33.806 (1.00×) | 64.682 → 81.843 (1.27×) | 153,600 (same size) |
| All zeroes | 64 KiB | GCC | 18.597 → 72.110 (3.88×) | 64.850 → 85.945 (1.33×) | 136,704 (same size) |
| All zeroes | 64 KiB | Clang | 38.487 → 79.032 (2.05×) | 64.649 → 86.499 (1.34×) | 136,704 (same size) |
| All zeroes | 256 KiB | GCC | 22.349 → 89.267 (3.99×) | 65.162 → 88.963 (1.37×) | 132,864 (same size) |
| All zeroes | 256 KiB | Clang | 41.167 → 89.344 (2.17×) | 65.518 → 90.319 (1.38×) | 132,864 (same size) |

</details>

<details>
<summary>Ryzen 9 7950X measurements</summary>

| Input | Block size | Compiler | Encode (GB/s) | Decode (GB/s) | Packed bytes |
| --- | --- | --- | ---: | ---: | ---: |
| Pseudorandom bytes | 4 KiB | GCC | 5.437 → 8.324 (1.53×) | 17.796 → 19.762 (1.11×) | 33,701,888 (same size) |
| Pseudorandom bytes | 4 KiB | Clang | 5.416 → 7.806 (1.44×) | 17.610 → 19.791 (1.12×) | 33,701,888 (same size) |
| Pseudorandom bytes | 64 KiB | GCC | 11.554 → 12.095 (1.05×) | 22.577 → 23.415 (1.04×) | 33,686,528 (same size) |
| Pseudorandom bytes | 64 KiB | Clang | 11.513 → 12.678 (1.10×) | 22.477 → 23.289 (1.04×) | 33,686,528 (same size) |
| Pseudorandom bytes | 256 KiB | GCC | 12.734 → 14.261 (1.12×) | 23.306 → 23.778 (1.02×) | 33,686,144 (same size) |
| Pseudorandom bytes | 256 KiB | Clang | 12.986 → 14.349 (1.10×) | 22.997 → 23.770 (1.03×) | 33,686,144 (same size) |
| Pseudorandom bytes | Whole input | GCC | 6.699 → 6.756 (1.01×) | 25.038 → 25.626 (1.02×) | 33,686,019 (same size) |
| Pseudorandom bytes | Whole input | Clang | 6.720 → 6.769 (1.01×) | 24.095 → 25.463 (1.06×) | 33,686,019 (same size) |
| Repeating 4 KiB pattern | 16 KiB | GCC | 8.902 → 16.477 (1.85×) | 20.566 → 24.970 (1.21×) | 8,542,208 → 8,630,272 (+1.03%) |
| Repeating 4 KiB pattern | 16 KiB | Clang | 13.940 → 16.979 (1.22×) | 21.391 → 25.023 (1.17×) | 8,542,208 → 8,630,272 (+1.03%) |
| Repeating 4 KiB pattern | 64 KiB | GCC | 10.431 → 26.396 (2.53×) | 31.213 → 36.224 (1.16×) | 2,233,856 (same size) |
| Repeating 4 KiB pattern | 64 KiB | Clang | 21.023 → 30.654 (1.46×) | 31.808 → 35.969 (1.13×) | 2,233,856 (same size) |
| Repeating 4 KiB pattern | 256 KiB | GCC | 14.076 → 46.736 (3.32×) | 41.724 → 46.973 (1.13×) | 657,152 → 662,784 (+0.86%) |
| Repeating 4 KiB pattern | 256 KiB | Clang | 31.431 → 49.064 (1.56×) | 41.276 → 45.403 (1.10×) | 657,152 → 662,784 (+0.86%) |
| Repeating 4 KiB pattern | Whole input | GCC | 14.607 → 58.476 (4.00×) | 45.960 → 50.743 (1.10×) | 135,692 → 135,736 (+0.03%) |
| Repeating 4 KiB pattern | Whole input | Clang | 30.699 → 64.777 (2.11×) | 44.013 → 50.251 (1.14×) | 135,692 → 135,736 (+0.03%) |
| Repeating 8 KiB pattern | 16 KiB | GCC | 8.626 → 14.151 (1.64×) | 18.540 → 20.025 (1.08×) | 16,930,816 (same size) |
| Repeating 8 KiB pattern | 16 KiB | Clang | 11.680 → 14.252 (1.22×) | 19.989 → 20.434 (1.02×) | 16,930,816 (same size) |
| Repeating 8 KiB pattern | 256 KiB | GCC | 13.936 → 39.056 (2.80×) | 41.817 → 44.356 (1.06×) | 1,181,440 (same size) |
| Repeating 8 KiB pattern | 256 KiB | Clang | 27.204 → 38.107 (1.40×) | 40.882 → 43.406 (1.06×) | 1,181,440 (same size) |
| Repeating 8 KiB pattern | Whole input | GCC | 14.560 → 58.437 (4.01×) | 47.685 → 50.203 (1.05×) | 139,788 (same size) |
| Repeating 8 KiB pattern | Whole input | Clang | 30.736 → 58.646 (1.91×) | 47.441 → 49.096 (1.03×) | 139,788 (same size) |
| Repeating 13-byte pattern | 16 KiB | GCC | 10.347 → 24.487 (2.37×) | 49.195 → 44.929 (0.91×) | 178,176 (same size) |
| Repeating 13-byte pattern | 16 KiB | Clang | 25.244 → 30.070 (1.19×) | 48.216 → 46.819 (0.97×) | 178,176 (same size) |
| Repeating 13-byte pattern | 64 KiB | GCC | 10.897 → 53.400 (4.90×) | 52.711 → 50.046 (0.95×) | 142,848 (same size) |
| Repeating 13-byte pattern | 64 KiB | Clang | 29.816 → 59.982 (2.01×) | 53.512 → 49.859 (0.93×) | 142,848 (same size) |
| Repeating 13-byte pattern | 256 KiB | GCC | 14.540 → 62.254 (4.28×) | 53.453 → 51.479 (0.96×) | 134,400 (same size) |
| Repeating 13-byte pattern | 256 KiB | Clang | 32.937 → 66.606 (2.02×) | 53.445 → 51.270 (0.96×) | 134,400 (same size) |
| All zeroes | 16 KiB | GCC | 10.422 → 23.926 (2.30×) | 45.365 → 65.359 (1.44×) | 153,600 (same size) |
| All zeroes | 16 KiB | Clang | 25.612 → 30.494 (1.19×) | 46.720 → 65.603 (1.40×) | 153,600 (same size) |
| All zeroes | 64 KiB | GCC | 10.944 → 52.458 (4.79×) | 50.594 → 67.400 (1.33×) | 136,704 (same size) |
| All zeroes | 64 KiB | Clang | 29.949 → 58.796 (1.96×) | 49.345 → 67.064 (1.36×) | 136,704 (same size) |
| All zeroes | 256 KiB | GCC | 14.583 → 63.676 (4.37×) | 51.740 → 71.415 (1.38×) | 132,864 (same size) |
| All zeroes | 256 KiB | Clang | 36.059 → 66.243 (1.84×) | 50.496 → 68.678 (1.36×) | 132,864 (same size) |

</details>

#### Kernel header and toolchain decode

| Workload | Block size | LZ4 v1.11.1 | fflz4 |
| --- | ---: | ---: | ---: |
| Linux kernel headers | 4 KiB | 6,305 | 6,537 |
| Linux kernel headers | 64 KiB | 6,550 | 6,699 |
| Linux kernel headers | 256 KiB | 7,437 | 7,572 |
| LLVM, Clang, and GDB binaries | 4 KiB | 5,792 | 5,786 |
| LLVM, Clang, and GDB binaries | 64 KiB | 6,081 | 6,284 |
| LLVM, Clang, and GDB binaries | 256 KiB | 6,866 | 6,915 |

These measurements are from fflz4 `f6f886b`. Throughput is decoded MB/s
on an AMD Ryzen 9 9950X3D, using GCC 16.2.1
with `-O2 -march=x86-64-v3 -mtune=znver5`. Each result is the median of
three runs. Both decoders read the same blocks encoded by LZ4 v1.11.1.
