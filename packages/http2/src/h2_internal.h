#ifndef MOSAIC_H2_INTERNAL_H
#define MOSAIC_H2_INTERNAL_H

#include <stddef.h>
#include <stdint.h>

#include "mosaic_h2.h"

typedef struct h2_header {
  char *name;
  size_t name_length;
  char *value;
  size_t value_length;
} h2_header;

typedef struct h2_message {
  int32_t stream_id;
  int is_request;
  int status;
  char *method;
  size_t method_length;
  char *path;
  size_t path_length;
  h2_header *headers;
  size_t header_count;
  unsigned char *body;
  size_t body_length;
} h2_message;

h2_message *h2_message_handle(mosaic_h2_message handle);
void h2_message_destroy(h2_message *message);

#endif
