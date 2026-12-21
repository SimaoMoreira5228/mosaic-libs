#include "mosaic_h2.h"

#include <nghttp2/nghttp2.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

typedef struct h2_stream {
  int32_t stream_id;
  int is_request;
  int status;
  char *method;
  size_t method_length;
  char *path;
  size_t path_length;
  h2_header *headers;
  size_t header_count;
  size_t header_capacity;
  unsigned char *body;
  size_t body_length;
  size_t body_capacity;
  unsigned char *out_body;
  size_t out_body_length;
  size_t out_body_offset;
  int complete;
} h2_stream;

typedef struct h2_session {
  nghttp2_session *native;
  int is_client;
  h2_stream **streams;
  size_t stream_count;
  size_t stream_capacity;
  h2_message **messages;
  size_t message_head;
  size_t message_count;
  size_t message_capacity;
  const uint8_t *output;
  size_t output_length;
  size_t output_offset;
} h2_session;

static char *copy_bytes(const char *data, size_t length) {
  char *result = malloc(length + 1);
  if (result == NULL) {
    return NULL;
  }
  if (length > 0) {
    memcpy(result, data, length);
  }
  result[length] = '\0';
  return result;
}

static unsigned char *copy_buffer(const unsigned char *data, size_t length) {
  if (length == 0) {
    return NULL;
  }
  unsigned char *result = malloc(length);
  if (result == NULL) {
    return NULL;
  }
  memcpy(result, data, length);
  return result;
}

static int append_bytes(unsigned char **data, size_t *length, size_t *capacity,
                        const unsigned char *chunk, size_t chunk_length) {
  if (chunk_length == 0) {
    return 0;
  }
  if (*length + chunk_length > *capacity) {
    size_t next = *capacity == 0 ? 256 : *capacity;
    while (next < *length + chunk_length) {
      next *= 2;
    }
    unsigned char *grown = realloc(*data, next);
    if (grown == NULL) {
      return -1;
    }
    *data = grown;
    *capacity = next;
  }
  memcpy(*data + *length, chunk, chunk_length);
  *length += chunk_length;
  return 0;
}

static h2_stream *find_stream(h2_session *session, int32_t stream_id) {
  for (size_t index = 0; index < session->stream_count; ++index) {
    if (session->streams[index]->stream_id == stream_id) {
      return session->streams[index];
    }
  }
  return NULL;
}

static h2_stream *create_stream(h2_session *session, int32_t stream_id,
                                int is_request) {
  h2_stream *existing = find_stream(session, stream_id);
  if (existing != NULL) {
    return existing;
  }
  h2_stream *stream = calloc(1, sizeof(h2_stream));
  if (stream == NULL) {
    return NULL;
  }
  stream->stream_id = stream_id;
  stream->is_request = is_request;
  if (session->stream_count == session->stream_capacity) {
    size_t next =
        session->stream_capacity == 0 ? 4 : session->stream_capacity * 2;
    h2_stream **grown = realloc(session->streams, next * sizeof(h2_stream *));
    if (grown == NULL) {
      free(stream);
      return NULL;
    }
    session->streams = grown;
    session->stream_capacity = next;
  }
  session->streams[session->stream_count++] = stream;
  return stream;
}

static int set_text(char **target, size_t *target_length, const char *data,
                    size_t length) {
  free(*target);
  *target = copy_bytes(data, length);
  if (*target == NULL) {
    *target_length = 0;
    return -1;
  }
  *target_length = length;
  return 0;
}

static int append_header(h2_stream *stream, const char *name,
                         size_t name_length, const char *value,
                         size_t value_length) {
  if (stream->header_count == stream->header_capacity) {
    size_t next =
        stream->header_capacity == 0 ? 8 : stream->header_capacity * 2;
    h2_header *grown = realloc(stream->headers, next * sizeof(h2_header));
    if (grown == NULL) {
      return -1;
    }
    stream->headers = grown;
    stream->header_capacity = next;
  }
  h2_header *header = &stream->headers[stream->header_count];
  header->name = copy_bytes(name, name_length);
  header->value = copy_bytes(value, value_length);
  header->name_length = name_length;
  header->value_length = value_length;
  if (header->name == NULL || header->value == NULL) {
    free(header->name);
    free(header->value);
    return -1;
  }
  stream->header_count += 1;
  return 0;
}

static void free_header_array(h2_header *headers, size_t count) {
  for (size_t index = 0; index < count; ++index) {
    free(headers[index].name);
    free(headers[index].value);
  }
  free(headers);
}

static void free_stream(h2_stream *stream) {
  free(stream->method);
  free(stream->path);
  free_header_array(stream->headers, stream->header_count);
  free(stream->body);
  free(stream->out_body);
  free(stream);
}

static void free_message(h2_message *message) {
  if (message == NULL) {
    return;
  }
  free(message->method);
  free(message->path);
  free_header_array(message->headers, message->header_count);
  free(message->body);
  free(message);
}

static int enqueue_stream_message(h2_session *session, h2_stream *stream) {
  h2_message *message = calloc(1, sizeof(h2_message));
  if (message == NULL) {
    return -1;
  }
  message->stream_id = stream->stream_id;
  message->is_request = stream->is_request;
  message->status = stream->status;
  if (stream->method_length > 0) {
    message->method = copy_bytes(stream->method, stream->method_length);
    message->method_length = stream->method_length;
  }
  if (stream->path_length > 0) {
    message->path = copy_bytes(stream->path, stream->path_length);
    message->path_length = stream->path_length;
  }
  if (stream->header_count > 0) {
    message->headers = calloc(stream->header_count, sizeof(h2_header));
    if (message->headers == NULL) {
      free_message(message);
      return -1;
    }
    message->header_count = stream->header_count;
    for (size_t index = 0; index < stream->header_count; ++index) {
      h2_header *source = &stream->headers[index];
      h2_header *target = &message->headers[index];
      target->name = copy_bytes(source->name, source->name_length);
      target->value = copy_bytes(source->value, source->value_length);
      target->name_length = source->name_length;
      target->value_length = source->value_length;
      if (target->name == NULL || target->value == NULL) {
        free_message(message);
        return -1;
      }
    }
  }
  message->body = copy_buffer(stream->body, stream->body_length);
  message->body_length = stream->body_length;
  if ((stream->method_length > 0 && message->method == NULL) ||
      (stream->path_length > 0 && message->path == NULL) ||
      (stream->body_length > 0 && message->body == NULL)) {
    free_message(message);
    return -1;
  }
  if (session->message_count == session->message_capacity) {
    size_t next =
        session->message_capacity == 0 ? 4 : session->message_capacity * 2;
    h2_message **grown =
        realloc(session->messages, next * sizeof(h2_message *));
    if (grown == NULL) {
      free_message(message);
      return -1;
    }
    session->messages = grown;
    session->message_capacity = next;
  }
  session->messages[session->message_head + session->message_count] = message;
  session->message_count += 1;
  return 0;
}

static int on_begin_headers(nghttp2_session *native, const nghttp2_frame *frame,
                            void *user_data) {
  (void)native;
  h2_session *session = user_data;
  if (frame->hd.type != NGHTTP2_HEADERS) {
    return 0;
  }
  if (create_stream(session, frame->hd.stream_id, session->is_client ? 0 : 1) ==
      NULL) {
    return NGHTTP2_ERR_CALLBACK_FAILURE;
  }
  return 0;
}

static int on_header(nghttp2_session *native, const nghttp2_frame *frame,
                     const uint8_t *name, size_t name_length,
                     const uint8_t *value, size_t value_length, uint8_t flags,
                     void *user_data) {
  (void)native;
  (void)flags;
  h2_session *session = user_data;
  if (frame->hd.type != NGHTTP2_HEADERS) {
    return 0;
  }
  h2_stream *stream = find_stream(session, frame->hd.stream_id);
  if (stream == NULL) {
    stream =
        create_stream(session, frame->hd.stream_id, session->is_client ? 0 : 1);
    if (stream == NULL) {
      return NGHTTP2_ERR_CALLBACK_FAILURE;
    }
  }
  if (name_length > 0 && name[0] == ':') {
    if (name_length == 7 && memcmp(name, ":method", 7) == 0) {
      if (set_text(&stream->method, &stream->method_length, (const char *)value,
                   value_length) != 0) {
        return NGHTTP2_ERR_CALLBACK_FAILURE;
      }
      return 0;
    }
    if (name_length == 5 && memcmp(name, ":path", 5) == 0) {
      if (set_text(&stream->path, &stream->path_length, (const char *)value,
                   value_length) != 0) {
        return NGHTTP2_ERR_CALLBACK_FAILURE;
      }
      return 0;
    }
    if (name_length == 7 && memcmp(name, ":status", 7) == 0) {
      char status_text[16];
      size_t copy_length = value_length < sizeof(status_text) - 1
                               ? value_length
                               : sizeof(status_text) - 1;
      memcpy(status_text, value, copy_length);
      status_text[copy_length] = '\0';
      stream->status = atoi(status_text);
      return 0;
    }
    return 0;
  }
  if (append_header(stream, (const char *)name, name_length,
                    (const char *)value, value_length) != 0) {
    return NGHTTP2_ERR_CALLBACK_FAILURE;
  }
  return 0;
}

static int on_data_chunk(nghttp2_session *native, uint8_t flags,
                         int32_t stream_id, const uint8_t *data, size_t length,
                         void *user_data) {
  (void)native;
  (void)flags;
  h2_session *session = user_data;
  h2_stream *stream = find_stream(session, stream_id);
  if (stream == NULL) {
    return 0;
  }
  if (append_bytes(&stream->body, &stream->body_length, &stream->body_capacity,
                   data, length) != 0) {
    return NGHTTP2_ERR_CALLBACK_FAILURE;
  }
  return 0;
}

static int on_frame_recv(nghttp2_session *native, const nghttp2_frame *frame,
                         void *user_data) {
  (void)native;
  h2_session *session = user_data;
  if (frame->hd.type != NGHTTP2_HEADERS && frame->hd.type != NGHTTP2_DATA) {
    return 0;
  }
  if ((frame->hd.flags & NGHTTP2_FLAG_END_STREAM) == 0) {
    return 0;
  }
  h2_stream *stream = find_stream(session, frame->hd.stream_id);
  if (stream == NULL || stream->complete) {
    return 0;
  }
  stream->complete = 1;
  if (enqueue_stream_message(session, stream) != 0) {
    return NGHTTP2_ERR_CALLBACK_FAILURE;
  }
  return 0;
}

static ssize_t read_body(nghttp2_session *native, int32_t stream_id,
                         uint8_t *buffer, size_t length, uint32_t *data_flags,
                         nghttp2_data_source *source, void *user_data) {
  (void)native;
  (void)stream_id;
  (void)user_data;
  h2_stream *stream = source->ptr;
  size_t remaining = stream->out_body_length - stream->out_body_offset;
  size_t count = remaining < length ? remaining : length;
  if (count > 0) {
    memcpy(buffer, stream->out_body + stream->out_body_offset, count);
    stream->out_body_offset += count;
  }
  if (stream->out_body_offset >= stream->out_body_length) {
    *data_flags |= NGHTTP2_DATA_FLAG_EOF;
  }
  return (ssize_t)count;
}

static h2_session *open_session(int is_client) {
  h2_session *session = calloc(1, sizeof(h2_session));
  if (session == NULL) {
    return NULL;
  }
  session->is_client = is_client;
  nghttp2_session_callbacks *callbacks = NULL;
  if (nghttp2_session_callbacks_new(&callbacks) != 0) {
    free(session);
    return NULL;
  }
  nghttp2_session_callbacks_set_on_begin_headers_callback(callbacks,
                                                          on_begin_headers);
  nghttp2_session_callbacks_set_on_header_callback(callbacks, on_header);
  nghttp2_session_callbacks_set_on_data_chunk_recv_callback(callbacks,
                                                            on_data_chunk);
  nghttp2_session_callbacks_set_on_frame_recv_callback(callbacks,
                                                       on_frame_recv);
  int status = is_client ? nghttp2_session_client_new2(&session->native,
                                                       callbacks, session, NULL)
                         : nghttp2_session_server_new2(
                               &session->native, callbacks, session, NULL);
  nghttp2_session_callbacks_del(callbacks);
  if (status != 0) {
    free(session);
    return NULL;
  }
  if (nghttp2_submit_settings(session->native, NGHTTP2_FLAG_NONE, NULL, 0) !=
      0) {
    nghttp2_session_del(session->native);
    free(session);
    return NULL;
  }
  return session;
}

static nghttp2_nv make_nv(const char *name, size_t name_length,
                          const char *value, size_t value_length) {
  nghttp2_nv nv;
  nv.name = (uint8_t *)name;
  nv.namelen = name_length;
  nv.value = (uint8_t *)value;
  nv.valuelen = value_length;
  nv.flags = NGHTTP2_NV_FLAG_NONE;
  return nv;
}

static h2_session *session_of(mosaic_h2_session handle) {
  return (h2_session *)(intptr_t)handle;
}

static h2_message *message_of(mosaic_h2_message handle) {
  return (h2_message *)(intptr_t)handle;
}

mosaic_h2_session mosaic_h2_client_new(void) {
  h2_session *session = open_session(1);
  return session == NULL ? 0 : (mosaic_h2_session)(intptr_t)session;
}

mosaic_h2_session mosaic_h2_server_new(void) {
  h2_session *session = open_session(0);
  return session == NULL ? 0 : (mosaic_h2_session)(intptr_t)session;
}

void mosaic_h2_free(mosaic_h2_session handle) {
  h2_session *session = session_of(handle);
  if (session == NULL) {
    return;
  }
  if (session->native != NULL) {
    nghttp2_session_del(session->native);
  }
  for (size_t index = 0; index < session->stream_count; ++index) {
    free_stream(session->streams[index]);
  }
  free(session->streams);
  for (size_t index = session->message_head;
       index < session->message_head + session->message_count; ++index) {
    free_message(session->messages[index]);
  }
  free(session->messages);
  free(session);
}

int mosaic_h2_submit_request(mosaic_h2_session handle, const char *method,
                             size_t method_length, const char *scheme,
                             size_t scheme_length, const char *authority,
                             size_t authority_length, const char *path,
                             size_t path_length, const char *content_type,
                             size_t content_type_length,
                             const unsigned char *body, size_t body_length,
                             long long *stream_id) {
  h2_session *session = session_of(handle);
  if (session == NULL || stream_id == NULL) {
    return NGHTTP2_ERR_INVALID_ARGUMENT;
  }
  h2_stream *stream = create_stream(session, 0, 0);
  if (stream == NULL) {
    return NGHTTP2_ERR_NOMEM;
  }
  if (body_length > 0) {
    stream->out_body = copy_buffer(body, body_length);
    if (stream->out_body == NULL) {
      free_stream(stream);
      session->stream_count -= 1;
      return NGHTTP2_ERR_NOMEM;
    }
    stream->out_body_length = body_length;
  }
  nghttp2_nv nvs[5];
  size_t count = 0;
  nvs[count++] = make_nv(":method", 7, method, method_length);
  nvs[count++] = make_nv(":scheme", 7, scheme, scheme_length);
  nvs[count++] = make_nv(":authority", 10, authority, authority_length);
  nvs[count++] = make_nv(":path", 5, path, path_length);
  if (content_type_length > 0) {
    nvs[count++] =
        make_nv("content-type", 12, content_type, content_type_length);
  }
  nghttp2_data_provider provider;
  nghttp2_data_provider *provider_pointer = NULL;
  if (body_length > 0) {
    provider.source.ptr = stream;
    provider.read_callback = read_body;
    provider_pointer = &provider;
  }
  int32_t assigned = nghttp2_submit_request(session->native, NULL, nvs, count,
                                            provider_pointer, stream);
  if (assigned < 0) {
    free_stream(stream);
    session->stream_count -= 1;
    return assigned;
  }
  stream->stream_id = assigned;
  *stream_id = assigned;
  return 0;
}

int mosaic_h2_submit_response(mosaic_h2_session handle, long long stream_id,
                              int status, const char *content_type,
                              size_t content_type_length,
                              const unsigned char *body, size_t body_length) {
  h2_session *session = session_of(handle);
  if (session == NULL) {
    return NGHTTP2_ERR_INVALID_ARGUMENT;
  }
  h2_stream *stream = find_stream(session, (int32_t)stream_id);
  if (stream == NULL) {
    return NGHTTP2_ERR_INVALID_ARGUMENT;
  }
  free(stream->out_body);
  stream->out_body = NULL;
  stream->out_body_length = 0;
  stream->out_body_offset = 0;
  if (body_length > 0) {
    stream->out_body = copy_buffer(body, body_length);
    if (stream->out_body == NULL) {
      return NGHTTP2_ERR_NOMEM;
    }
    stream->out_body_length = body_length;
  }
  char status_text[16];
  int status_length = snprintf(status_text, sizeof(status_text), "%d", status);
  nghttp2_nv nvs[2];
  size_t count = 0;
  nvs[count++] = make_nv(":status", 7, status_text, (size_t)status_length);
  if (content_type_length > 0) {
    nvs[count++] =
        make_nv("content-type", 12, content_type, content_type_length);
  }
  nghttp2_data_provider provider;
  nghttp2_data_provider *provider_pointer = NULL;
  if (body_length > 0) {
    provider.source.ptr = stream;
    provider.read_callback = read_body;
    provider_pointer = &provider;
  }
  return nghttp2_submit_response(session->native, (int32_t)stream_id, nvs,
                                 count, provider_pointer);
}

int mosaic_h2_receive(mosaic_h2_session handle, const unsigned char *data,
                      size_t length) {
  h2_session *session = session_of(handle);
  if (session == NULL) {
    return NGHTTP2_ERR_INVALID_ARGUMENT;
  }
  nghttp2_ssize processed =
      nghttp2_session_mem_recv2(session->native, data, length);
  if (processed < 0) {
    return (int)processed;
  }
  return 0;
}

long long mosaic_h2_send_pending(mosaic_h2_session handle,
                                 unsigned char *output, size_t capacity) {
  h2_session *session = session_of(handle);
  if (session == NULL || output == NULL || capacity == 0) {
    return 0;
  }
  if (session->output == NULL ||
      session->output_offset >= session->output_length) {
    const uint8_t *next = NULL;
    nghttp2_ssize length = nghttp2_session_mem_send2(session->native, &next);
    if (length < 0) {
      return (long long)length;
    }
    session->output = next;
    session->output_length = (size_t)length;
    session->output_offset = 0;
    if (length == 0) {
      return 0;
    }
  }
  size_t remaining = session->output_length - session->output_offset;
  size_t count = remaining < capacity ? remaining : capacity;
  memcpy(output, session->output + session->output_offset, count);
  session->output_offset += count;
  return (long long)count;
}

int mosaic_h2_has_message(mosaic_h2_session handle) {
  h2_session *session = session_of(handle);
  return session != NULL && session->message_count > 0 ? 1 : 0;
}

mosaic_h2_message mosaic_h2_take_message(mosaic_h2_session handle) {
  h2_session *session = session_of(handle);
  if (session == NULL || session->message_count == 0) {
    return 0;
  }
  h2_message *message = session->messages[session->message_head];
  session->messages[session->message_head] = NULL;
  session->message_head += 1;
  session->message_count -= 1;
  if (session->message_count == 0) {
    session->message_head = 0;
  }
  return (mosaic_h2_message)(intptr_t)message;
}

void mosaic_h2_message_free(mosaic_h2_message handle) {
  free_message(message_of(handle));
}

long long mosaic_h2_message_stream(mosaic_h2_message handle) {
  h2_message *message = message_of(handle);
  return message == NULL ? 0 : (long long)message->stream_id;
}

int mosaic_h2_message_is_request(mosaic_h2_message handle) {
  h2_message *message = message_of(handle);
  return message != NULL && message->is_request ? 1 : 0;
}

int mosaic_h2_message_status(mosaic_h2_message handle) {
  h2_message *message = message_of(handle);
  return message == NULL ? 0 : message->status;
}

const char *mosaic_h2_message_method(mosaic_h2_message handle, size_t *length) {
  h2_message *message = message_of(handle);
  if (length != NULL) {
    *length = message == NULL ? 0 : message->method_length;
  }
  return message == NULL ? NULL : message->method;
}

const char *mosaic_h2_message_path(mosaic_h2_message handle, size_t *length) {
  h2_message *message = message_of(handle);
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
  h2_message *message = message_of(handle);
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
  h2_message *message = message_of(handle);
  return message == NULL ? 0 : message->header_count;
}

const char *mosaic_h2_message_header_name(mosaic_h2_message handle,
                                          size_t index, size_t *length) {
  h2_message *message = message_of(handle);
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
  h2_message *message = message_of(handle);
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
  h2_message *message = message_of(handle);
  if (length != NULL) {
    *length = message == NULL ? 0 : message->body_length;
  }
  return message == NULL ? NULL : message->body;
}

const char *mosaic_h2_strerror(int error) {
  const char *text = nghttp2_strerror(error);
  return text == NULL ? "unknown HTTP/2 error" : text;
}
