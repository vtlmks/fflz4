# fflz4

fflz4 is a single-header C library for fast compression and decompression of
raw LZ4 blocks. It runs on x86-64 with AVX2 and exchanges blocks with upstream
LZ4. The header is MIT-licensed. See [fflz4.h](fflz4.h).

## Decode performance

| Workload | Block size | LZ4 v1.11.1 | fflz4 |
| --- | ---: | ---: | ---: |
| Linux kernel headers | 4 KiB | 6,305 | 6,537 |
| Linux kernel headers | 64 KiB | 6,550 | 6,699 |
| Linux kernel headers | 256 KiB | 7,437 | 7,572 |
| LLVM, Clang, and GDB binaries | 4 KiB | 5,792 | 5,786 |
| LLVM, Clang, and GDB binaries | 64 KiB | 6,081 | 6,284 |
| LLVM, Clang, and GDB binaries | 256 KiB | 6,866 | 6,915 |

Throughput is decoded MB/s on an AMD Ryzen 9 9950X3D, using GCC 16.2.1
with `-O2 -march=x86-64-v3 -mtune=znver5`. Each result is the median of
three runs. Both decoders read the same blocks encoded by LZ4 v1.11.1.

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
standard LZ4 blocks.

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
git clone --depth 1 --branch v1.11.1 https://github.com/lz4/lz4.git upstream-lz4
./build.sh
/tmp/fflz4-build/test_lz4
```

The tests check round trips and compatibility with upstream LZ4 in both
directions. Pass file paths to `test_lz4` to test your own data.
