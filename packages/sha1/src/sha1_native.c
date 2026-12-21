#include "sha1_native.h"

#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#define MOSAIC_SHA1_HAVE_WINDOWS
#include <bcrypt.h>

struct Sha1Context {
  BCRYPT_ALG_HANDLE algorithm;
  BCRYPT_HASH_HANDLE hash;
  unsigned char *object;
};

static long long handle_of(void *pointer) { return (long long)(size_t)pointer; }

static void *pointer_of(long long handle) { return (void *)(size_t)handle; }

static void release_context(struct Sha1Context *context) {
  if (context == NULL) {
    return;
  }
  if (context->hash != NULL) {
    BCryptDestroyHash(context->hash);
  }
  free(context->object);
  if (context->algorithm != NULL) {
    BCryptCloseAlgorithmProvider(context->algorithm, 0);
  }
  free(context);
}

mosaic_sha1_hasher mosaic_sha1_hasher_new(void) {
  struct Sha1Context *context =
      (struct Sha1Context *)calloc(1, sizeof(struct Sha1Context));
  if (context == NULL) {
    return 0;
  }
  NTSTATUS status = BCryptOpenAlgorithmProvider(&context->algorithm,
                                                BCRYPT_SHA1_ALGORITHM, NULL, 0);
  if (status < 0) {
    release_context(context);
    return 0;
  }
  DWORD object_length = 0;
  DWORD result = 0;
  status = BCryptGetProperty(context->algorithm, BCRYPT_OBJECT_LENGTH,
                             (PUCHAR)&object_length, sizeof(object_length),
                             &result, 0);
  if (status < 0 || object_length == 0) {
    release_context(context);
    return 0;
  }
  context->object = (unsigned char *)malloc(object_length);
  if (context->object == NULL) {
    release_context(context);
    return 0;
  }
  status = BCryptCreateHash(context->algorithm, &context->hash, context->object,
                            object_length, NULL, 0, 0);
  if (status < 0) {
    release_context(context);
    return 0;
  }
  return handle_of(context);
}

int mosaic_sha1_hasher_update(mosaic_sha1_hasher hasher,
                              const unsigned char *data, size_t length) {
  struct Sha1Context *context = (struct Sha1Context *)pointer_of(hasher);
  if (context == NULL || (data == NULL && length != 0)) {
    return -1;
  }
  while (length > 0) {
    ULONG chunk = length > 0x7fffffffU ? 0x7fffffffU : (ULONG)length;
    if (BCryptHashData(context->hash, (PUCHAR)data, chunk, 0) < 0) {
      return -1;
    }
    data += chunk;
    length -= (size_t)chunk;
  }
  return 0;
}

int mosaic_sha1_hasher_final(mosaic_sha1_hasher hasher, unsigned char *out) {
  struct Sha1Context *context = (struct Sha1Context *)pointer_of(hasher);
  if (context == NULL || out == NULL) {
    return -1;
  }
  int status = BCryptFinishHash(context->hash, out, 20, 0) < 0 ? -1 : 0;
  release_context(context);
  return status;
}

void mosaic_sha1_hasher_free(mosaic_sha1_hasher hasher) {
  release_context((struct Sha1Context *)pointer_of(hasher));
}

int mosaic_sha1_hash(const unsigned char *data, size_t length,
                     unsigned char *out) {
  mosaic_sha1_hasher hasher = mosaic_sha1_hasher_new();
  if (hasher == 0) {
    return -1;
  }
  if (mosaic_sha1_hasher_update(hasher, data, length) != 0) {
    mosaic_sha1_hasher_free(hasher);
    return -1;
  }
  return mosaic_sha1_hasher_final(hasher, out);
}

#elif defined(__APPLE__)
#include <CommonCrypto/CommonDigest.h>

struct Sha1Context {
  CC_SHA1_CTX state;
};

static long long handle_of(void *pointer) { return (long long)(size_t)pointer; }

static void *pointer_of(long long handle) { return (void *)(size_t)handle; }

mosaic_sha1_hasher mosaic_sha1_hasher_new(void) {
  struct Sha1Context *context =
      (struct Sha1Context *)malloc(sizeof(struct Sha1Context));
  if (context == NULL) {
    return 0;
  }
  if (CC_SHA1_Init(&context->state) != 1) {
    free(context);
    return 0;
  }
  return handle_of(context);
}

int mosaic_sha1_hasher_update(mosaic_sha1_hasher hasher,
                              const unsigned char *data, size_t length) {
  struct Sha1Context *context = (struct Sha1Context *)pointer_of(hasher);
  if (context == NULL || (data == NULL && length != 0)) {
    return -1;
  }
  while (length > 0) {
    CC_LONG chunk = length > 0xffffffffULL ? 0xffffffffU : (CC_LONG)length;
    if (CC_SHA1_Update(&context->state, data, chunk) != 1) {
      return -1;
    }
    data += chunk;
    length -= (size_t)chunk;
  }
  return 0;
}

int mosaic_sha1_hasher_final(mosaic_sha1_hasher hasher, unsigned char *out) {
  struct Sha1Context *context = (struct Sha1Context *)pointer_of(hasher);
  if (context == NULL || out == NULL) {
    return -1;
  }
  int status = CC_SHA1_Final(out, &context->state) == 1 ? 0 : -1;
  free(context);
  return status;
}

void mosaic_sha1_hasher_free(mosaic_sha1_hasher hasher) {
  free(pointer_of(hasher));
}

int mosaic_sha1_hash(const unsigned char *data, size_t length,
                     unsigned char *out) {
  mosaic_sha1_hasher hasher = mosaic_sha1_hasher_new();
  if (hasher == 0) {
    return -1;
  }
  if (mosaic_sha1_hasher_update(hasher, data, length) != 0) {
    mosaic_sha1_hasher_free(hasher);
    return -1;
  }
  return mosaic_sha1_hasher_final(hasher, out);
}

#elif defined(__linux__)
#include <errno.h>
#include <sys/socket.h>
#include <unistd.h>

#ifndef AF_ALG
#define AF_ALG 38
#endif

struct MosaicSockaddrAlg {
  unsigned short family;
  unsigned char type[14];
  unsigned int feat;
  unsigned int mask;
  unsigned char name[64];
};

struct Sha1Context {
  int algorithm;
  int operation;
};

static long long handle_of(void *pointer) { return (long long)(size_t)pointer; }

static void *pointer_of(long long handle) { return (void *)(size_t)handle; }

static void release_context(struct Sha1Context *context) {
  if (context == NULL) {
    return;
  }
  if (context->operation >= 0) {
    close(context->operation);
  }
  if (context->algorithm >= 0) {
    close(context->algorithm);
  }
  free(context);
}

mosaic_sha1_hasher mosaic_sha1_hasher_new(void) {
  int descriptor = socket(AF_ALG, SOCK_SEQPACKET, 0);
  if (descriptor < 0) {
    return 0;
  }
  struct MosaicSockaddrAlg address;
  memset(&address, 0, sizeof(address));
  address.family = (unsigned short)AF_ALG;
  memcpy(address.type, "hash", 5);
  memcpy(address.name, "sha1", 5);
  if (bind(descriptor, (struct sockaddr *)&address, sizeof(address)) != 0) {
    close(descriptor);
    return 0;
  }
  int operation = accept(descriptor, NULL, NULL);
  if (operation < 0) {
    close(descriptor);
    return 0;
  }
  struct Sha1Context *context =
      (struct Sha1Context *)malloc(sizeof(struct Sha1Context));
  if (context == NULL) {
    close(operation);
    close(descriptor);
    return 0;
  }
  context->algorithm = descriptor;
  context->operation = operation;
  return handle_of(context);
}

int mosaic_sha1_hasher_update(mosaic_sha1_hasher hasher,
                              const unsigned char *data, size_t length) {
  struct Sha1Context *context = (struct Sha1Context *)pointer_of(hasher);
  if (context == NULL || (data == NULL && length != 0)) {
    return -1;
  }
  size_t offset = 0;
  while (offset < length) {
    ssize_t written =
        send(context->operation, data + offset, length - offset, MSG_MORE);
    if (written < 0) {
      if (errno == EINTR) {
        continue;
      }
      return -1;
    }
    if (written == 0) {
      return -1;
    }
    offset += (size_t)written;
  }
  return 0;
}

int mosaic_sha1_hasher_final(mosaic_sha1_hasher hasher, unsigned char *out) {
  struct Sha1Context *context = (struct Sha1Context *)pointer_of(hasher);
  if (context == NULL || out == NULL) {
    return -1;
  }
  send(context->operation, NULL, 0, 0);
  size_t offset = 0;
  while (offset < 20) {
    ssize_t received = read(context->operation, out + offset, 20 - offset);
    if (received < 0) {
      if (errno == EINTR) {
        continue;
      }
      release_context(context);
      return -1;
    }
    if (received == 0) {
      release_context(context);
      return -1;
    }
    offset += (size_t)received;
  }
  release_context(context);
  return 0;
}

void mosaic_sha1_hasher_free(mosaic_sha1_hasher hasher) {
  release_context((struct Sha1Context *)pointer_of(hasher));
}

int mosaic_sha1_hash(const unsigned char *data, size_t length,
                     unsigned char *out) {
  mosaic_sha1_hasher hasher = mosaic_sha1_hasher_new();
  if (hasher == 0) {
    return -1;
  }
  if (mosaic_sha1_hasher_update(hasher, data, length) != 0) {
    mosaic_sha1_hasher_free(hasher);
    return -1;
  }
  return mosaic_sha1_hasher_final(hasher, out);
}

#else
#include <sha1.h>

struct Sha1Context {
  SHA1_CTX state;
};

static long long handle_of(void *pointer) { return (long long)(size_t)pointer; }

static void *pointer_of(long long handle) { return (void *)(size_t)handle; }

mosaic_sha1_hasher mosaic_sha1_hasher_new(void) {
  struct Sha1Context *context =
      (struct Sha1Context *)malloc(sizeof(struct Sha1Context));
  if (context == NULL) {
    return 0;
  }
  SHA1Init(&context->state);
  return handle_of(context);
}

int mosaic_sha1_hasher_update(mosaic_sha1_hasher hasher,
                              const unsigned char *data, size_t length) {
  struct Sha1Context *context = (struct Sha1Context *)pointer_of(hasher);
  if (context == NULL || (data == NULL && length != 0)) {
    return -1;
  }
  SHA1Update(&context->state, data, (unsigned int)length);
  return 0;
}

int mosaic_sha1_hasher_final(mosaic_sha1_hasher hasher, unsigned char *out) {
  struct Sha1Context *context = (struct Sha1Context *)pointer_of(hasher);
  if (context == NULL || out == NULL) {
    return -1;
  }
  SHA1Final(out, &context->state);
  free(context);
  return 0;
}

void mosaic_sha1_hasher_free(mosaic_sha1_hasher hasher) {
  free(pointer_of(hasher));
}

int mosaic_sha1_hash(const unsigned char *data, size_t length,
                     unsigned char *out) {
  mosaic_sha1_hasher hasher = mosaic_sha1_hasher_new();
  if (hasher == 0) {
    return -1;
  }
  if (mosaic_sha1_hasher_update(hasher, data, length) != 0) {
    mosaic_sha1_hasher_free(hasher);
    return -1;
  }
  return mosaic_sha1_hasher_final(hasher, out);
}

#endif
