#ifndef MOSAIC_HTTP_SOCKET_H
#define MOSAIC_HTTP_SOCKET_H

#include <stddef.h>

typedef long long mosaic_http_fd;

mosaic_http_fd mosaic_http_tcp_connect(const char *host, size_t host_length,
                                       int port);
mosaic_http_fd mosaic_http_tcp_listen(const char *host, size_t host_length,
                                      int port);
mosaic_http_fd mosaic_http_tcp_accept(mosaic_http_fd listener);
int mosaic_http_local_port(mosaic_http_fd listener);
long long mosaic_http_send(mosaic_http_fd fd, const unsigned char *data,
                           size_t length);
long long mosaic_http_recv(mosaic_http_fd fd, unsigned char *data,
                           size_t length);
void mosaic_http_close(mosaic_http_fd fd);

#endif
