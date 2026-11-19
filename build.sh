#!/bin/sh
# Copyright (c) 2026 Peter Fors
# SPDX-License-Identifier: MIT

set -eu

cd "$(dirname "$0")"
mkdir -p /tmp/fflz4-build
cc -std=c99 -O2 -Wall -Wextra generate_corpus.c -o /tmp/fflz4-build/generate_corpus
cc -std=c99 -O2 -Wall -Wextra -march=x86-64-v3 -mtune=znver5 test_lz4.c -o /tmp/fflz4-build/test_lz4
cc -std=c99 -O2 -Wall -Wextra bench_lz4.c -o /tmp/fflz4-build/bench_lz4
cc -std=c99 -O2 -Wall -Wextra -march=x86-64-v3 -mtune=znver5 -DFFLZ4_CANDIDATE bench_lz4.c -o /tmp/fflz4-build/bench_fflz4
cc -std=c99 -O2 -Wall -Wextra -march=x86-64-v3 -mtune=znver5 -DFFLZ4_CANDIDATE -DFFLZ4_REFERENCE_ENCODER bench_lz4.c -o /tmp/fflz4-build/bench_fflz4_reference_stream
