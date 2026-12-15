#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include "uv.h"

/* --- 1. IPv4 / IPv6 Address Utilities --- */
static void test_ip_addr_and_name(void) {
  struct sockaddr_in a4;
  char buf[64];
  assert(uv_ip4_addr("127.0.0.1", 8080, &a4) == 0);
  assert(ntohs(a4.sin_port) == 8080);
  assert(uv_ip4_name(&a4, buf, sizeof(buf)) == 0);
  assert(strcmp(buf, "127.0.0.1") == 0);
  assert(uv_ip_name((const struct sockaddr*)&a4, buf, sizeof(buf)) == 0);
  assert(strcmp(buf, "127.0.0.1") == 0);

  struct sockaddr_in6 a6;
  assert(uv_ip6_addr("::1", 9090, &a6) == 0);
  assert(ntohs(a6.sin6_port) == 9090);
  assert(uv_ip6_name(&a6, buf, sizeof(buf)) == 0);
  assert(strcmp(buf, "::1") == 0);
  assert(uv_ip_name((const struct sockaddr*)&a6, buf, sizeof(buf)) == 0);
  assert(strcmp(buf, "::1") == 0);

  assert(uv_ip4_addr("999.999.999.999", 80, &a4) == UV_EINVAL);
  assert(uv_ip4_addr("127.0.0.1", -1, &a4) == UV_EINVAL);
  printf("  PASS: test_ip_addr_and_name\n");
}

/* --- 2. TCP Echo + Shutdown + EOF --- */
static uv_tcp_t g_tcp_srv, g_tcp_srv_cli, g_tcp_cli;
static uv_connect_t g_tcp_conn;
static uv_write_t g_tcp_wreq_cli, g_tcp_wreq_srv;
static uv_shutdown_t g_tcp_shreq;
static char g_tcp_echo_buf[128];
static size_t g_tcp_echo_len = 0;
static int g_tcp_srv_eof = 0;
static int g_tcp_cli_eof = 0;
static int g_tcp_sh_cb = 0;
static int g_tcp_closes = 0;

static void alloc_cb(uv_handle_t* h, size_t suggested, uv_buf_t* buf) {
  (void)h;
  size_t sz = suggested > 65536 ? 65536 : suggested;
  buf->base = (char*)malloc(sz);
  buf->len = sz;
}

static void tcp_close_cb(uv_handle_t* h) { (void)h; g_tcp_closes++; }

static void tcp_srv_write_cb(uv_write_t* req, int status) {
  assert(status == 0);
  free(req->data);
  req->data = NULL;
}

static void tcp_srv_read_cb(uv_stream_t* s, ssize_t nread, const uv_buf_t* buf) {
  if (nread > 0) {
    char* copy = (char*)malloc((size_t)nread);
    memcpy(copy, buf->base, (size_t)nread);
    g_tcp_wreq_srv.data = copy;
    uv_buf_t wb = uv_buf_init(copy, (unsigned int)nread);
    assert(uv_write(&g_tcp_wreq_srv, s, &wb, 1, tcp_srv_write_cb) == 0);
  } else if (nread == UV_EOF) {
    g_tcp_srv_eof = 1;
    uv_close((uv_handle_t*)s, tcp_close_cb);
    uv_close((uv_handle_t*)&g_tcp_srv, tcp_close_cb);
  }
  free(buf->base);
}

static void tcp_on_conn(uv_stream_t* server, int status) {
  assert(status == 0);
  assert(uv_tcp_init(server->loop, &g_tcp_srv_cli) == 0);
  assert(uv_accept(server, (uv_stream_t*)&g_tcp_srv_cli) == 0);
  assert(uv_tcp_nodelay(&g_tcp_srv_cli, 1) == 0);
  assert(uv_is_readable((uv_stream_t*)&g_tcp_srv_cli) == 1);
  assert(uv_is_writable((uv_stream_t*)&g_tcp_srv_cli) == 1);
  assert(uv_read_start((uv_stream_t*)&g_tcp_srv_cli, alloc_cb, tcp_srv_read_cb) == 0);
}

static void tcp_cli_read_cb(uv_stream_t* s, ssize_t nread, const uv_buf_t* buf) {
  if (nread > 0) {
    assert(g_tcp_echo_len + (size_t)nread <= sizeof(g_tcp_echo_buf));
    memcpy(g_tcp_echo_buf + g_tcp_echo_len, buf->base, (size_t)nread);
    g_tcp_echo_len += (size_t)nread;
  } else if (nread == UV_EOF) {
    g_tcp_cli_eof = 1;
    uv_close((uv_handle_t*)s, tcp_close_cb);
  }
  free(buf->base);
}

static void tcp_sh_cb(uv_shutdown_t* req, int status) {
  (void)req;
  assert(status == 0);
  g_tcp_sh_cb = 1;
}

static void tcp_cli_write_cb(uv_write_t* req, int status) {
  assert(status == 0);
  assert(uv_shutdown(&g_tcp_shreq, req->handle, tcp_sh_cb) == 0);
}

static void tcp_on_connect(uv_connect_t* req, int status) {
  assert(status == 0);
  struct sockaddr_in peer;
  int plen = sizeof(peer);
  assert(uv_tcp_getpeername((uv_tcp_t*)req->handle, (struct sockaddr*)&peer, &plen) == 0);
  assert(uv_read_start(req->handle, alloc_cb, tcp_cli_read_cb) == 0);
  uv_buf_t bufs[2];
  bufs[0] = uv_buf_init("hello ", 6);
  bufs[1] = uv_buf_init("tesser-uv!", 10);
  assert(uv_write(&g_tcp_wreq_cli, req->handle, bufs, 2, tcp_cli_write_cb) == 0);
}

static void test_tcp_echo_and_shutdown(void) {
  uv_loop_t loop;
  assert(uv_loop_init(&loop) == 0);
  assert(uv_tcp_init(&loop, &g_tcp_srv) == 0);
  struct sockaddr_in bind_addr;
  assert(uv_ip4_addr("127.0.0.1", 0, &bind_addr) == 0);
  assert(uv_tcp_bind(&g_tcp_srv, (const struct sockaddr*)&bind_addr, 0) == 0);

  struct sockaddr_in bound;
  int blen = sizeof(bound);
  assert(uv_tcp_getsockname(&g_tcp_srv, (struct sockaddr*)&bound, &blen) == 0);
  assert(ntohs(bound.sin_port) != 0);

  assert(uv_listen((uv_stream_t*)&g_tcp_srv, 16, tcp_on_conn) == 0);
  assert(uv_tcp_init(&loop, &g_tcp_cli) == 0);
  assert(uv_tcp_connect(&g_tcp_conn, &g_tcp_cli, (const struct sockaddr*)&bound, tcp_on_connect) == 0);
  assert(uv_run(&loop, UV_RUN_DEFAULT) == 0);

  assert(g_tcp_echo_len == 16);
  assert(memcmp(g_tcp_echo_buf, "hello tesser-uv!", 16) == 0);
  assert(g_tcp_srv_eof == 1 && g_tcp_cli_eof == 1 && g_tcp_sh_cb == 1 && g_tcp_closes == 3);
  assert(uv_loop_close(&loop) == 0);
  printf("  PASS: test_tcp_echo_and_shutdown\n");
}

/* --- 3. TCP Large 2 MiB Backpressure Stream --- */
#define BIG_SIZE (2 * 1024 * 1024)
static uv_tcp_t g_big_srv, g_big_srv_cli, g_big_cli;
static uv_connect_t g_big_conn;
static uv_write_t g_big_wreq;
static unsigned char* g_big_tx = NULL;
static unsigned char* g_big_rx = NULL;
static size_t g_big_rx_len = 0;
static int g_big_write_done = 0;

static void big_srv_read(uv_stream_t* s, ssize_t nread, const uv_buf_t* buf) {
  if (nread > 0) {
    assert(g_big_rx_len + (size_t)nread <= BIG_SIZE);
    memcpy(g_big_rx + g_big_rx_len, buf->base, (size_t)nread);
    g_big_rx_len += (size_t)nread;
    if (g_big_rx_len == BIG_SIZE) {
      uv_close((uv_handle_t*)s, NULL);
      uv_close((uv_handle_t*)&g_big_srv, NULL);
    }
  } else if (nread < 0) {
    uv_close((uv_handle_t*)s, NULL);
    uv_close((uv_handle_t*)&g_big_srv, NULL);
  }
  free(buf->base);
}

static void big_on_conn(uv_stream_t* srv, int status) {
  assert(status == 0);
  assert(uv_tcp_init(srv->loop, &g_big_srv_cli) == 0);
  assert(uv_accept(srv, (uv_stream_t*)&g_big_srv_cli) == 0);
  assert(uv_read_start((uv_stream_t*)&g_big_srv_cli, alloc_cb, big_srv_read) == 0);
}

static void big_write_cb(uv_write_t* req, int status) {
  assert(status == 0);
  g_big_write_done = 1;
  assert(uv_stream_get_write_queue_size(req->handle) == 0);
  uv_close((uv_handle_t*)req->handle, NULL);
}

static void big_on_connect(uv_connect_t* req, int status) {
  assert(status == 0);
  uv_buf_t b = uv_buf_init((char*)g_big_tx, BIG_SIZE);
  assert(uv_write(&g_big_wreq, req->handle, &b, 1, big_write_cb) == 0);
}

static void test_tcp_large_backpressure(void) {
  g_big_tx = (unsigned char*)malloc(BIG_SIZE);
  g_big_rx = (unsigned char*)malloc(BIG_SIZE);
  for (size_t i = 0; i < BIG_SIZE; i++) g_big_tx[i] = (unsigned char)((i * 31u + 17u) & 0xFFu);

  uv_loop_t loop;
  assert(uv_loop_init(&loop) == 0);
  assert(uv_tcp_init(&loop, &g_big_srv) == 0);
  struct sockaddr_in addr;
  assert(uv_ip4_addr("127.0.0.1", 0, &addr) == 0);
  assert(uv_tcp_bind(&g_big_srv, (const struct sockaddr*)&addr, 0) == 0);
  int alen = sizeof(addr);
  assert(uv_tcp_getsockname(&g_big_srv, (struct sockaddr*)&addr, &alen) == 0);
  assert(uv_listen((uv_stream_t*)&g_big_srv, 16, big_on_conn) == 0);

  assert(uv_tcp_init(&loop, &g_big_cli) == 0);
  assert(uv_tcp_connect(&g_big_conn, &g_big_cli, (const struct sockaddr*)&addr, big_on_connect) == 0);
  assert(uv_run(&loop, UV_RUN_DEFAULT) == 0);

  assert(g_big_write_done == 1);
  assert(g_big_rx_len == BIG_SIZE);
  assert(memcmp(g_big_tx, g_big_rx, BIG_SIZE) == 0);
  assert(uv_loop_close(&loop) == 0);
  free(g_big_tx);
  free(g_big_rx);
  printf("  PASS: test_tcp_large_backpressure (2 MiB)\n");
}

/* --- 4. Unix Domain Socket Pipe Echo --- */
static uv_pipe_t g_pipe_srv, g_pipe_srv_cli, g_pipe_cli;
static uv_connect_t g_pipe_conn;
static uv_write_t g_pipe_wreq;
static char g_pipe_got[64];
static size_t g_pipe_got_len = 0;

static void pipe_srv_read(uv_stream_t* s, ssize_t nread, const uv_buf_t* buf) {
  if (nread > 0) {
    memcpy(g_pipe_got + g_pipe_got_len, buf->base, (size_t)nread);
    g_pipe_got_len += (size_t)nread;
    if (g_pipe_got_len == 11) {
      uv_close((uv_handle_t*)s, NULL);
      uv_close((uv_handle_t*)&g_pipe_srv, NULL);
    }
  }
  free(buf->base);
}

static void pipe_on_conn(uv_stream_t* srv, int status) {
  assert(status == 0);
  assert(uv_pipe_init(srv->loop, &g_pipe_srv_cli, 0) == 0);
  assert(uv_accept(srv, (uv_stream_t*)&g_pipe_srv_cli) == 0);
  assert(uv_read_start((uv_stream_t*)&g_pipe_srv_cli, alloc_cb, pipe_srv_read) == 0);
}

static void pipe_wcb(uv_write_t* req, int status) {
  assert(status == 0);
  uv_close((uv_handle_t*)req->handle, NULL);
}

static void pipe_on_connect(uv_connect_t* req, int status) {
  assert(status == 0);
  uv_buf_t b = uv_buf_init("unix-socket", 11);
  assert(uv_write(&g_pipe_wreq, req->handle, &b, 1, pipe_wcb) == 0);
}

static void test_pipe_unix_socket(void) {
  const char* sock_path = "/tmp/tesser-uv-test-pipe.sock";
  unlink(sock_path);

  uv_loop_t loop;
  assert(uv_loop_init(&loop) == 0);
  assert(uv_pipe_init(&loop, &g_pipe_srv, 0) == 0);
  assert(uv_pipe_bind(&g_pipe_srv, sock_path) == 0);

  char name_buf[128];
  size_t nsz = sizeof(name_buf);
  assert(uv_pipe_getsockname(&g_pipe_srv, name_buf, &nsz) == 0);
  assert(strcmp(name_buf, sock_path) == 0);

  assert(uv_listen((uv_stream_t*)&g_pipe_srv, 8, pipe_on_conn) == 0);
  assert(uv_pipe_init(&loop, &g_pipe_cli, 0) == 0);
  uv_pipe_connect(&g_pipe_conn, &g_pipe_cli, sock_path, pipe_on_connect);
  assert(uv_run(&loop, UV_RUN_DEFAULT) == 0);

  assert(g_pipe_got_len == 11);
  assert(memcmp(g_pipe_got, "unix-socket", 11) == 0);
  assert(uv_loop_close(&loop) == 0);
  printf("  PASS: test_pipe_unix_socket\n");
}

/* --- 5. UDP Send & Recv --- */
static uv_udp_t g_udp_srv, g_udp_cli;
static uv_udp_send_t g_udp_sreq;
static char g_udp_got[64];
static size_t g_udp_got_len = 0;
static int g_udp_send_cb_called = 0;

static void udp_recv_cb(uv_udp_t* h, ssize_t nread, const uv_buf_t* buf, const struct sockaddr* addr, unsigned flags) {
  (void)flags;
  if (nread > 0) {
    assert(addr != NULL);
    memcpy(g_udp_got, buf->base, (size_t)nread);
    g_udp_got_len = (size_t)nread;
    uv_close((uv_handle_t*)h, NULL);
    uv_close((uv_handle_t*)&g_udp_cli, NULL);
  }
  free(buf->base);
}

static void udp_send_cb(uv_udp_send_t* req, int status) {
  (void)req;
  assert(status == 0);
  g_udp_send_cb_called = 1;
}

static void test_udp_send_recv(void) {
  uv_loop_t loop;
  assert(uv_loop_init(&loop) == 0);
  assert(uv_udp_init(&loop, &g_udp_srv) == 0);
  struct sockaddr_in addr;
  assert(uv_ip4_addr("127.0.0.1", 0, &addr) == 0);
  assert(uv_udp_bind(&g_udp_srv, (const struct sockaddr*)&addr, 0) == 0);
  int alen = sizeof(addr);
  assert(uv_udp_getsockname(&g_udp_srv, (struct sockaddr*)&addr, &alen) == 0);
  assert(uv_udp_recv_start(&g_udp_srv, alloc_cb, udp_recv_cb) == 0);

  assert(uv_udp_init(&loop, &g_udp_cli) == 0);
  uv_buf_t msg = uv_buf_init("udp-hello!", 10);
  assert(uv_udp_send(&g_udp_sreq, &g_udp_cli, &msg, 1, (const struct sockaddr*)&addr, udp_send_cb) == 0);
  assert(uv_run(&loop, UV_RUN_DEFAULT) == 0);

  assert(g_udp_send_cb_called == 1);
  assert(g_udp_got_len == 10 && memcmp(g_udp_got, "udp-hello!", 10) == 0);
  assert(uv_loop_close(&loop) == 0);
  printf("  PASS: test_udp_send_recv\n");
}

/* --- 6. uv_poll + uv_pipe + uv_fileno --- */
static int g_poll_read_ok = 0;
static int g_poll_fds[2];

static void poll_cb(uv_poll_t* h, int status, int events) {
  assert(status == 0);
  if (events & UV_READABLE) {
    char b[16];
    ssize_t n = read(g_poll_fds[0], b, sizeof(b));
    assert(n == 4 && memcmp(b, "ping", 4) == 0);
    g_poll_read_ok = 1;
    assert(uv_poll_stop(h) == 0);
    uv_close((uv_handle_t*)h, NULL);
  }
}

static void test_poll_and_fileno(void) {
  assert(uv_pipe(g_poll_fds, UV_NONBLOCK_PIPE, UV_NONBLOCK_PIPE) == 0);
  uv_loop_t loop;
  assert(uv_loop_init(&loop) == 0);
  uv_poll_t poll;
  assert(uv_poll_init(&loop, &poll, g_poll_fds[0]) == 0);

  uv_os_fd_t got_fd = -1;
  assert(uv_fileno((const uv_handle_t*)&poll, &got_fd) == 0);
  assert(got_fd == g_poll_fds[0]);

  assert(uv_poll_start(&poll, UV_READABLE, poll_cb) == 0);
  assert(write(g_poll_fds[1], "ping", 4) == 4);
  assert(uv_run(&loop, UV_RUN_DEFAULT) == 0);
  assert(g_poll_read_ok == 1);
  assert(uv_loop_close(&loop) == 0);
  close(g_poll_fds[0]);
  close(g_poll_fds[1]);
  printf("  PASS: test_poll_and_fileno\n");
}

int main(void) {
  printf("Running stock <uv.h> drop-in Phase 2 networking suite against tesserlang/libuv...\n");
  test_ip_addr_and_name();
  test_tcp_echo_and_shutdown();
  test_tcp_large_backpressure();
  test_pipe_unix_socket();
  test_udp_send_recv();
  test_poll_and_fileno();
  printf("ALL 6 PHASE 2 STOCK <uv.h> NETWORKING TESTS PASSED!\n");
  return 0;
}
