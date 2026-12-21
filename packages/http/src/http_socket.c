#include "http_socket.h"

#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET native_fd;
#define MOSAIC_INVALID_FD INVALID_SOCKET
static int mosaic_net_ready(void) {
  static int ready = 0;
  if (ready) {
    return 0;
  }
  WSADATA data;
  if (WSAStartup(MAKEWORD(2, 2), &data) != 0) {
    return -1;
  }
  ready = 1;
  return 0;
}
static void mosaic_net_close(native_fd fd) { closesocket(fd); }
static int mosaic_net_error(void) { return WSAGetLastError() == WSAEINTR; }
#else
#include <netdb.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int native_fd;
#define MOSAIC_INVALID_FD (-1)
static int mosaic_net_ready(void) { return 0; }
static void mosaic_net_close(native_fd fd) { close(fd); }
static int mosaic_net_error(void) { return 0; }
#endif

static mosaic_http_fd descriptor_of(native_fd fd) { return (mosaic_http_fd)fd; }

static native_fd native_of(mosaic_http_fd fd) { return (native_fd)fd; }

static int mosaic_copy_host(const char *host, size_t host_length,
                            char out[256]) {
  if (host_length == 0) {
    return 0;
  }
  if (host == NULL || host_length >= 256) {
    return -1;
  }
  memcpy(out, host, host_length);
  out[host_length] = '\0';
  return 1;
}

static int mosaic_format_port(int port, char out[8]) {
  if (port < 0 || port > 65535) {
    return -1;
  }
  snprintf(out, 8, "%d", port);
  return 0;
}

mosaic_http_fd mosaic_http_tcp_connect(const char *host, size_t host_length,
                                       int port) {
  if (mosaic_net_ready() != 0) {
    return -1;
  }
  char host_buffer[256];
  char port_buffer[8];
  const int host_result = mosaic_copy_host(host, host_length, host_buffer);
  if (host_result < 0 || mosaic_format_port(port, port_buffer) != 0) {
    return -1;
  }
  const char *node = host_result == 0 ? NULL : host_buffer;
  struct addrinfo *addresses = NULL;
  if (getaddrinfo(node, port_buffer, NULL, &addresses) != 0) {
    return -1;
  }
  native_fd result = MOSAIC_INVALID_FD;
  for (struct addrinfo *current = addresses; current != NULL;
       current = current->ai_next) {
    native_fd candidate =
        socket(current->ai_family, current->ai_socktype, current->ai_protocol);
    if (candidate == MOSAIC_INVALID_FD) {
      continue;
    }
    if (connect(candidate, current->ai_addr, (int)current->ai_addrlen) == 0) {
      result = candidate;
      break;
    }
    mosaic_net_close(candidate);
  }
  freeaddrinfo(addresses);
  if (result == MOSAIC_INVALID_FD) {
    return -1;
  }
  return descriptor_of(result);
}

mosaic_http_fd mosaic_http_tcp_listen(const char *host, size_t host_length,
                                      int port) {
  if (mosaic_net_ready() != 0) {
    return -1;
  }
  char host_buffer[256];
  char port_buffer[8];
  const int host_result = mosaic_copy_host(host, host_length, host_buffer);
  if (host_result < 0 || mosaic_format_port(port, port_buffer) != 0) {
    return -1;
  }
  const char *node = host_result == 0 ? NULL : host_buffer;
  struct addrinfo hints;
  memset(&hints, 0, sizeof(hints));
  hints.ai_flags = AI_PASSIVE;
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  struct addrinfo *addresses = NULL;
  if (getaddrinfo(node, port_buffer, &hints, &addresses) != 0) {
    return -1;
  }
  native_fd result = MOSAIC_INVALID_FD;
  for (struct addrinfo *current = addresses; current != NULL;
       current = current->ai_next) {
    native_fd candidate =
        socket(current->ai_family, current->ai_socktype, current->ai_protocol);
    if (candidate == MOSAIC_INVALID_FD) {
      continue;
    }
    int enabled = 1;
    setsockopt(candidate, SOL_SOCKET, SO_REUSEADDR, (const char *)&enabled,
               (int)sizeof(enabled));
    if (bind(candidate, current->ai_addr, (int)current->ai_addrlen) == 0 &&
        listen(candidate, 16) == 0) {
      result = candidate;
      break;
    }
    mosaic_net_close(candidate);
  }
  freeaddrinfo(addresses);
  if (result == MOSAIC_INVALID_FD) {
    return -1;
  }
  return descriptor_of(result);
}

mosaic_http_fd mosaic_http_tcp_accept(mosaic_http_fd listener) {
  native_fd accepted = accept(native_of(listener), NULL, NULL);
  if (accepted == MOSAIC_INVALID_FD) {
    return -1;
  }
  return descriptor_of(accepted);
}

int mosaic_http_local_port(mosaic_http_fd listener) {
  struct sockaddr_storage address;
  memset(&address, 0, sizeof(address));
#ifdef _WIN32
  int length = (int)sizeof(address);
#else
  socklen_t length = sizeof(address);
#endif
  if (getsockname(native_of(listener), (struct sockaddr *)&address, &length) !=
      0) {
    return -1;
  }
  if (address.ss_family == AF_INET) {
    struct sockaddr_in *ipv4 = (struct sockaddr_in *)&address;
    return (int)ntohs(ipv4->sin_port);
  }
  if (address.ss_family == AF_INET6) {
    struct sockaddr_in6 *ipv6 = (struct sockaddr_in6 *)&address;
    return (int)ntohs(ipv6->sin6_port);
  }
  return -1;
}

long long mosaic_http_send(mosaic_http_fd fd, const unsigned char *data,
                           size_t length) {
  if (length == 0) {
    return 0;
  }
  int sent = send(native_of(fd), (const char *)data, (int)length, 0);
  if (sent < 0 && mosaic_net_error()) {
    return 0;
  }
  return (long long)sent;
}

long long mosaic_http_recv(mosaic_http_fd fd, unsigned char *data,
                           size_t length) {
  if (length == 0) {
    return 0;
  }
  int received = recv(native_of(fd), (char *)data, (int)length, 0);
  return (long long)received;
}

void mosaic_http_close(mosaic_http_fd fd) {
  if (fd >= 0) {
    mosaic_net_close(native_of(fd));
  }
}
