#ifndef MOSAIC_H2_H
#define MOSAIC_H2_H

#include <stddef.h>

typedef long long mosaic_h2_session;
typedef long long mosaic_h2_message;

mosaic_h2_session mosaic_h2_client_new(void);
mosaic_h2_session mosaic_h2_server_new(void);
void mosaic_h2_free(mosaic_h2_session session);

int mosaic_h2_submit_request(mosaic_h2_session session, const char *method,
                             size_t method_length, const char *scheme,
                             size_t scheme_length, const char *authority,
                             size_t authority_length, const char *path,
                             size_t path_length, const char *content_type,
                             size_t content_type_length,
                             const unsigned char *body, size_t body_length,
                             long long *stream_id);

int mosaic_h2_submit_response(mosaic_h2_session session, long long stream_id,
                              int status, const char *content_type,
                              size_t content_type_length,
                              const unsigned char *body, size_t body_length);

int mosaic_h2_begin_response(mosaic_h2_session session, long long stream_id,
                             int status, const char *content_type,
                             size_t content_type_length);
int mosaic_h2_write_response(mosaic_h2_session session, long long stream_id,
                             const unsigned char *data, size_t length);
int mosaic_h2_end_response(mosaic_h2_session session, long long stream_id);
int mosaic_h2_receive(mosaic_h2_session session, const unsigned char *data,
                      size_t length);
long long mosaic_h2_send_pending(mosaic_h2_session session,
                                 unsigned char *output, size_t capacity);

int mosaic_h2_has_message(mosaic_h2_session session);
mosaic_h2_message mosaic_h2_take_message(mosaic_h2_session session);
void mosaic_h2_message_free(mosaic_h2_message message);

long long mosaic_h2_message_stream(mosaic_h2_message message);
int mosaic_h2_message_is_request(mosaic_h2_message message);
int mosaic_h2_message_status(mosaic_h2_message message);
const char *mosaic_h2_message_method(mosaic_h2_message message, size_t *length);
const char *mosaic_h2_message_path(mosaic_h2_message message, size_t *length);
const char *mosaic_h2_message_header(mosaic_h2_message message,
                                     const char *name, size_t name_length,
                                     size_t *length);
size_t mosaic_h2_message_header_count(mosaic_h2_message message);
const char *mosaic_h2_message_header_name(mosaic_h2_message message,
                                          size_t index, size_t *length);
const char *mosaic_h2_message_header_value(mosaic_h2_message message,
                                           size_t index, size_t *length);
const unsigned char *mosaic_h2_message_body(mosaic_h2_message message,
                                            size_t *length);
const char *mosaic_h2_strerror(int error);

#endif
