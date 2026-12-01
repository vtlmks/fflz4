// Copyright (c) 2026 Peter Fors
// SPDX-License-Identifier: MIT

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#ifndef FFLZ4_SOURCE
#define FFLZ4_SOURCE "upstream-lz4/lib/lz4.c"
#endif

#include FFLZ4_SOURCE

#define FFLZ4_IMPLEMENTATION
#include "fflz4.h"

enum { BLOCK_MAX = 262144, COMPRESSED_MAX = LZ4_COMPRESSBOUND(BLOCK_MAX) };

static uint8_t input[BLOCK_MAX];
static uint8_t output[BLOCK_MAX];
static char compressed[COMPRESSED_MAX];
static char reference[COMPRESSED_MAX];
static LZ4_stream_t reference_state;

// [=]===^=[ verify_block ]=================================================[=]
static uint32_t verify_block(uint8_t *source, uint32_t size) {
	int packed = fflz4_compress_default((char *)source, compressed, (int)size, fflz4_compress_bound((int)size));
	if(packed <= 0) {
		fprintf(stderr, "Compression failed at %u bytes\n", size);
		return 1;
	}

	int expected = LZ4_compress_fast_extState(&reference_state, (char *)source, reference, (int)size, COMPRESSED_MAX, 1);
	if(expected <= 0) {
		fprintf(stderr, "Reference compression failed at %u bytes\n", size);
		return 1;
	}

	int decoded = LZ4_decompress_safe(compressed, (char *)output, packed, (int)size);
	if(decoded != (int)size || memcmp(source, output, size) != 0) {
		fprintf(stderr, "Reference decoder rejected fflz4 output at %u bytes\n", size);
		return 1;
	}

	memset(output, 0xa5, size);
	decoded = fflz4_decompress_safe(compressed, (char *)output, packed, (int)size);
	if(decoded != (int)size || memcmp(source, output, size) != 0) {
		fprintf(stderr, "fflz4 round trip failed at %u bytes (decoded %d, packed %d)\n", size, decoded, packed);
		for(size_t mismatch = 0; mismatch < size; ++mismatch) {
			if(source[mismatch] != output[mismatch]) {
				fprintf(stderr, "First difference at %zu: expected=%02x actual=%02x\n", mismatch, source[mismatch], output[mismatch]);
				break;
			}
		}
		return 1;
	}

	memset(output, 0xa5, size);
	decoded = fflz4_decompress_safe(reference, (char *)output, expected, (int)size);
	if(decoded != (int)size || memcmp(source, output, size) != 0) {
		fprintf(stderr, "fflz4 decoder rejected reference output at %u bytes\n", size);
		return 1;
	}

	return 0;
}

// [=]===^=[ verify_file ]==================================================[=]
static uint32_t verify_file(char *path) {
	FILE *file = fopen(path, "rb");
	if(file) {
		uint32_t sizes[] = { 4096, 16384, 65536, 262144 };
		for(size_t block = 0; block < sizeof(sizes) / sizeof(sizes[0]); ++block) {
			if(fseek(file, 0, SEEK_SET) != 0) {
				perror(path);
				fclose(file);
				return 1;
			}

			uint64_t blocks = 0;
			while(1) {
				size_t count = fread(input, 1, sizes[block], file);
				if(count == 0) {
					break;
				}

				if(verify_block(input, (uint32_t)count)) {
					fclose(file);
					return 1;
				}

				++blocks;
			}

			if(ferror(file)) {
				perror(path);
				fclose(file);
				return 1;
			}

			printf("%s: %u-byte blocks, %llu checked\n", path, sizes[block], (unsigned long long)blocks);
		}

		if(fclose(file) == 0) {
			return 0;
		}

		perror(path);
		return 1;

	} else {
		perror(path);
	}

	return 1;
}

// [=]===^=[ main ]=========================================================[=]
int main(int argc, char **argv) {
	uint32_t sizes[] = { 0, 1, 15, 16, 17, 4095, 4096, 4097, 16384, 65536, 262144 };
	for(uint32_t mode = 0; mode < 4; ++mode) {
		uint64_t state = 0x4d595df4d0f33173;
		for(size_t i = 0; i < sizeof(input); ++i) {
			if(mode == 0) {
				input[i] = 0;

			} else if(mode == 1) {
				input[i] = (uint8_t)(i & 31);

			} else {
				state ^= state >> 12;
				state ^= state << 25;
				state ^= state >> 27;
				input[i] = mode == 3 && (i & 1) ? 7 : (uint8_t)((state * 0x2545f4914f6cdd1d) >> 56);
			}
		}

		for(size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); ++i) {
			if(verify_block(input, sizes[i])) {
				return 1;
			}

			int exact = fflz4_compress_default((char *)input, reference, (int)sizes[i], fflz4_compress_bound((int)sizes[i]));
			int tight = exact > 0 ? fflz4_compress_default((char *)input, compressed, (int)sizes[i], exact) : 0;

			if(exact <= 0 || tight != exact || memcmp(reference, compressed, (size_t)exact) != 0 || (exact > 1 && fflz4_compress_default((char *)input, compressed, (int)sizes[i], exact - 1) != 0)) {
				fprintf(stderr, "Capacity handling failed at %u bytes\n", sizes[i]);
				return 1;
			}

			int packed = fflz4_compress_fast((char *)input, compressed, (int)sizes[i], COMPRESSED_MAX, 8);
			int decoded = packed > 0 ? LZ4_decompress_safe(compressed, (char *)output, packed, (int)sizes[i]) : -1;

			if(decoded != (int)sizes[i] || memcmp(input, output, sizes[i]) != 0) {
				fprintf(stderr, "Acceleration 8 failed at %u bytes\n", sizes[i]);
				return 1;
			}
		}
	}

	for(int i = 1; i < argc; ++i) {
		if(verify_file(argv[i])) {
			return 1;
		}
	}

	printf("All LZ4 round trips passed\n");
	return 0;
}
