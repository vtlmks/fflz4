// Copyright (c) 2026 Peter Fors
// SPDX-License-Identifier: MIT

#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifndef FFLZ4_SOURCE
#define FFLZ4_SOURCE "upstream-lz4/lib/lz4.c"
#endif

#if defined(FFLZ4_CANDIDATE)
#define FFLZ4_IMPLEMENTATION
#include "fflz4.h"
#if defined(FFLZ4_REFERENCE_ENCODER)
#include FFLZ4_SOURCE
#define BENCH_COMPRESS_BOUND LZ4_compressBound
#define BENCH_COMPRESS_FAST LZ4_compress_fast
#else
#define BENCH_COMPRESS_BOUND fflz4_compress_bound
#define BENCH_COMPRESS_FAST fflz4_compress_fast
#endif
#define BENCH_DECOMPRESS_SAFE fflz4_decompress_safe
#else
#include FFLZ4_SOURCE
#define BENCH_COMPRESS_BOUND LZ4_compressBound
#define BENCH_COMPRESS_FAST LZ4_compress_fast
#define BENCH_DECOMPRESS_SAFE LZ4_decompress_safe
#endif

#ifndef BENCH_ACCELERATION
#define BENCH_ACCELERATION 1
#endif

struct block {
	size_t encoded_offset;
	int input_size;
	int compressed_size;
};

static volatile uint64_t sink;

// [=]===^=[ main ]=========================================================[=]
int main(int argc, char **argv) {
	if(argc != 5 || (strcmp(argv[1], "compress") != 0 && strcmp(argv[1], "decompress") != 0)) {
		fprintf(stderr, "Usage: %s compress|decompress FILE BLOCK_SIZE ITERATIONS\n", argv[0]);
		return 1;
	}

	char *end;
	uint32_t whole = strcmp(argv[3], "whole") == 0;
	uint64_t block_size = strtoull(argv[3], &end, 10);

	if(!whole && (end == argv[3] || *end != 0 || (block_size != 4096 && block_size != 16384 && block_size != 65536 && block_size != 262144))) {
		fprintf(stderr, "BLOCK_SIZE must be 4096, 16384, 65536, 262144, or whole\n");
		return 1;
	}

	uint64_t iterations = strtoull(argv[4], &end, 10);
	if(end == argv[4] || *end != 0 || iterations == 0 || iterations > 100000) {
		fprintf(stderr, "ITERATIONS must be between 1 and 100000\n");
		return 1;
	}

	int exit_code = 1;
	FILE *file = fopen(argv[2], "rb");
	if(file) {
		if(fseek(file, 0, SEEK_END) == 0) {
			long file_length = ftell(file);
			if(file_length > 0 && fseek(file, 0, SEEK_SET) == 0) {
				size_t length = (size_t)file_length;

				if(whole) {
					if(length > 0x7e000000u) {
						fprintf(stderr, "Input exceeds the LZ4 block size limit\n");
						fclose(file);
						return 1;

					}

					block_size = length;

				}

				size_t block_count = (length + block_size - 1) / block_size;
				size_t bound = (size_t)BENCH_COMPRESS_BOUND((int)block_size);
				if(block_count <= SIZE_MAX / bound && block_count <= SIZE_MAX / sizeof(struct block)) {
					uint8_t *source = malloc(length);
					if(source) {
						if(fread(source, 1, length, file) == length) {
							char *encoded = malloc(block_count * bound);
							if(encoded) {
								uint8_t *decoded = malloc(length);
								if(decoded) {
									struct block *blocks = malloc(block_count * sizeof(struct block));
									if(blocks) {
										size_t total_compressed = 0;
										uint32_t valid = 1;
										for(size_t i = 0; i < block_count; ++i) {
											size_t offset = i * block_size;
											int count = (int)((length - offset < block_size) ? length - offset : block_size);
											int packed = BENCH_COMPRESS_FAST((char *)source + offset, encoded + total_compressed, count, (int)bound, BENCH_ACCELERATION);
											int unpacked = packed > 0 ? BENCH_DECOMPRESS_SAFE(encoded + total_compressed, (char *)decoded + offset, packed, count) : -1;
											if(unpacked != count || memcmp(source + offset, decoded + offset, (size_t)count) != 0) {
												fprintf(stderr, "Block %zu failed preparation or validation: packed=%d unpacked=%d\n", i, packed, unpacked);
												for(size_t mismatch = 0; mismatch < (size_t)count; ++mismatch) {
													if(source[offset + mismatch] != decoded[offset + mismatch]) {
														fprintf(stderr, "First difference at %zu: expected=%02x actual=%02x\n", mismatch, source[offset + mismatch], decoded[offset + mismatch]);
														break;
													}
												}
												valid = 0;
												break;
											}

											blocks[i].encoded_offset = total_compressed;
											blocks[i].input_size = count;
											blocks[i].compressed_size = packed;
											total_compressed += (size_t)packed;
										}

										if(valid) {
											for(size_t i = 0; i < block_count; ++i) {
												size_t offset = i * block_size;
												int count = BENCH_DECOMPRESS_SAFE(encoded + blocks[i].encoded_offset, (char *)decoded + offset, blocks[i].compressed_size, blocks[i].input_size);
												if(count != blocks[i].input_size || memcmp(source + offset, decoded + offset, (size_t)count) != 0) {
													fprintf(stderr, "Packed block %zu failed validation\n", i);
													valid = 0;
													break;
												}
											}
										}

										if(valid) {
											struct timespec start;
											struct timespec finish;
											uint64_t check = 0;
											if(clock_gettime(CLOCK_MONOTONIC, &start) == 0) {
												if(strcmp(argv[1], "compress") == 0) {
													for(uint64_t repeat = 0; repeat < iterations; ++repeat) {
														for(size_t i = 0; i < block_count; ++i) {
															int packed = BENCH_COMPRESS_FAST((char *)source + i * block_size, encoded + blocks[i].encoded_offset, blocks[i].input_size, (int)bound, BENCH_ACCELERATION);
															check += (uint32_t)packed + (uint8_t)encoded[blocks[i].encoded_offset];
														}
													}

												} else {
													for(uint64_t repeat = 0; repeat < iterations; ++repeat) {
														for(size_t i = 0; i < block_count; ++i) {
															int count = BENCH_DECOMPRESS_SAFE(encoded + blocks[i].encoded_offset, (char *)decoded + i * block_size, blocks[i].compressed_size, blocks[i].input_size);
															check += (uint32_t)count + decoded[i * block_size] + decoded[i * block_size + count - 1];
														}
													}
												}

												if(clock_gettime(CLOCK_MONOTONIC, &finish) == 0) {
													sink = check;
													double seconds = (double)(finish.tv_sec - start.tv_sec) + (double)(finish.tv_nsec - start.tv_nsec) / 1000000000.0;
													double megabytes = (double)length * (double)iterations / 1000000.0;
													printf("mode=%s file=%s block=%llu acceleration=%u input=%zu ratio=%.3f iterations=%llu seconds=%.6f MB/s=%.1f packed=%zu check=%llu\n", argv[1], argv[2], (unsigned long long)block_size, BENCH_ACCELERATION, length, (double)length / (double)total_compressed, (unsigned long long)iterations, seconds, megabytes / seconds, total_compressed, (unsigned long long)sink);
													exit_code = 0;
												} else {
													perror("clock_gettime");
												}

											} else {
												perror("clock_gettime");
											}
										}

										free(blocks);

									} else {
										perror("malloc blocks");
									}

									free(decoded);

								} else {
									perror("malloc decoded");
								}

								free(encoded);

							} else {
								perror("malloc encoded");
							}

						} else {
							perror(argv[2]);
						}

						free(source);

					} else {
						perror("malloc source");
					}

				} else {
					fprintf(stderr, "Input is too large\n");
				}

			} else {
				fprintf(stderr, "Input must be a nonempty seekable file\n");
			}

		} else {
			perror(argv[2]);
		}

		if(fclose(file) != 0) {
			perror(argv[2]);
			exit_code = 1;
		}

	} else {
		perror(argv[2]);
	}

	return exit_code;
}
