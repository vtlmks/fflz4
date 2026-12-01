# Copyright (c) 2026 Peter Fors
# SPDX-License-Identifier: MIT

import argparse
from pathlib import Path


def replace_once(source, marker, replacement):
	if source.count(marker) != 1:
		raise SystemExit(f"Expected one lzbench insertion point for {marker.strip()!r}")
	return source.replace(marker, replacement, 1)


parser = argparse.ArgumentParser(description="Register fflz4 in the pinned lzbench source tree.")
parser.add_argument("lzbench", type=Path, help="path to a fresh lzbench source tree")
bench = parser.parse_args().lzbench / "bench"

signature = "int64_t lzbench_fflz4_compress(char *inbuf, size_t insize, char *outbuf, size_t outsize, codec_options_t *options)"
definition = 'extern "C" {\n#include "fflz4.h"\n}\n\n' + signature + """ {
	return fflz4_compress_default(inbuf, outbuf, insize, outsize);

}

"""
registration = '    { "fflz4",      "fflz4 default",           "LZ77",                        0,   0,    0,  BENCH_POOL_MT, lzbench_fflz4_compress,      lzbench_lz4_decompress,        NULL,                    NULL },\n'

codecs = bench / "lz_codecs.cpp"
declarations = bench / "codecs.h"
registry = bench / "lzbench.h"
compress_marker = "int64_t lzbench_lz4_compress("
entry_marker = '    { "lz4",'

codecs_source = replace_once(codecs.read_text(), compress_marker, definition + compress_marker)
declarations_source = replace_once(declarations.read_text(), "    " + compress_marker, "    " + signature + ";\n    " + compress_marker)
registry_source = replace_once(registry.read_text(), entry_marker, registration + entry_marker)
registry_source = replace_once(registry_source, '"lz4 1.11.0"', '"lz4 707de205"')

codecs.write_text(codecs_source)
declarations.write_text(declarations_source)
registry.write_text(registry_source)
