// Copyright (c) 2026 Peter Fors
// SPDX-License-Identifier: MIT

#ifndef FFLZ4_H_INCLUDED
#define FFLZ4_H_INCLUDED

#include <stdint.h>

int fflz4_compress_bound(int input_size);
int fflz4_compress_fast(const char *src, char *dst, int src_size, int dst_capacity, int acceleration);
int fflz4_compress_default(const char *src, char *dst, int src_size, int dst_capacity);
int fflz4_decompress_safe(const char *src, char *dst, int compressed_size, int dst_capacity);

#endif

#if defined(FFLZ4_IMPLEMENTATION) && !defined(FFLZ4_IMPLEMENTATION_INCLUDED)
#define FFLZ4_IMPLEMENTATION_INCLUDED

#include <stddef.h>
#include <string.h>
#include <immintrin.h>

#ifndef FFLZ4_LARGE_HASH_EXTRA_BITS
#define FFLZ4_LARGE_HASH_EXTRA_BITS 0
#endif

#if FFLZ4_LARGE_HASH_EXTRA_BITS != 0 && FFLZ4_LARGE_HASH_EXTRA_BITS != 1 && FFLZ4_LARGE_HASH_EXTRA_BITS != 3
#error FFLZ4_LARGE_HASH_EXTRA_BITS must be 0, 1, or 3
#endif

#define FFLZ4__MAX_INPUT_SIZE 0x7e000000
#define FFLZ4__HASH_BITS 13
#define FFLZ4__HASH_SIZE (1u << FFLZ4__HASH_BITS)
#define FFLZ4__SMALL_BLOCK_MAX 192

enum fflz4_position_table {
	FFLZ4_POSITION_DENSE,
	FFLZ4_POSITION_SPARSE,
	FFLZ4_POSITION_SINGLE
};

static uint8_t fflz4__repeat_shuffle[6][32] = {
	{ 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1 },
	{ 0, 1, 2, 0, 1, 2, 0, 1, 2, 0, 1, 2, 0, 1, 2, 0, 1, 2, 0, 1, 2, 0, 1, 2, 0, 1, 2, 0, 1, 2, 0, 1 },
	{ 0, 1, 2, 3, 0, 1, 2, 3, 0, 1, 2, 3, 0, 1, 2, 3, 0, 1, 2, 3, 0, 1, 2, 3, 0, 1, 2, 3, 0, 1, 2, 3 },
	{ 0, 1, 2, 3, 4, 0, 1, 2, 3, 4, 0, 1, 2, 3, 4, 0, 1, 2, 3, 4, 0, 1, 2, 3, 4, 0, 1, 2, 3, 4, 0, 1 },
	{ 0, 1, 2, 3, 4, 5, 0, 1, 2, 3, 4, 5, 0, 1, 2, 3, 4, 5, 0, 1, 2, 3, 4, 5, 0, 1, 2, 3, 4, 5, 0, 1 },
	{ 0, 1, 2, 3, 4, 5, 6, 0, 1, 2, 3, 4, 5, 6, 0, 1, 2, 3, 4, 5, 6, 0, 1, 2, 3, 4, 5, 6, 0, 1, 2, 3 }
};

#if FFLZ4_LARGE_HASH_EXTRA_BITS == 0 && defined(__GNUC__) && !defined(__clang__) && defined(__tune_znver4__)
static uint8_t fflz4__compress_header[8][16] = {
	{ 128, 14, 15, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128 },
	{ 128, 0, 14, 15, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128 },
	{ 128, 0, 1, 14, 15, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128 },
	{ 128, 0, 1, 2, 14, 15, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128 },
	{ 128, 0, 1, 2, 3, 14, 15, 128, 128, 128, 128, 128, 128, 128, 128, 128 },
	{ 128, 0, 1, 2, 3, 4, 14, 15, 128, 128, 128, 128, 128, 128, 128, 128 },
	{ 128, 0, 1, 2, 3, 4, 5, 14, 15, 128, 128, 128, 128, 128, 128, 128 },
	{ 128, 0, 1, 2, 3, 4, 5, 6, 14, 15, 128, 128, 128, 128, 128, 128 },
};
#endif

static uint8_t fflz4__repeat_step[6] = { 32, 30, 32, 30, 30, 28 };

// [=]===^=[ fflz4_compress_bound ]==================================================[=]
int fflz4_compress_bound(int input_size) {
	if(input_size < 0 || input_size > FFLZ4__MAX_INPUT_SIZE) {
		return 0;
	}

	return input_size + input_size / 255 + 16;
}

// [=]===^=[ fflz4_hash_large ]======================================================[=]
// NOTE(peter): The tagged table prioritizes matches that extend beyond four bytes.
__attribute__((always_inline))
static inline uint32_t fflz4_hash_large(char *src, uint32_t *word, uint32_t extra_bits) {
	uint64_t key;

	memcpy(&key, src, sizeof(key));
	*word = (uint32_t)key;
	return (uint32_t)((key * (UINT64_C(0x9e3779b97f4a7c15) << (24 - extra_bits))) >> 32);

}

// [=]===^=[ fflz4_compress_block ]=================================================[=]
__attribute__((always_inline))
static inline int32_t fflz4_compress_block(char *src, char *dst, size_t input_size, size_t capacity, uint32_t acceleration, uint32_t limited, uint32_t tagged, uint32_t tagged_shift, uint32_t split_table, uint32_t extra_bits, enum fflz4_position_table table) {
	uint32_t short_positions = 0;

#if defined(__clang__) && FFLZ4_LARGE_HASH_EXTRA_BITS == 0
	short_positions = tagged && tagged_shift == 5;
#endif
	uint32_t reuse_word = FFLZ4_LARGE_HASH_EXTRA_BITS == 0 && tagged && extra_bits == 1;

	uint16_t positions[FFLZ4__HASH_SIZE];
	uint32_t entries[FFLZ4__HASH_SIZE];
	uint8_t tags[FFLZ4__HASH_SIZE];
	uint64_t occupied[FFLZ4__HASH_SIZE / 64];
	uint32_t mask_tag_miss = 0;

#if defined(__GNUC__) && !defined(__clang__)
	mask_tag_miss = split_table;
#endif

	size_t position = 1;
	size_t anchor = 0;
	size_t output = 0;
	size_t search = 1;

	if(input_size >= 13) {
		size_t search_limit = input_size - 12;
		size_t match_limit = input_size - 5;
		uint64_t large_word;
		uint32_t word;
		uint32_t product;
		uint32_t initial_hash = 0;

		if(split_table) {
			memset(positions, 0, sizeof(positions));
			memset(tags, 0, sizeof(tags));
			product = fflz4_hash_large(src, &word, extra_bits);
			tags[product >> (32 - FFLZ4__HASH_BITS)] = (uint8_t)(product >> (mask_tag_miss ? 8 : 0));

		} else if(tagged && !short_positions) {
			memset(entries, 0, sizeof(entries));
			product = fflz4_hash_large(src, &word, extra_bits);
			entries[product >> (32 - FFLZ4__HASH_BITS)] = product << 16;

		} else if(table == FFLZ4_POSITION_SPARSE) {
			memset(occupied, 0, sizeof(occupied));

		} else if(table == FFLZ4_POSITION_DENSE) {
			memset(positions, 0, sizeof(positions));

			if(short_positions) {
				product = fflz4_hash_large(src, &word, extra_bits);
				initial_hash = product >> (32 - FFLZ4__HASH_BITS);

			}
		}

		if(!tagged) {
			memcpy(&word, src + position, sizeof(word));
			product = word * 2654435761u;

		}

		while(position <= search_limit) {
			if(tagged) {
				product = fflz4_hash_large(src + position, &word, extra_bits);

				if(reuse_word) {
					memcpy(&large_word, src + position, sizeof(large_word)); // NOTE(peter): Keep the hash input live through the initial match extension.

				}

			}

			uint32_t previous_word;
			uint32_t previous;
			size_t next_position = 0;
			uint32_t next_word = 0;
			uint32_t next_product = 0;
			uint32_t hash = product >> (32 - FFLZ4__HASH_BITS);
			uint32_t key = product << 16;

			if(split_table) {
				previous = positions[hash];
				positions[hash] = (uint16_t)position;

				uint8_t tag = (uint8_t)(product >> (mask_tag_miss ? 8 : 0));
				uint8_t prior_tag = tags[hash];
				uint32_t equal_tag = prior_tag == tag;

				if(mask_tag_miss) {
					tags[hash] = tag;
					previous = equal_tag ? previous : (uint16_t)position; // NOTE(peter): Zero distance rejects a tag miss without loading the missed history.

				} else if(!equal_tag) {
					tags[hash] = tag;
					goto next_position;

				}

			} else if(tagged && !short_positions) {
				previous = entries[hash];
				entries[hash] = key | (uint16_t)position;

			} else if(table == FFLZ4_POSITION_SINGLE) {
				previous = 0;

			} else if(table == FFLZ4_POSITION_SPARSE) {
				uint64_t bit = UINT64_C(1) << (hash & 63);
				uint64_t bits = occupied[hash >> 6];
				previous = bits & bit ? positions[hash] : 0;
				occupied[hash >> 6] = bits | bit;
				positions[hash] = (uint16_t)position;

			} else {
				previous = positions[hash];
				positions[hash] = (uint16_t)position;

			}

			if(!tagged) {
				next_position = position + (search++ >> 4) + (size_t)acceleration;

				if(next_position <= search_limit) {
					memcpy(&next_word, src + next_position, sizeof(next_word));
					next_product = next_word * 2654435761u;

				}
			}

			if(!tagged || (previous ^ key) <= UINT16_MAX || short_positions || split_table) {
				size_t candidate = (uint16_t)previous;

				uint16_t offset = 1;

#if defined(__GNUC__) && !defined(__clang__) && defined(__tune_znver5__) && FFLZ4_LARGE_HASH_EXTRA_BITS == 0
				if(tagged && !short_positions && tagged_shift != 5) { // NOTE(peter): The 64 KiB path stores absolute positions.
#else
				if(tagged && !short_positions) {
#endif
#if defined(__clang__)
					if(split_table) {
						uint32_t distance = (uint32_t)position - (uint32_t)candidate;
						offset = (uint16_t)distance;
						candidate += distance & 0xffff0000u; // NOTE(peter): Borrow selects the previous 64 KiB window when the saved position is ahead of the current low word.

					} else {
						offset = (uint16_t)(position - candidate);
						candidate = position - offset;

					}
#else
					offset = (uint16_t)(position - candidate);
					candidate = position - offset;
#endif

				}

				uint64_t first_difference = 0;

				if(reuse_word) {
					uint64_t history_word;

					memcpy(&history_word, src + candidate, sizeof(history_word));
					first_difference = large_word ^ history_word;
					previous_word = (uint32_t)history_word;

				} else {
					memcpy(&previous_word, src + candidate, sizeof(previous_word));

				}

				// NOTE(peter): Unseeded slots with a zero tag used source position zero as the candidate.
				if(previous_word == word && offset && (!short_positions || src[position + 4] == src[candidate + 4] || (!candidate && (uint16_t)product == 0 && hash != initial_hash))) {
					size_t literal_length;
					size_t match_length = 4;
					size_t match_code;
					size_t extension;

					if(reuse_word && first_difference) {
						match_length = (size_t)__builtin_ctzll(first_difference) >> 3;
						goto match_end;

					}

					while(position + match_length + 8 <= match_limit) {
						uint64_t current_word;
						uint64_t match_word;

						memcpy(&current_word, src + position + match_length, sizeof(current_word));
						memcpy(&match_word, src + candidate + match_length, sizeof(match_word));

						if(current_word != match_word) {
							uint64_t difference = current_word ^ match_word;

#if defined(__clang__)
							__asm__("" : "+r"(difference)); // NOTE(peter): Clang otherwise uses tzcnt to advance the matching loop.
#endif
							match_length += (size_t)__builtin_ctzll(difference) >> 3;
#if FFLZ4_LARGE_HASH_EXTRA_BITS == 3

							if(tagged) {
								goto match_end;

							}

#elif FFLZ4_LARGE_HASH_EXTRA_BITS == 0 && defined(__GNUC__) && !defined(__clang__) && defined(__tune_znver4__)

							if(tagged && tagged_shift == 4 && !extra_bits) {
								goto match_end;

							}

#endif
							if(split_table) {
								goto match_end;

							}

							break;
						}

						match_length += 8;

						if(tagged && __builtin_expect(match_length == 28, 0)) {
							while(position + match_length + 32 <= match_limit) {
								__m256i current = _mm256_loadu_si256((__m256i *)(src + position + match_length));
								__m256i history = _mm256_loadu_si256((__m256i *)(src + candidate + match_length));
								uint32_t equal = (uint32_t)_mm256_movemask_epi8(_mm256_cmpeq_epi8(current, history));

								if(equal != UINT32_MAX) {
									uint32_t difference = ~equal;

#if defined(__clang__)
									__asm__("" : "+r"(difference));
#endif
									match_length += (size_t)__builtin_ctz(difference);
									goto match_end;

								}

								match_length += 32;

							}
						}
					}

					while(position + match_length < match_limit && src[position + match_length] == src[candidate + match_length]) {
						++match_length;
					}

				match_end:
					if(tagged && (extra_bits || short_positions) && position > anchor && candidate) {
						size_t back = src[position - 1] == src[candidate - 1];
						position -= back;
						candidate -= back;
						match_length += back;

					}

					literal_length = position - anchor;
					match_code = match_length - 4;

					if(short_positions && limited && !literal_length && match_code < 15 && capacity - output >= 4) {
						uint32_t distance = (uint16_t)(position - candidate);
						uint32_t sequence = (distance << 8) | (uint32_t)match_code;

						memcpy(dst + output, &sequence, sizeof(sequence));
						output += 3;
						goto emitted;

					}

					if(limited) {
						size_t required = 1 + literal_length + 2;

						required += literal_length >= 15 ? 1 + (literal_length - 15) / 255 : 0;
						required += match_code >= 15 ? 1 + (match_code - 15) / 255 : 0;

						if(required > capacity - output) {
							return 0;
						}
					}

#if FFLZ4_LARGE_HASH_EXTRA_BITS == 0 && defined(__GNUC__) && !defined(__clang__) && defined(__tune_znver4__)
					if(split_table && !limited && literal_length <= 7 && match_code < 15) {
						__m128i bytes = _mm_loadl_epi64((__m128i *)(src + anchor));
						__m128i shuffle = _mm_loadu_si128((__m128i *)fflz4__compress_header[literal_length]);
						uint16_t distance = (uint16_t)(position - candidate);
						uint32_t token = (uint32_t)((literal_length << 4) | match_code);
						bytes = _mm_insert_epi16(bytes, distance, 7);
						bytes = _mm_or_si128(_mm_shuffle_epi8(bytes, shuffle), _mm_cvtsi32_si128((int32_t)token));

						_mm_storeu_si128((__m128i *)(dst + output), bytes); // NOTE(peter): The compression bound leaves 16 bytes beyond any emitted prefix.
						output += literal_length + 3;
						goto emitted;

					}
#endif

					dst[output++] = (char)((literal_length < 15 ? literal_length : 15) << 4 | (match_code < 15 ? match_code : 15));

					if(literal_length >= 15) {
						extension = literal_length - 15;

						if(extension >= 255) {
							uint32_t count = (uint32_t)extension / 255;

							memset(dst + output, 255, count);
							output += count;
							extension -= count * 255;

						}

						dst[output++] = (char)extension;
					}

					if(tagged && !limited) {
						if(literal_length <= 8) {
							memcpy(dst + output, src + anchor, 8);

						} else if(literal_length <= 16) {
							memcpy(dst + output, src + anchor, 8);
							memcpy(dst + output + literal_length - 8, src + anchor + literal_length - 8, 8);

						} else {
							memcpy(dst + output, src + anchor, literal_length);

						}

						output += literal_length;

					} else if(literal_length) {
						if(literal_length <= 8 && (!limited || capacity - output >= 8)) {
							uint64_t literal_word;

							memcpy(&literal_word, src + anchor, 8);
							memcpy(dst + output, &literal_word, 8);

						} else if(literal_length > 8 && literal_length <= 16) {
							uint64_t first;
							uint64_t last;

							memcpy(&first, src + anchor, 8);
							memcpy(&last, src + anchor + literal_length - 8, 8);
							memcpy(dst + output, &first, 8);
							memcpy(dst + output + literal_length - 8, &last, 8);

						} else {
							memcpy(dst + output, src + anchor, literal_length);
						}

						output += literal_length;
					}

					uint16_t distance = (uint16_t)(position - candidate);

					memcpy(dst + output, &distance, sizeof(distance));
					output += sizeof(distance);

					if(match_code >= 15) {
						extension = match_code - 15;

						if(extension >= 255) {
							uint32_t count = (uint32_t)extension / 255;

							memset(dst + output, 255, count);
							output += count;
							extension -= count * 255;

						}

						dst[output++] = (char)extension;
					}

				emitted:
					position += match_length;
					anchor = position;
					search = 1;

					if(position <= search_limit) {
						uint32_t previous_hash_word;

						if(tagged) {
							uint32_t previous_product = fflz4_hash_large(src + position - 1, &previous_hash_word, extra_bits);
							uint32_t previous_hash = previous_product >> (32 - FFLZ4__HASH_BITS);

							if(split_table) {
								positions[previous_hash] = (uint16_t)(position - 1);
								tags[previous_hash] = (uint8_t)(previous_product >> (mask_tag_miss ? 8 : 0));

							} else if(short_positions) {
								positions[previous_hash] = (uint16_t)(position - 1);

							} else {
								entries[previous_hash] = (previous_product << 16) | (uint16_t)(position - 1);

							}

						} else {
							memcpy(&previous_hash_word, src + position - 1, sizeof(previous_hash_word));
							uint32_t previous_product = previous_hash_word * 2654435761u;
							uint32_t previous_hash = previous_product >> (32 - FFLZ4__HASH_BITS);

							if(table == FFLZ4_POSITION_SPARSE) {
								occupied[previous_hash >> 6] |= UINT64_C(1) << (previous_hash & 63);

							}

							positions[previous_hash] = (uint16_t)(position - 1);

						}

						if(!tagged) {
							memcpy(&word, src + position, sizeof(word));
							product = word * 2654435761u;

						}
					}

					continue;
				}
			}

		next_position:
			if(tagged) {
				position += (search++ >> tagged_shift) + (size_t)acceleration;

			} else {
				position = next_position;
				word = next_word;
				product = next_product;

			}
		}
	}

	size_t literal_length = input_size - anchor;

	if(limited) {
		size_t required = 1 + literal_length + (literal_length >= 15 ? 1 + (literal_length - 15) / 255 : 0);

		if(required > capacity - output) {
			return 0;
		}
	}

	dst[output++] = (char)((literal_length < 15 ? literal_length : 15) << 4);

	if(literal_length >= 15) {
		size_t extension = literal_length - 15;

		if(extension >= 255) {
			uint32_t count = (uint32_t)extension / 255;

			memset(dst + output, 255, count);
			output += count;
			extension -= count * 255;

		}

		dst[output++] = (char)extension;

	}

	if(literal_length) {
		memcpy(dst + output, src + anchor, literal_length);
		output += literal_length;
	}

	return (int)output;
}

#if defined(__clang__) && FFLZ4_LARGE_HASH_EXTRA_BITS == 0
// [=]===^=[ fflz4_compress_short_tagged ]===================================================[=]
__attribute__((noinline))
static int32_t fflz4_compress_short_tagged(char *src, char *dst, size_t input_size, size_t capacity, uint32_t acceleration, uint32_t limited) {
	if(acceleration == 1 && !limited) {
		return fflz4_compress_block(src, dst, input_size, capacity, 1, 0, 1, 5, 0, FFLZ4_LARGE_HASH_EXTRA_BITS, FFLZ4_POSITION_DENSE);

	}

	return fflz4_compress_block(src, dst, input_size, capacity, acceleration, limited, 1, 5, 0, FFLZ4_LARGE_HASH_EXTRA_BITS, FFLZ4_POSITION_DENSE);

}

#endif

#if FFLZ4_LARGE_HASH_EXTRA_BITS == 0
enum fflz4_block_mode {
	FFLZ4_BLOCK_SPLIT,
	FFLZ4_BLOCK_PACKED,
	FFLZ4_BLOCK_ONE_BIT
};

// [=]===^=[ fflz4_sample_block ]=====================================================[=]
__attribute__((always_inline))
static inline enum fflz4_block_mode fflz4_sample_block(char *source, uint32_t detect_lane) {
	__m256i first = _mm256_loadu_si256((__m256i *)source);
	__m256i second = _mm256_loadu_si256((__m256i *)(source + 64));

	if(detect_lane) {
		uint32_t first_equal = (uint32_t)_mm256_movemask_epi8(_mm256_cmpeq_epi8(first, _mm256_srli_si256(first, 2)));
		uint32_t second_equal = (uint32_t)_mm256_movemask_epi8(_mm256_cmpeq_epi8(second, _mm256_srli_si256(second, 2)));
		uint32_t even = __builtin_popcount(first_equal & 0x15551555u) + __builtin_popcount(second_equal & 0x15551555u);
		uint32_t odd = __builtin_popcount(first_equal & 0x2aaa2aaau) + __builtin_popcount(second_equal & 0x2aaa2aaau);

		if((even >= 18 && odd <= 4) || (odd >= 18 && even <= 4)) {
			return FFLZ4_BLOCK_ONE_BIT;

		}
	}

	uint32_t high = (uint32_t)__builtin_popcount((uint32_t)_mm256_movemask_epi8(first)) + (uint32_t)__builtin_popcount((uint32_t)_mm256_movemask_epi8(second));

	first = _mm256_cmpeq_epi8(first, _mm256_srli_si256(first, 1));
	second = _mm256_cmpeq_epi8(second, _mm256_srli_si256(second, 1));

	uint32_t repeat = (uint32_t)__builtin_popcount((uint32_t)_mm256_movemask_epi8(first)) + (uint32_t)__builtin_popcount((uint32_t)_mm256_movemask_epi8(second));
	return high >= 18 && high <= 46 && repeat < 3 ? FFLZ4_BLOCK_PACKED : FFLZ4_BLOCK_SPLIT;

}

// [=]===^=[ fflz4_compress_one_bit ]================================================[=]
// NOTE(peter): Keep the one-bit loop's cache-line placement independent of the preceding encoder's size.
#if defined(__clang__)
__attribute__((noinline, aligned(64)))
#else
__attribute__((noinline))
#endif
static int32_t fflz4_compress_one_bit(char *src, char *dst, size_t input_size, size_t capacity, uint32_t limited) {
	if(limited) {
		return fflz4_compress_block(src, dst, input_size, capacity, 1, 1, 1, 4, 0, 1, FFLZ4_POSITION_DENSE);

	}

	return fflz4_compress_block(src, dst, input_size, capacity, 1, 0, 1, 4, 0, 1, FFLZ4_POSITION_DENSE);

}

// [=]===^=[ fflz4_compress_split ]===================================================[=]
__attribute__((noinline, aligned(64), section(".text.fflz4_split")))
static int32_t fflz4_compress_split(char *src, char *dst, size_t input_size, size_t capacity, uint32_t acceleration, uint32_t limited) {
	if(acceleration == 1 && !limited) {
		return fflz4_compress_block(src, dst, input_size, capacity, 1, 0, 1, 4, 1, FFLZ4_LARGE_HASH_EXTRA_BITS, FFLZ4_POSITION_DENSE);

	}

	return fflz4_compress_block(src, dst, input_size, capacity, acceleration, limited, 1, 4, 1, FFLZ4_LARGE_HASH_EXTRA_BITS, FFLZ4_POSITION_DENSE);

}

#endif

// [=]===^=[ fflz4_compress_large ]===================================================[=]
// NOTE(peter): Outlining the tagged paths keeps the small-block search loop compact.
#if defined(__clang__) && FFLZ4_LARGE_HASH_EXTRA_BITS == 0
__attribute__((aligned(64)))
#endif
__attribute__((noinline))
static int32_t fflz4_compress_large(char *src, char *dst, size_t input_size, size_t capacity, uint32_t acceleration, uint32_t limited) {
#if !(defined(__clang__) && FFLZ4_LARGE_HASH_EXTRA_BITS == 0)
	if(input_size <= 65536) {
#if defined(__GNUC__) && !defined(__clang__) && defined(__tune_znver5__) && FFLZ4_LARGE_HASH_EXTRA_BITS == 0
		if(__builtin_expect(acceleration == 1 && !limited, 1)) {
#else
		if(acceleration == 1 && !limited) {
#endif
			return fflz4_compress_block(src, dst, input_size, capacity, 1, 0, 1, 5, 0, FFLZ4_LARGE_HASH_EXTRA_BITS, FFLZ4_POSITION_DENSE);

		}

		return fflz4_compress_block(src, dst, input_size, capacity, acceleration, limited, 1, 5, 0, FFLZ4_LARGE_HASH_EXTRA_BITS, FFLZ4_POSITION_DENSE);

	}
#endif

	if(acceleration == 1 && !limited) {
		return fflz4_compress_block(src, dst, input_size, capacity, 1, 0, 1, 4, 0, FFLZ4_LARGE_HASH_EXTRA_BITS, FFLZ4_POSITION_DENSE);

	}

	return fflz4_compress_block(src, dst, input_size, capacity, acceleration, limited, 1, 4, 0, FFLZ4_LARGE_HASH_EXTRA_BITS, FFLZ4_POSITION_DENSE);

}

// [=]===^=[ fflz4_compress_small ]======================================================[=]
__attribute__((noinline))
static int32_t fflz4_compress_small(char *src, char *dst, size_t input_size, size_t capacity, int32_t acceleration, uint32_t limited) {
	if(input_size == 13) {
		return fflz4_compress_block(src, dst, 13, capacity, 1, limited, 0, 4, 0, 0, FFLZ4_POSITION_SINGLE);

	}

	uint32_t step = acceleration <= 1 ? 1u : (uint32_t)acceleration;
	return fflz4_compress_block(src, dst, input_size, capacity, step, limited, 0, 4, 0, 0, FFLZ4_POSITION_SPARSE);

}

// [=]===^=[ fflz4_compress_fast ]===================================================[=]
int fflz4_compress_fast(const char *src, char *dst, int src_size, int dst_capacity, int acceleration) {
	if(src_size < 0 || dst_capacity < 0 || src_size > FFLZ4__MAX_INPUT_SIZE || (src_size && !src) || !dst) {
		return 0;

	}

	uint32_t limited = dst_capacity < src_size + src_size / 255 + 16;

	if((uint32_t)(src_size - 13) <= FFLZ4__SMALL_BLOCK_MAX - 13) {
		return fflz4_compress_small((char *)src, dst, (size_t)src_size, (size_t)dst_capacity, acceleration, limited);

	}

	if(acceleration <= 1 && !limited) {
		if(src_size > 32768) {
#if defined(__clang__) && FFLZ4_LARGE_HASH_EXTRA_BITS == 0
			if(src_size <= 65536) {
				return fflz4_compress_short_tagged((char *)src, dst, (size_t)src_size, (size_t)dst_capacity, 1, 0);

			}
#endif
#if FFLZ4_LARGE_HASH_EXTRA_BITS == 0
			if(src_size > 65536) {
				enum fflz4_block_mode mode = fflz4_sample_block((char *)src, 1);

				if(mode == FFLZ4_BLOCK_ONE_BIT) {
					return fflz4_compress_one_bit((char *)src, dst, (size_t)src_size, (size_t)dst_capacity, 0);

				} else if(mode == FFLZ4_BLOCK_SPLIT) {
					return fflz4_compress_split((char *)src, dst, (size_t)src_size, (size_t)dst_capacity, 1, 0);

				}
			}
#endif
			return fflz4_compress_large((char *)src, dst, (size_t)src_size, (size_t)dst_capacity, 1, 0);

		}

		return fflz4_compress_block((char *)src, dst, (size_t)src_size, (size_t)dst_capacity, 1, 0, 0, 4, 0, FFLZ4_LARGE_HASH_EXTRA_BITS, FFLZ4_POSITION_DENSE);

	}

	uint32_t step = acceleration < 1 ? 1u : (uint32_t)acceleration;

	if(step > 65537) {
		step = 65537;

	}

	if(src_size > 32768) {
#if defined(__clang__) && FFLZ4_LARGE_HASH_EXTRA_BITS == 0
		if(src_size <= 65536) {
			return fflz4_compress_short_tagged((char *)src, dst, (size_t)src_size, (size_t)dst_capacity, step, limited);

		}
#endif
#if FFLZ4_LARGE_HASH_EXTRA_BITS == 0
		if(src_size > 65536) {
			enum fflz4_block_mode mode = fflz4_sample_block((char *)src, step == 1);

			if(mode == FFLZ4_BLOCK_ONE_BIT) {
				return fflz4_compress_one_bit((char *)src, dst, (size_t)src_size, (size_t)dst_capacity, limited);

			} else if(mode == FFLZ4_BLOCK_SPLIT) {
				return fflz4_compress_split((char *)src, dst, (size_t)src_size, (size_t)dst_capacity, step, limited);

			}
		}
#endif
		return fflz4_compress_large((char *)src, dst, (size_t)src_size, (size_t)dst_capacity, step, limited);

	}

	return fflz4_compress_block((char *)src, dst, (size_t)src_size, (size_t)dst_capacity, step, limited, 0, 4, 0, FFLZ4_LARGE_HASH_EXTRA_BITS, FFLZ4_POSITION_DENSE);

}

// [=]===^=[ fflz4_compress_default ]================================================[=]
int fflz4_compress_default(const char *src, char *dst, int src_size, int dst_capacity) {
	return fflz4_compress_fast(src, dst, src_size, dst_capacity, 1);
}

// [=]===^=[ fflz4_copy_match_repeat ]==============================================[=]
__attribute__((noinline))
static void fflz4_copy_match_repeat(uint8_t *target, size_t offset, size_t length) {
	uint8_t *match = target - offset;
	size_t window = length >= 8192 ? 2048 : 512;

	if(offset < window) {
		size_t covered = offset;

		// NOTE(peter): Doubling the initialized prefix widens the repeat distance without changing its phase.
		do {
			memcpy(target, match, covered);
			target += covered;
			length -= covered;
			covered += covered;

		} while(covered < window);
	}

	__asm__ volatile("rep movsb" : "+D"(target), "+S"(match), "+c"(length) :: "memory");

}

// [=]===^=[ fflz4_copy_match_exact ]===============================================[=]
// NOTE(peter): Outlining exact copies keeps their branches outside the padded loop.
__attribute__((noinline))
static void fflz4_copy_match_exact(uint8_t *target, size_t offset, size_t length) {
	if(__builtin_expect(length >= 2048, 0)) {
		fflz4_copy_match_repeat(target, offset, length);
		return;

	}

	uint8_t *match = target - offset;
	uint8_t *end = target + length;

	if(offset >= 32 && length >= 32) {
		uint8_t *last = end - 32;

		while(target < last) {
			_mm256_storeu_si256((__m256i *)target, _mm256_loadu_si256((__m256i *)match));
			target += 32;
			match += 32;

		}

		_mm256_storeu_si256((__m256i *)last, _mm256_loadu_si256((__m256i *)(last - offset)));

	} else if(offset >= 16 && length >= 16) {
		uint8_t *last = end - 16;

		while(target < last) {
			_mm_storeu_si128((__m128i *)target, _mm_loadu_si128((__m128i *)match));
			target += 16;
			match += 16;

		}

		_mm_storeu_si128((__m128i *)last, _mm_loadu_si128((__m128i *)(last - offset)));

	} else if(length >= 8) {
		uint8_t *last = end - 8;

		while(target < last) {
			memcpy(target, match, 8);
			target += 8;
			match += 8;

		}

		memcpy(last, last - offset, 8);

	} else {
		memcpy(target, match, 4);
		memcpy(end - 4, end - offset - 4, 4);

	}
}

// [=]===^=[ fflz4_copy_tiny ]======================================================[=]
__attribute__((always_inline))
static inline void fflz4_copy_tiny(uint8_t *dst, uint8_t *src, size_t length) {
	if(length >= 8) {
		uint64_t head;
		uint64_t tail;

		memcpy(&head, src, 8);
		memcpy(&tail, src + length - 8, 8);
		memcpy(dst, &head, 8);
		memcpy(dst + length - 8, &tail, 8);

	} else if(length >= 4) {
		uint32_t head;
		uint32_t tail;

		memcpy(&head, src, 4);
		memcpy(&tail, src + length - 4, 4);
		memcpy(dst, &head, 4);
		memcpy(dst + length - 4, &tail, 4);

	} else if(length >= 2) {
		uint16_t head;
		uint16_t tail;

		memcpy(&head, src, 2);
		memcpy(&tail, src + length - 2, 2);
		memcpy(dst, &head, 2);
		memcpy(dst + length - 2, &tail, 2);

	} else {
		*dst = *src;

	}
}

#if defined(__GNUC__) && !defined(__clang__) && defined(__tune_znver5__)
static uint8_t fflz4__short_match_shuffle[7][16] = {
	{ 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
	{ 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1 },
	{ 0, 1, 2, 0, 1, 2, 0, 1, 2, 0, 1, 2, 0, 1, 2, 0 },
	{ 0, 1, 2, 3, 0, 1, 2, 3, 0, 1, 2, 3, 0, 1, 2, 3 },
	{ 0, 1, 2, 3, 4, 0, 1, 2, 3, 4, 0, 1, 2, 3, 4, 0 },
	{ 0, 1, 2, 3, 4, 5, 0, 1, 2, 3, 4, 5, 0, 1, 2, 3 },
	{ 0, 1, 2, 3, 4, 5, 6, 0, 1, 2, 3, 4, 5, 6, 0, 1 },
};
#endif

// [=]===^=[ fflz4_decompress_tail ]===============================================[=]
__attribute__((noinline))
static int fflz4_decompress_tail(uint8_t *src, uint8_t *dst, size_t input_size, size_t capacity, size_t input, size_t output, size_t last_match, uint32_t independent) {
	while(input < input_size) {
		uint8_t token = src[input++];
		size_t literal_length = token >> 4;

		if(literal_length == 15) {
			uint8_t extension;

			do {
				if(input == input_size) {
					return -1;
				}

				extension = src[input++];
				literal_length += extension;
			} while(extension == 255);
		}

		if(literal_length > capacity - output || literal_length > input_size - input) {
			return -1;
		}

		if(literal_length) {
			uint8_t *literal_source = src + input;
			uint8_t *literal_target = dst + output;
			size_t remaining = literal_length;

			if(literal_length < 15) {
				fflz4_copy_tiny(literal_target, literal_source, literal_length);

			} else if(independent && remaining <= 32 && capacity - output >= 32 && input_size - input >= 32) {
				_mm256_storeu_si256((__m256i *)literal_target, _mm256_loadu_si256((__m256i *)literal_source));

			} else if(independent) {
				memcpy(literal_target, literal_source, literal_length);

			} else {
				memmove(literal_target, literal_source, literal_length);
			}

			input += literal_length;
			output += literal_length;
		}

		if(input == input_size) {
			if((output >= 5 && literal_length < 5) || output - last_match < 12) {
				return -1;
			}

			return (int)output;
		}

		if(input_size - input < 2) {
			return -1;
		}

		uint16_t offset;

		memcpy(&offset, src + input, sizeof(offset));
		input += 2;

		if(!offset || offset > output) {
			return -1;
		}

		size_t match_length = (token & 15) + 4;

		if((token & 15) == 15) {
			uint8_t extension;

			do {
				if(input == input_size) {
					return -1;
				}

				extension = src[input++];
				match_length += extension;
			} while(extension == 255);
		}

		if(match_length > capacity - output) {
			return -1;
		}

		last_match = output;

		uint8_t *target = dst + output;
		uint8_t *match = target - offset;
		size_t remaining = match_length;

		if(offset >= 8) {
			if(match_length <= offset && match_length <= 16) {
				fflz4_copy_tiny(target, match, match_length);

			} else {
				fflz4_copy_match_exact(target, offset, match_length);

			}

			output += match_length;
			continue;

		} else if(offset == 1 && remaining >= 32) {
			memset(target, match[0], remaining);
			remaining = 0;

		} else if(__builtin_expect(remaining >= 16384, 0)) {
			fflz4_copy_match_repeat(target, offset, remaining);
			remaining = 0;

		} else if(remaining >= 32) {
			uint64_t seed = 0;

			for(size_t i = 0; i < offset; ++i) {
				seed |= (uint64_t)match[i] << (i * 8);
			}

			__m256i pattern = _mm256_shuffle_epi8(_mm256_broadcastsi128_si256(_mm_cvtsi64_si128((int64_t)seed)), _mm256_loadu_si256((__m256i *)fflz4__repeat_shuffle[offset - 2]));
			size_t step = fflz4__repeat_step[offset - 2];

			while(remaining >= 32) {
				_mm256_storeu_si256((__m256i *)target, pattern);
				target += step;
				remaining -= step;
			}
		}

		while(remaining) {
			*target = *(target - offset);
			++target;
			--remaining;

		}

		output += match_length;
	}

	return -1;

}

#if defined(__clang__)
#define FFLZ4__DEC_EXPECT(condition, expected) __builtin_expect((condition), (expected))
#define FFLZ4__DEC_OUTPUT_POINTER(base, position) ((base) + (position))
#define FFLZ4__DEC_OUTPUT_OFFSET(base, position) (position)
#else
#define FFLZ4__DEC_EXPECT(condition, expected) (condition)
#define FFLZ4__DEC_OUTPUT_POINTER(base, position) (position)
#define FFLZ4__DEC_OUTPUT_OFFSET(base, position) ((size_t)((position) - (base)))
#endif

#if defined(__GNUC__) && !defined(__clang__) && defined(__tune_znver4__)
#define FFLZ4__DEC_LOOKAHEAD 1
#else
#define FFLZ4__DEC_LOOKAHEAD 0
#endif

// [=]===^=[ fflz4_decompress_safe ]=================================================[=]
int fflz4_decompress_safe(const char *src, char *dst, int compressed_size, int dst_capacity) {
	if(compressed_size <= 0 || dst_capacity < 0 || !src || (dst_capacity && !dst)) {
		return -1;
	}

	size_t input_size = (size_t)compressed_size;
	size_t capacity = (size_t)dst_capacity;
	uintptr_t source_address = (uintptr_t)src;
	uintptr_t target_address = (uintptr_t)dst;
	uint32_t independent = source_address < target_address ? target_address - source_address >= input_size : source_address - target_address >= capacity;

	if(independent && input_size >= 18 && capacity >= 32) {
		uint8_t *source = (uint8_t *)src;
		uint8_t *destination = (uint8_t *)dst;

		if(FFLZ4__DEC_EXPECT(input_size > capacity && input_size >= 64 && *source >= 240, 0)) {
			// NOTE(peter): Each full extension accounts for 255 output bytes and one input byte.
			size_t extended_size = input_size + 239;
			size_t extension_count = extended_size >> 8;
			uint8_t final_byte = (uint8_t)extended_size;
			size_t literal_size = input_size - extension_count - 1;

			if(final_byte != 255 && source[extension_count] == final_byte && literal_size <= capacity) {
				__m256i all_ones = _mm256_set1_epi8(-1);
				uint8_t *prefix = source + 1;
				uint8_t *last_extension = source + extension_count;

				while(last_extension - prefix > 32) {
					__m256i bytes = _mm256_loadu_si256((__m256i *)prefix);

					if((uint32_t)_mm256_movemask_epi8(_mm256_cmpeq_epi8(bytes, all_ones)) != UINT32_MAX) {
						break;

					}

					prefix += 32;

				}

				size_t remaining = (size_t)(last_extension - prefix);

				if(remaining <= 32) {
					__m256i bytes = _mm256_loadu_si256((__m256i *)prefix);
					uint32_t equal = (uint32_t)_mm256_movemask_epi8(_mm256_cmpeq_epi8(bytes, all_ones));
					uint32_t needed = (uint32_t)((UINT64_C(1) << remaining) - 1);

					if((equal & needed) == needed) {
						memcpy(destination, last_extension + 1, literal_size);
						return (int)literal_size;

					}
				}
			}
		}

		uint8_t *read = source;
#if defined(__clang__)
		size_t output = 0;
		uint8_t *input_limit = source + input_size - 18;
		size_t output_limit = capacity - 32;
#else
		uint8_t *output = destination;
		uint8_t *input_limit = source + input_size - 18;
		uint8_t *output_limit = destination + capacity - 32;
#endif
#if FFLZ4__DEC_LOOKAHEAD
		size_t last_match = SIZE_MAX - 11; // NOTE(peter): Before the first match, output - last_match is at least 12.
		uint32_t fast_token = *read;
#else
		uint8_t *last = NULL;
#endif

		while(1) {
#if !defined(__clang__)
			__asm__("" : "+r"(input_limit), "+r"(output_limit)); // NOTE(peter): GCC otherwise reloads a loop bound from the stack.
#endif

			if(read > input_limit || output > output_limit) {
				break;

			}

#if !FFLZ4__DEC_LOOKAHEAD
			uint32_t fast_token = *read;
#endif
			size_t literal_count = fast_token >> 4;
			uint8_t *literal_start = read + 1;

			if(FFLZ4__DEC_EXPECT(fast_token < 240, 1)) {
				_mm_storeu_si128((__m128i *)FFLZ4__DEC_OUTPUT_POINTER(destination, output), _mm_loadu_si128((__m128i *)literal_start));

			} else {
				uint8_t extension = *literal_start++;
				literal_count += extension;

				while(extension == 255) {
					if(literal_start == input_limit + 18) {
						return -1;

					}

					extension = *literal_start++;
					literal_count += extension;

				}

				size_t input_left = (size_t)((input_limit + 18) - literal_start);
				size_t output_left = (size_t)(output_limit - output) + 32;

				if(literal_count >= input_left) {
					if(literal_count != input_left || literal_count > output_left) {
						return -1;

					}

					memcpy(FFLZ4__DEC_OUTPUT_POINTER(destination, output), literal_start, literal_count);
					return (int)(FFLZ4__DEC_OUTPUT_OFFSET(destination, output) + literal_count);

				}

				if(input_left - literal_count < 4 || literal_count + 64 > output_left) {
					break;

				}

				if(literal_count <= 64 && (input_limit + 18) - literal_start >= 32) {
					size_t tail = literal_count > 32 ? literal_count - 32 : 0;

					_mm256_storeu_si256((__m256i *)FFLZ4__DEC_OUTPUT_POINTER(destination, output), _mm256_loadu_si256((__m256i *)literal_start));
					_mm256_storeu_si256((__m256i *)(FFLZ4__DEC_OUTPUT_POINTER(destination, output) + tail), _mm256_loadu_si256((__m256i *)(literal_start + tail)));

				} else {
					memcpy(FFLZ4__DEC_OUTPUT_POINTER(destination, output), literal_start, literal_count);

				}
			}

			read = literal_start + literal_count;
			output += literal_count;

			uint16_t control;

			memcpy(&control, read, sizeof(control));
			size_t offset = control;
			read += 2;

			if((size_t)offset - 1 >= FFLZ4__DEC_OUTPUT_OFFSET(destination, output)) {
				return -1;

			}

			size_t match_length = (fast_token & 15) + 4;
			uint8_t *target = FFLZ4__DEC_OUTPUT_POINTER(destination, output);
			uint8_t *match = target - offset;

			if(FFLZ4__DEC_EXPECT(match_length == 19, 0)) {
				uint8_t extension;

				do {
					if(read == input_limit + 18) {
						return -1;

					}

					extension = *read++;
					match_length += extension;

				} while(extension == 255);

				if(match_length > (size_t)(output_limit - output) + 32) {
					return -1;

				}

#if FFLZ4__DEC_LOOKAHEAD
				last_match = FFLZ4__DEC_OUTPUT_OFFSET(destination, output);
#else
				last = target;
#endif

				if(offset >= 32 && output_limit - output >= 32 && ((size_t)(output_limit - output) + 32) - match_length >= 31) {
#if !defined(__clang__)
					if(__builtin_expect(match_length >= 2048 && offset < 256, 0)) { // NOTE(peter): Dispatch before vector setup preserves GCC's short-match loop.
						fflz4_copy_match_repeat(target, offset, match_length);
						output += match_length;
#if FFLZ4__DEC_LOOKAHEAD
						goto next_token;
#else
						continue;
#endif

					}
#endif

					uint8_t *end = target + match_length;

					_mm256_storeu_si256((__m256i *)target, _mm256_loadu_si256((__m256i *)match));
					_mm256_storeu_si256((__m256i *)(target + 32), _mm256_loadu_si256((__m256i *)(match + 32)));
					target += 64;
					match += 64;

					if(target < end) {
#if defined(__clang__)
						uint32_t use_exact_copy = __builtin_expect(match_length >= 2112, 0);
#else
						uint32_t use_exact_copy = 0;
#endif

						if(use_exact_copy) {
							fflz4_copy_match_repeat(target, offset, match_length - 64);

						} else {
							do {
								_mm256_storeu_si256((__m256i *)target, _mm256_loadu_si256((__m256i *)match));
								target += 32;
								match += 32;

							} while(target < end);
						}
					}

				} else if(offset >= match_length) {
					memcpy(target, match, match_length);

				} else if(offset >= 8) {
					fflz4_copy_match_exact(target, offset, match_length);

				} else if(offset == 1) {
					memset(target, match[0], match_length);

				} else if(__builtin_expect(match_length >= 16384, 0)) {
					fflz4_copy_match_repeat(target, offset, match_length);

				} else {
					size_t remaining = match_length;

					if(remaining >= 32) {
						uint64_t seed = 0;

						for(size_t i = 0; i < offset; ++i) {
							seed |= (uint64_t)match[i] << (i * 8);
						}

						__m256i pattern = _mm256_shuffle_epi8(_mm256_broadcastsi128_si256(_mm_cvtsi64_si128((int64_t)seed)), _mm256_loadu_si256((__m256i *)fflz4__repeat_shuffle[offset - 2]));
						size_t step = fflz4__repeat_step[offset - 2];

						while(remaining >= 32) {
							_mm256_storeu_si256((__m256i *)target, pattern);
							target += step;
							remaining -= step;

						}

						match = target - offset;

					}

					for(size_t i = 0; i < remaining; ++i) {
						target[i] = match[i];

					}
				}

				output += match_length;
#if FFLZ4__DEC_LOOKAHEAD
				goto next_token;
#else
				continue;
#endif

			}

#if FFLZ4__DEC_LOOKAHEAD
			fast_token = *read; // NOTE(peter): Both literal paths leave at least one byte after the offset.
			last_match = FFLZ4__DEC_OUTPUT_OFFSET(destination, output);
#else
			last = target;
#endif

#if defined(__GNUC__) && !defined(__clang__) && (defined(__tune_znver4__) || defined(__tune_znver5__))
			if(__builtin_expect(offset >= match_length, 1)) {
				uint16_t tail;

				memcpy(&tail, match + 16, sizeof(tail)); // NOTE(peter): Any overlap beyond the match only affects padding.
				_mm_storeu_si128((__m128i *)target, _mm_loadu_si128((__m128i *)match));
				memcpy(target + 16, &tail, sizeof(tail));

			} else if(offset >= 8) {
#else
			if(offset >= 8) {
#endif
				uint64_t first;
				uint64_t second;

				memcpy(&first, match, 8);
				memcpy(target, &first, 8);
				memcpy(&second, match + 8, 8);
				memcpy(target + 8, &second, 8);

				uint16_t third;

				memcpy(&third, match + 16, 2);
				memcpy(target + 16, &third, 2);

#if defined(__GNUC__) && !defined(__clang__) && defined(__tune_znver5__)
			} else {
				__m128i bytes = _mm_loadu_si128((__m128i *)match);
				__m128i mask = _mm_loadu_si128((__m128i *)fflz4__short_match_shuffle[offset - 1]);
				__m128i pattern = _mm_shuffle_epi8(bytes, mask);
				uint16_t tail;

				_mm_storeu_si128((__m128i *)target, pattern);
				memcpy(&tail, match + 16 - (offset == 1), sizeof(tail)); // NOTE(peter): Offset one would otherwise read the unwritten byte at target[16].

				if(match_length > 16) {
					memcpy(target + 16, &tail, sizeof(tail));

				}
			}
#else
			} else if(offset == 1) {
				uint64_t fill = (uint64_t)match[0] * 0x0101010101010101ULL;
				uint16_t tail = (uint16_t)match[0] * 0x0101u;

				memcpy(target, &fill, 8);
				memcpy(target + 8, &fill, 8);
				memcpy(target + 16, &tail, 2);

#if defined(__clang__)
			} else if((size_t)(target - destination) >= 8 && output <= output_limit) {
				uint64_t seed;

				memcpy(&seed, target - 8, 8);
				seed >>= (8 - offset) * 8;
				__m256i pattern = _mm256_shuffle_epi8(_mm256_broadcastsi128_si256(_mm_cvtsi64_si128((int64_t)seed)), _mm256_loadu_si256((__m256i *)fflz4__repeat_shuffle[offset - 2]));

				_mm256_storeu_si256((__m256i *)target, pattern);

			} else {
				for(size_t i = 0; i < match_length; ++i) {
					target[i] = match[i];

				}
			}
#else
			} else {
				__m128i bytes = _mm_loadu_si128((__m128i *)match);
				__m128i mask = _mm_loadu_si128((__m128i *)fflz4__repeat_shuffle[offset - 2]);
				__m128i pattern = _mm_shuffle_epi8(bytes, mask);

				_mm_storeu_si128((__m128i *)target, pattern);

				if(match_length > 16) {
					uint16_t tail;

					memcpy(&tail, match + 16, 2);
					memcpy(target + 16, &tail, 2);

				}
			}
#endif
#endif

			output += match_length;
#if FFLZ4__DEC_LOOKAHEAD
			continue;
next_token:
			if(read == input_limit + 18) {
				break;

			}

			fast_token = *read;
#endif

		}

#if !FFLZ4__DEC_LOOKAHEAD
		size_t last_match = SIZE_MAX - 11; // NOTE(peter): Before the first match, output - last_match is at least 12.

		if(last) {
			last_match = (size_t)(last - destination);

		}
#endif

		return fflz4_decompress_tail(source, destination, input_size, capacity, (size_t)(read - source), FFLZ4__DEC_OUTPUT_OFFSET(destination, output), last_match, independent);

	}

	return fflz4_decompress_tail((uint8_t *)src, (uint8_t *)dst, input_size, capacity, 0, 0, SIZE_MAX - 11, independent);

}

#undef FFLZ4__DEC_EXPECT
#undef FFLZ4__DEC_OUTPUT_POINTER
#undef FFLZ4__DEC_OUTPUT_OFFSET
#undef FFLZ4__DEC_LOOKAHEAD

#endif
