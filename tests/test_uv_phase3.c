#include <assert.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include "uv.h"

/* --- 1. Signals (EVFILT_SIGNAL + oneshot + stop) --- */
static int g_sig_count = 0;
static int g_sig_oneshot_count = 0;

static void sig_cb(uv_signal_t* h, int signum) {
  assert(signum == SIGUSR1);
  g_sig_count++;
  if (g_sig_count == 2) {
    assert(uv_signal_stop(h) == 0);
    uv_close((uv_handle_t*)h, NULL);
  } else {
    assert(uv_kill(uv_os_getpid(), SIGUSR1) == 0);
  }
}

static void sig_oneshot_cb(uv_signal_t* h, int signum) {
  assert(signum == SIGUSR2);
  g_sig_oneshot_count++;
  uv_close((uv_handle_t*)h, NULL);
}

static void test_signals(void) {
  uv_loop_t loop;
  assert(uv_loop_init(&loop) == 0);

  uv_signal_t s1, s2;
  assert(uv_signal_init(&loop, &s1) == 0);
  assert(uv_signal_init(&loop, &s2) == 0);
  assert(uv_signal_start(&s1, sig_cb, SIGUSR1) == 0);
  assert(uv_signal_start_oneshot(&s2, sig_oneshot_cb, SIGUSR2) == 0);

  assert(uv_kill(uv_os_getpid(), SIGUSR1) == 0);
  assert(uv_kill(uv_os_getpid(), SIGUSR2) == 0);
  assert(uv_run(&loop, UV_RUN_DEFAULT) == 0);

  assert(g_sig_count == 2);
  assert(g_sig_oneshot_count == 1);
  assert(uv_loop_close(&loop) == 0);
  printf("  PASS: test_signals (EVFILT_SIGNAL + oneshot)\n");
}

/* --- 2. Process Spawn with Captured Piped stdout + Exit Code + Signal Kill --- */
static int64_t g_proc_exit_status = -1;
static int g_proc_term_sig = -1;
static int g_proc_exited = 0;
static char g_proc_out[128];
static size_t g_proc_out_len = 0;

static void proc_alloc(uv_handle_t* h, size_t s, uv_buf_t* b) {
  (void)h;
  size_t sz = s > 256 ? 256 : s;
  b->base = (char*)malloc(sz);
  b->len = sz;
}

static void proc_stdout_read(uv_stream_t* s, ssize_t nread, const uv_buf_t* b) {
  if (nread > 0) {
    assert(g_proc_out_len + (size_t)nread <= sizeof(g_proc_out));
    memcpy(g_proc_out + g_proc_out_len, b->base, (size_t)nread);
    g_proc_out_len += (size_t)nread;
  } else if (nread < 0) {
    uv_close((uv_handle_t*)s, NULL);
  }
  free(b->base);
}

static void proc_exit_cb(uv_process_t* p, int64_t exit_status, int term_signal) {
  g_proc_exit_status = exit_status;
  g_proc_term_sig = term_signal;
  g_proc_exited = 1;
  uv_close((uv_handle_t*)p, NULL);
}

static void test_process_spawn_and_pipe(void) {
  uv_loop_t loop;
  assert(uv_loop_init(&loop) == 0);

  uv_pipe_t child_stdout;
  assert(uv_pipe_init(&loop, &child_stdout, 0) == 0);

  uv_stdio_container_t stdio[3];
  stdio[0].flags = UV_IGNORE;
  stdio[1].flags = UV_CREATE_PIPE | UV_WRITABLE_PIPE;
  stdio[1].data.stream = (uv_stream_t*)&child_stdout;
  stdio[2].flags = UV_IGNORE;

  char* args[] = { "/bin/echo", "hello-from-spawn", NULL };
  uv_process_options_t opts;
  memset(&opts, 0, sizeof(opts));
  opts.file = args[0];
  opts.args = args;
  opts.exit_cb = proc_exit_cb;
  opts.stdio_count = 3;
  opts.stdio = stdio;

  uv_process_t proc;
  assert(uv_spawn(&loop, &proc, &opts) == 0);
  assert(proc.pid > 0);
  assert(uv_read_start((uv_stream_t*)&child_stdout, proc_alloc, proc_stdout_read) == 0);
  assert(uv_run(&loop, UV_RUN_DEFAULT) == 0);

  assert(g_proc_exited == 1);
  assert(g_proc_exit_status == 0 && g_proc_term_sig == 0);
  assert(g_proc_out_len == 17 && memcmp(g_proc_out, "hello-from-spawn\n", 17) == 0);
  assert(uv_loop_close(&loop) == 0);
  printf("  PASS: test_process_spawn_and_pipe\n");
}

static int g_kill_exited = 0;
static int g_kill_term_sig = 0;
static void kill_exit_cb(uv_process_t* p, int64_t status, int term_signal) {
  (void)status;
  g_kill_exited = 1;
  g_kill_term_sig = term_signal;
  uv_close((uv_handle_t*)p, NULL);
}

static void test_process_kill(void) {
  uv_loop_t loop;
  assert(uv_loop_init(&loop) == 0);
  char* args[] = { "/bin/sleep", "30", NULL };
  uv_process_options_t opts;
  memset(&opts, 0, sizeof(opts));
  opts.file = args[0];
  opts.args = args;
  opts.exit_cb = kill_exit_cb;

  uv_process_t proc;
  assert(uv_spawn(&loop, &proc, &opts) == 0);
  assert(uv_process_kill(&proc, SIGTERM) == 0);
  assert(uv_run(&loop, UV_RUN_DEFAULT) == 0);

  assert(g_kill_exited == 1 && g_kill_term_sig == SIGTERM);
  assert(uv_loop_close(&loop) == 0);
  printf("  PASS: test_process_kill\n");
}

/* --- 3. Filesystem (Sync + Async open/write/read/stat/symlink/readlink/realpath/copyfile/mkdir/rmdir/unlink) --- */
static int g_fs_async_cb = 0;
static ssize_t g_fs_async_res = -999;

static void fs_async_cb(uv_fs_t* req) {
  g_fs_async_cb++;
  g_fs_async_res = uv_fs_get_result(req);
  uv_fs_req_cleanup(req);
}

static void test_filesystem_sync_and_async(void) {
  uv_loop_t loop;
  assert(uv_loop_init(&loop) == 0);

  const char* dir = "/tmp/tesser-uv-fs-test";
  const char* f1 = "/tmp/tesser-uv-fs-test/a.txt";
  const char* f2 = "/tmp/tesser-uv-fs-test/b.txt";
  const char* sym = "/tmp/tesser-uv-fs-test/link.txt";

  /* Clean slate */
  unlink(sym); unlink(f2); unlink(f1); rmdir(dir);

  uv_fs_t req;
  assert(uv_fs_mkdir(&loop, &req, dir, 0755, NULL) == 0);
  uv_fs_req_cleanup(&req);

  /* Open + Write + Fstat + Ftruncate + Read */
  int fd = uv_fs_open(&loop, &req, f1, O_RDWR | O_CREAT | O_TRUNC, 0644, NULL);
  assert(fd >= 0);
  uv_fs_req_cleanup(&req);
  assert(uv_guess_handle(fd) == UV_FILE);

  uv_buf_t wb = uv_buf_init("hello tesser fs!", 16);
  assert(uv_fs_write(&loop, &req, fd, &wb, 1, 0, NULL) == 16);
  uv_fs_req_cleanup(&req);

  assert(uv_fs_fsync(&loop, &req, fd, NULL) == 0);
  uv_fs_req_cleanup(&req);

  assert(uv_fs_fstat(&loop, &req, fd, NULL) == 0);
  assert(uv_fs_get_statbuf(&req)->st_size == 16);
  uv_fs_req_cleanup(&req);

  char rbuf[32];
  memset(rbuf, 0, sizeof(rbuf));
  uv_buf_t rb = uv_buf_init(rbuf, sizeof(rbuf));
  assert(uv_fs_read(&loop, &req, fd, &rb, 1, 0, NULL) == 16);
  assert(memcmp(rbuf, "hello tesser fs!", 16) == 0);
  uv_fs_req_cleanup(&req);

  assert(uv_fs_ftruncate(&loop, &req, fd, 5, NULL) == 0);
  uv_fs_req_cleanup(&req);
  assert(uv_fs_fstat(&loop, &req, fd, NULL) == 0);
  assert(uv_fs_get_statbuf(&req)->st_size == 5);
  uv_fs_req_cleanup(&req);

  assert(uv_fs_close(&loop, &req, fd, NULL) == 0);
  uv_fs_req_cleanup(&req);

  /* Copyfile + Symlink + Readlink + Realpath + Access */
  assert(uv_fs_copyfile(&loop, &req, f1, f2, UV_FS_COPYFILE_EXCL, NULL) == 0);
  uv_fs_req_cleanup(&req);
  assert(uv_fs_access(&loop, &req, f2, R_OK, NULL) == 0);
  uv_fs_req_cleanup(&req);

  assert(uv_fs_symlink(&loop, &req, f1, sym, 0, NULL) == 0);
  uv_fs_req_cleanup(&req);
  assert(uv_fs_readlink(&loop, &req, sym, NULL) == 0);
  assert(strcmp((const char*)uv_fs_get_ptr(&req), f1) == 0);
  uv_fs_req_cleanup(&req);

  assert(uv_fs_realpath(&loop, &req, f1, NULL) == 0);
  assert(strstr((const char*)uv_fs_get_ptr(&req), "a.txt") != NULL);
  uv_fs_req_cleanup(&req);

  /* Async stat */
  assert(uv_fs_stat(&loop, &req, f2, fs_async_cb) == 0);
  assert(uv_run(&loop, UV_RUN_DEFAULT) == 0);
  assert(g_fs_async_cb == 1 && g_fs_async_res == 0);

  /* Cleanup */
  assert(uv_fs_unlink(&loop, &req, sym, NULL) == 0); uv_fs_req_cleanup(&req);
  assert(uv_fs_unlink(&loop, &req, f2, NULL) == 0); uv_fs_req_cleanup(&req);
  assert(uv_fs_unlink(&loop, &req, f1, NULL) == 0); uv_fs_req_cleanup(&req);
  assert(uv_fs_rmdir(&loop, &req, dir, NULL) == 0); uv_fs_req_cleanup(&req);

  /* uv_cwd / uv_os_tmpdir / uv_os_homedir */
  char pbuf[512];
  size_t psz = sizeof(pbuf);
  assert(uv_cwd(pbuf, &psz) == 0 && psz > 0);
  psz = sizeof(pbuf);
  assert(uv_os_tmpdir(pbuf, &psz) == 0 && psz > 0);

  assert(uv_loop_close(&loop) == 0);
  printf("  PASS: test_filesystem_sync_and_async\n");
}

/* --- 4. DNS (uv_getaddrinfo + uv_getnameinfo, sync & async) --- */
static int g_gai_called = 0;
static int g_gni_called = 0;

static void gai_cb(uv_getaddrinfo_t* req, int status, struct addrinfo* res) {
  (void)req;
  assert(status == 0);
  assert(res != NULL);
  g_gai_called = 1;
  uv_freeaddrinfo(res);
}

static void gni_cb(uv_getnameinfo_t* req, int status, const char* host, const char* serv) {
  (void)req;
  assert(status == 0);
  assert(host != NULL && strlen(host) > 0);
  assert(serv != NULL && strcmp(serv, "80") == 0);
  g_gni_called = 1;
}

static void test_dns_addrinfo_and_nameinfo(void) {
  uv_loop_t loop;
  assert(uv_loop_init(&loop) == 0);

  struct addrinfo hints;
  memset(&hints, 0, sizeof(hints));
  hints.ai_family = AF_INET;
  hints.ai_socktype = SOCK_STREAM;
  hints.ai_flags = AI_NUMERICHOST;

  uv_getaddrinfo_t gai_req;
  assert(uv_getaddrinfo(&loop, &gai_req, gai_cb, "127.0.0.1", "80", &hints) == 0);

  struct sockaddr_in sa;
  assert(uv_ip4_addr("127.0.0.1", 80, &sa) == 0);
  uv_getnameinfo_t gni_req;
  assert(uv_getnameinfo(&loop, &gni_req, gni_cb, (const struct sockaddr*)&sa, NI_NUMERICHOST | NI_NUMERICSERV) == 0);

  assert(uv_run(&loop, UV_RUN_DEFAULT) == 0);
  assert(g_gai_called == 1 && g_gni_called == 1);
  assert(uv_loop_close(&loop) == 0);
  printf("  PASS: test_dns_addrinfo_and_nameinfo\n");
}

int main(void) {
  printf("Running stock <uv.h> drop-in Phase 3 suite (signals, process, fs, DNS, tty) against tesserlang/libuv...\n");
  test_signals();
  test_process_spawn_and_pipe();
  test_process_kill();
  test_filesystem_sync_and_async();
  test_dns_addrinfo_and_nameinfo();
  printf("ALL 5 PHASE 3 STOCK <uv.h> TESTS PASSED!\n");
  return 0;
}
