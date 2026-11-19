// Copyright (c) 2026 Peter Fors
// SPDX-License-Identifier: MIT

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

static uint8_t buffer[65536];
static uint8_t pattern[4096];

// [=]===^=[ write_file ]===================================================[=]
static uint32_t write_file(char *directory, char *name, uint32_t mode, uint64_t size) {
	char path[4096];
	int length = snprintf(path, sizeof(path), "%s/%s", directory, name);
	if(length < 0 || (size_t)length >= sizeof(path)) {
		fprintf(stderr, "Output path is too long\n");
		return 1;
	}

	FILE *file = fopen(path, "wb");
	if(file) {
		uint64_t position = 0;
		uint64_t state = 0x4d595df4d0f33173;
		while(position < size) {
			size_t count = sizeof(buffer);
			if(size - position < count) {
				count = (size_t)(size - position);
			}

			for(size_t i = 0; i < count; ++i) {
				if(mode == 0) {
					state ^= state >> 12;
					state ^= state << 25;
					state ^= state >> 27;
					buffer[i] = (uint8_t)((state * 0x2545f4914f6cdd1d) >> 56);

				} else {
					buffer[i] = pattern[(position + i) & 4095];
				}
			}

			if(fwrite(buffer, 1, count, file) != count) {
				perror(path);
				fclose(file);
				return 1;
			}

			position += count;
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
	if(argc != 3) {
		fprintf(stderr, "Usage: %s OUTPUT_DIRECTORY SIZE_MIB\n", argv[0]);
		return 1;
	}

	char *end;
	uint64_t mib = strtoull(argv[2], &end, 10);
	if(end == argv[2] || *end != 0 || mib == 0 || mib > 1024) {
		fprintf(stderr, "SIZE_MIB must be between 1 and 1024\n");
		return 1;
	}

	uint64_t state = 0x9e3779b97f4a7c15;
	for(size_t i = 0; i < sizeof(pattern); ++i) {
		state ^= state >> 12;
		state ^= state << 25;
		state ^= state >> 27;
		pattern[i] = (uint8_t)((state * 0x2545f4914f6cdd1d) >> 56);
	}

	if(write_file(argv[1], "random.bin", 0, mib * 1048576)) {
		return 1;
	}

	if(write_file(argv[1], "periodic.bin", 1, mib * 1048576)) {
		return 1;
	}

	return 0;
}
