#ifndef MOSAIC_SHA1_NATIVE_H
#define MOSAIC_SHA1_NATIVE_H

#include <stddef.h>

typedef long long mosaic_sha1_hasher;

mosaic_sha1_hasher mosaic_sha1_hasher_new(void);
int mosaic_sha1_hasher_update(mosaic_sha1_hasher hasher,
                              const unsigned char *data, size_t length);
int mosaic_sha1_hasher_final(mosaic_sha1_hasher hasher, unsigned char *out);
void mosaic_sha1_hasher_free(mosaic_sha1_hasher hasher);
int mosaic_sha1_hash(const unsigned char *data, size_t length,
                     unsigned char *out);

#endif
