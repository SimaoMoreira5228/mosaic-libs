#include "h2_internal.h"
#include "mosaic_h2.h"

#include <nghttp2/nghttp2.h>
#include <stdlib.h>
#include <string.h>

h2_message *h2_message_handle(mosaic_h2_message handle) {
  return (h2_message *)(intptr_t)handle;
}

void h2_message_destroy(h2_message *message) {
  if (message == NULL) {
    return;
  }
  free(message->method);
  free(message->path);
  if (message->headers != NULL) {
    for (size_t index = 0; index < message->header_count; ++index) {
      free(message->headers[index].name);
      free(message->headers[index].value);
    }
    free(message->headers);
  }
  free(message->body);
  free(message);
}

void mosaic_h2_message_free(mosaic_h2_message handle) {
  h2_message_destroy(h2_message_handle(handle));
}

long long mosaic_h2_message_stream(mosaic_h2_message handle) {
  h2_message *message = h2_message_handle(handle);
  return message == NULL ? 0 : (long long)message->stream_id;
}

int mosaic_h2_message_is_request(mosaic_h2_message handle) {
  h2_message *message = h2_message_handle(handle);
  return message != NULL && message->is_request ? 1 : 0;
}

int mosaic_h2_message_status(mosaic_h2_message handle) {
  h2_message *message = h2_message_handle(handle);
  return message == NULL ? 0 : message->status;
}

const char *mosaic_h2_message_method(mosaic_h2_message handle, size_t *length) {
  h2_message *message = h2_message_handle(handle);
  if (length != NULL) {
    *length = message == NULL ? 0 : message->method_length;
  }
  return message == NULL ? NULL : message->method;
}

const char *mosaic_h2_message_path(mosaic_h2_message handle, size_t *length) {
  h2_message *message = h2_message_handle(handle);
  if (length != NULL) {
    *length = message == NULL ? 0 : message->path_length;
  }
  return message == NULL ? NULL : message->path;
}

static int same_name(const char *left, size_t left_length, const char *right,
                     size_t right_length) {
  if (left_length != right_length) {
    return 0;
  }
  for (size_t index = 0; index < left_length; ++index) {
    unsigned char a = (unsigned char)left[index];
    unsigned char b = (unsigned char)right[index];
    if (a >= 'A' && a <= 'Z') {
      a = (unsigned char)(a + 32);
    }
    if (b >= 'A' && b <= 'Z') {
      b = (unsigned char)(b + 32);
    }
    if (a != b) {
      return 0;
    }
  }
  return 1;
}

const char *mosaic_h2_message_header(mosaic_h2_message handle, const char *name,
                                     size_t name_length, size_t *length) {
  h2_message *message = h2_message_handle(handle);
  if (length != NULL) {
    *length = 0;
  }
  if (message == NULL) {
    return NULL;
  }
  for (size_t index = 0; index < message->header_count; ++index) {
    h2_header *header = &message->headers[index];
    if (same_name(header->name, header->name_length, name, name_length)) {
      if (length != NULL) {
        *length = header->value_length;
      }
      return header->value;
    }
  }
  return NULL;
}

size_t mosaic_h2_message_header_count(mosaic_h2_message handle) {
  h2_message *message = h2_message_handle(handle);
  return message == NULL ? 0 : message->header_count;
}

const char *mosaic_h2_message_header_name(mosaic_h2_message handle,
                                          size_t index, size_t *length) {
  h2_message *message = h2_message_handle(handle);
  if (length != NULL) {
    *length = 0;
  }
  if (message == NULL || index >= message->header_count) {
    return NULL;
  }
  if (length != NULL) {
    *length = message->headers[index].name_length;
  }
  return message->headers[index].name;
}

const char *mosaic_h2_message_header_value(mosaic_h2_message handle,
                                           size_t index, size_t *length) {
  h2_message *message = h2_message_handle(handle);
  if (length != NULL) {
    *length = 0;
  }
  if (message == NULL || index >= message->header_count) {
    return NULL;
  }
  if (length != NULL) {
    *length = message->headers[index].value_length;
  }
  return message->headers[index].value;
}

const unsigned char *mosaic_h2_message_body(mosaic_h2_message handle,
                                            size_t *length) {
  h2_message *message = h2_message_handle(handle);
  if (length != NULL) {
    *length = message == NULL ? 0 : message->body_length;
  }
  return message == NULL ? NULL : message->body;
}

const char *mosaic_h2_strerror(int error) {
  const char *text = nghttp2_strerror(error);
  return text == NULL ? "unknown HTTP/2 error" : text;
}
