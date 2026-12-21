static int append_out_chunk(h2_stream *stream, const unsigned char *data,
                            size_t length) {
  h2_out_chunk *chunk = calloc(1, sizeof(h2_out_chunk));
  if (chunk == NULL) {
    return NGHTTP2_ERR_NOMEM;
  }
  chunk->data = copy_buffer(data, length);
  if (chunk->data == NULL) {
    free(chunk);
    return NGHTTP2_ERR_NOMEM;
  }
  chunk->length = length;
  if (stream->out_tail != NULL) {
    stream->out_tail->next = chunk;
  } else {
    stream->out_head = chunk;
  }
  stream->out_tail = chunk;
  return 0;
}

int mosaic_h2_begin_response(mosaic_h2_session handle, long long stream_id,
                             int status, const char *content_type,
                             size_t content_type_length) {
  h2_session *session = session_of(handle);
  if (session == NULL) {
    return NGHTTP2_ERR_INVALID_ARGUMENT;
  }
  h2_stream *stream = find_stream(session, (int32_t)stream_id);
  if (stream == NULL) {
    return NGHTTP2_ERR_INVALID_ARGUMENT;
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
  stream->streaming = 1;
  stream->streaming_finished = 0;
  stream->deferred = 0;
  nghttp2_data_provider provider;
  provider.source.ptr = stream;
  provider.read_callback = read_body;
  int result = nghttp2_submit_response(session->native, (int32_t)stream_id, nvs,
                                       count, &provider);
  if (result != 0) {
    stream->streaming = 0;
    return result;
  }
  return 0;
}

int mosaic_h2_write_response(mosaic_h2_session handle, long long stream_id,
                             const unsigned char *data, size_t length) {
  h2_session *session = session_of(handle);
  if (session == NULL || data == NULL) {
    return NGHTTP2_ERR_INVALID_ARGUMENT;
  }
  h2_stream *stream = find_stream(session, (int32_t)stream_id);
  if (stream == NULL || !stream->streaming || stream->streaming_finished) {
    return NGHTTP2_ERR_INVALID_ARGUMENT;
  }
  if (length == 0) {
    return 0;
  }
  int result = append_out_chunk(stream, data, length);
  if (result != 0) {
    return result;
  }
  if (stream->deferred) {
    stream->deferred = 0;
    result = nghttp2_session_resume_data(session->native, (int32_t)stream_id);
    if (result != 0) {
      return result;
    }
  }
  return 0;
}

int mosaic_h2_end_response(mosaic_h2_session handle, long long stream_id) {
  h2_session *session = session_of(handle);
  if (session == NULL) {
    return NGHTTP2_ERR_INVALID_ARGUMENT;
  }
  h2_stream *stream = find_stream(session, (int32_t)stream_id);
  if (stream == NULL || !stream->streaming) {
    return NGHTTP2_ERR_INVALID_ARGUMENT;
  }
  stream->streaming_finished = 1;
  if (stream->deferred) {
    stream->deferred = 0;
    return nghttp2_session_resume_data(session->native, (int32_t)stream_id);
  }
  return 0;
}
