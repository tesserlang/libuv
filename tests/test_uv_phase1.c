/* Drop-in C11 verification suite compiled directly against unmodified stock <uv.h> (libuv v1.50.0)
 * and linked against tesserlang/libuv's build/libuv.a. */
#include <assert.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <uv.h>

static int g_pass = 0;
#define CHECK(cond) do { \
  if (!(cond)) { \
    fprintf(stderr, "FAIL at %s:%d: %s\n", __FILE__, __LINE__, #cond); \
    exit(1); \
  } \
} while (0)

#define RUN_TEST(fn) do { \
  fn(); \
  g_pass++; \
  printf("  PASS: %s\n", #fn); \
} while (0)

/* --- 1. Version, errors, sizes, buf_init --- */
static void test_version_and_errors(void) {
  CHECK(uv_version() == UV_VERSION_HEX);
  CHECK(strcmp(uv_version_string(), "1.50.0") == 0);
  CHECK(strcmp(uv_err_name(0), "OK") == 0);
  CHECK(strcmp(uv_err_name(UV_EINVAL), "EINVAL") == 0);
  CHECK(strcmp(uv_err_name(UV_EBUSY), "EBUSY") == 0);
  CHECK(strcmp(uv_err_name(UV_EOF), "EOF") == 0);
  CHECK(strcmp(uv_strerror(UV_EINVAL), "invalid argument") == 0);
  CHECK(uv_translate_sys_error(22) == UV_EINVAL);
  CHECK(uv_loop_size() == sizeof(uv_loop_t));
  CHECK(uv_handle_size(UV_TIMER) == sizeof(uv_timer_t));
  CHECK(uv_handle_size(UV_IDLE) == sizeof(uv_idle_t));
  CHECK(uv_handle_size(UV_PREPARE) == sizeof(uv_prepare_t));
  CHECK(uv_handle_size(UV_CHECK) == sizeof(uv_check_t));
  CHECK(uv_handle_size(UV_ASYNC) == sizeof(uv_async_t));
  CHECK(uv_req_size(UV_WORK) == sizeof(uv_work_t));
  CHECK(strcmp(uv_handle_type_name(UV_TIMER), "timer") == 0);
  CHECK(strcmp(uv_req_type_name(UV_WORK), "work") == 0);

  char mem[16] = "hello";
  uv_buf_t b = uv_buf_init(mem, 5);
  CHECK(b.base == mem && b.len == 5);
}

/* --- 2. Upstream loop_stop & loop_stop_before_run --- */
static uv_prepare_t ls_prepare;
static uv_timer_t ls_timer;
static int ls_prepare_called = 0;
static int ls_timer_called = 0;

static void ls_prepare_cb(uv_prepare_t* h) {
  CHECK(h == &ls_prepare);
  ls_prepare_called++;
  if (ls_prepare_called == 5)
    uv_prepare_stop(h);
}

static void ls_timer_cb(uv_timer_t* h) {
  CHECK(h == &ls_timer);
  ls_timer_called++;
  if (ls_timer_called == 1)
    uv_stop(uv_handle_get_loop((uv_handle_t*)h));
  else if (ls_timer_called == 5)
    uv_timer_stop(h);
}

static void close_noop(uv_handle_t* h) { (void)h; }

static void test_loop_stop(void) {
  uv_loop_t loop;
  CHECK(uv_loop_init(&loop) == 0);
  ls_prepare_called = 0;
  ls_timer_called = 0;

  CHECK(uv_prepare_init(&loop, &ls_prepare) == 0);
  CHECK(uv_prepare_start(&ls_prepare, ls_prepare_cb) == 0);
  CHECK(uv_timer_init(&loop, &ls_timer) == 0);
  CHECK(uv_timer_start(&ls_timer, ls_timer_cb, 15, 15) == 0);

  int r = uv_run(&loop, UV_RUN_DEFAULT);
  CHECK(r != 0);
  CHECK(ls_timer_called == 1);

  r = uv_run(&loop, UV_RUN_NOWAIT);
  CHECK(r != 0);
  CHECK(ls_prepare_called > 1);

  r = uv_run(&loop, UV_RUN_DEFAULT);
  CHECK(r == 0);
  CHECK(ls_timer_called == 5);
  CHECK(ls_prepare_called == 5);

  /* Closing loop with open handles must return UV_EBUSY */
  CHECK(uv_loop_close(&loop) == UV_EBUSY);
  uv_close((uv_handle_t*)&ls_prepare, close_noop);
  uv_close((uv_handle_t*)&ls_timer, close_noop);
  CHECK(uv_run(&loop, UV_RUN_DEFAULT) == 0);
  CHECK(uv_loop_close(&loop) == 0);
}

static void abort_timer_cb(uv_timer_t* h) { (void)h; abort(); }

static void test_loop_stop_before_run(void) {
  uv_loop_t loop;
  uv_timer_t t;
  CHECK(uv_loop_init(&loop) == 0);
  CHECK(uv_timer_init(&loop, &t) == 0);
  CHECK(uv_timer_start(&t, abort_timer_cb, 0, 0) == 0);
  uv_stop(&loop);
  CHECK(uv_run(&loop, UV_RUN_DEFAULT) != 0);
  uv_close((uv_handle_t*)&t, NULL);
  CHECK(uv_run(&loop, UV_RUN_DEFAULT) == 0);
  CHECK(uv_loop_close(&loop) == 0);
}

/* --- 3. Upstream timer_again semantics --- */
static uv_timer_t ta_dummy, ta_rep1, ta_rep2;
static int ta_close_cnt = 0, ta_rep1_cnt = 0, ta_rep2_cnt = 0, ta_rep2_allowed = 0;

static void ta_close_cb(uv_handle_t* h) { CHECK(h != NULL); ta_close_cnt++; }

static void ta_rep1_cb(uv_timer_t* h) {
  CHECK(h == &ta_rep1);
  CHECK(uv_timer_get_repeat(h) == 15);
  ta_rep1_cnt++;
  CHECK(uv_timer_again(&ta_rep2) == 0);
  if (ta_rep1_cnt == 5) {
    uv_close((uv_handle_t*)h, ta_close_cb);
    ta_rep2_allowed = 1;
  }
}

static void ta_rep2_cb(uv_timer_t* h) {
  CHECK(h == &ta_rep2);
  CHECK(ta_rep2_allowed);
  ta_rep2_cnt++;
  if (uv_timer_get_repeat(h) == 0) {
    CHECK(uv_is_active((uv_handle_t*)h) == 0);
    uv_close((uv_handle_t*)h, ta_close_cb);
    return;
  }
  CHECK(uv_timer_get_repeat(h) == 40);
  uv_timer_set_repeat(h, 0);
}

static void test_timer_again(void) {
  uv_loop_t* loop = uv_default_loop();
  CHECK(loop != NULL);
  CHECK(uv_now(loop) > 0);
  ta_close_cnt = ta_rep1_cnt = ta_rep2_cnt = ta_rep2_allowed = 0;

  CHECK(uv_timer_init(loop, &ta_dummy) == 0);
  CHECK(uv_timer_again(&ta_dummy) == UV_EINVAL);
  uv_unref((uv_handle_t*)&ta_dummy);
  CHECK(uv_has_ref((uv_handle_t*)&ta_dummy) == 0);

  CHECK(uv_timer_init(loop, &ta_rep1) == 0);
  CHECK(uv_timer_start(&ta_rep1, ta_rep1_cb, 15, 0) == 0);
  CHECK(uv_timer_get_repeat(&ta_rep1) == 0);
  uv_timer_set_repeat(&ta_rep1, 15);
  CHECK(uv_timer_get_repeat(&ta_rep1) == 15);

  CHECK(uv_timer_init(loop, &ta_rep2) == 0);
  CHECK(uv_timer_start(&ta_rep2, ta_rep2_cb, 40, 40) == 0);

  CHECK(uv_run(loop, UV_RUN_DEFAULT) == 0);
  CHECK(ta_rep1_cnt == 5);
  CHECK(ta_rep2_cnt == 2);
  CHECK(ta_close_cnt == 2);

  uv_close((uv_handle_t*)&ta_dummy, NULL);
  CHECK(uv_run(loop, UV_RUN_DEFAULT) == 0);
  CHECK(uv_loop_close(loop) == 0);
}

/* --- 4. Timer exact ordering (timeout + start_id tie breaking) --- */
static int ord_seq[64];
static int ord_pos = 0;

static void ord_timer_cb(uv_timer_t* h) {
  int id = (int)(intptr_t)uv_handle_get_data((uv_handle_t*)h);
  ord_seq[ord_pos++] = id;
  uv_close((uv_handle_t*)h, NULL);
}

static void test_timer_order(void) {
  uv_loop_t loop;
  uv_timer_t timers[12];
  CHECK(uv_loop_init(&loop) == 0);
  ord_pos = 0;

  uint64_t delays[12] = { 30, 10, 10, 0, 20, 0, 10, 30, 0, 20, 5, 5 };
  for (int i = 0; i < 12; i++) {
    CHECK(uv_timer_init(&loop, &timers[i]) == 0);
    uv_handle_set_data((uv_handle_t*)&timers[i], (void*)(intptr_t)i);
    CHECK(uv_timer_start(&timers[i], ord_timer_cb, delays[i], 0) == 0);
  }
  CHECK(uv_run(&loop, UV_RUN_DEFAULT) == 0);
  CHECK(ord_pos == 12);
  /* Exact expected order by (delay, start_id) */
  int want[12] = { 3, 5, 8, 10, 11, 1, 2, 6, 4, 9, 0, 7 };
  for (int i = 0; i < 12; i++) {
    CHECK(ord_seq[i] == want[i]);
  }
  CHECK(uv_loop_close(&loop) == 0);
}

/* --- 5. Idle / Prepare / Check exact phase order + uv_walk --- */
static int phase_log[16];
static int phase_n = 0;
static uv_idle_t p_idle;
static uv_prepare_t p_prep;
static uv_check_t p_chk;

static void p_idle_cb(uv_idle_t* h) { (void)h; phase_log[phase_n++] = 1; }
static void p_prep_cb(uv_prepare_t* h) { phase_log[phase_n++] = 2; uv_prepare_stop(h); }
static void p_chk_cb(uv_check_t* h) {
  phase_log[phase_n++] = 3;
  uv_idle_stop(&p_idle);
  uv_check_stop(h);
}
static void walk_counter(uv_handle_t* h, void* arg) { (void)h; (*(int*)arg)++; }

static void test_hook_phase_order_and_walk(void) {
  uv_loop_t loop;
  CHECK(uv_loop_init(&loop) == 0);
  phase_n = 0;

  CHECK(uv_idle_init(&loop, &p_idle) == 0);
  CHECK(uv_prepare_init(&loop, &p_prep) == 0);
  CHECK(uv_check_init(&loop, &p_chk) == 0);
  CHECK(uv_idle_start(&p_idle, p_idle_cb) == 0);
  CHECK(uv_prepare_start(&p_prep, p_prep_cb) == 0);
  CHECK(uv_check_start(&p_chk, p_chk_cb) == 0);

  int walked = 0;
  uv_walk(&loop, walk_counter, &walked);
  CHECK(walked == 3);
  CHECK(uv_backend_timeout(&loop) == 0); /* active idle forces 0 timeout */

  CHECK(uv_run(&loop, UV_RUN_DEFAULT) == 0);
  CHECK(phase_n == 3);
  CHECK(phase_log[0] == 1 && phase_log[1] == 2 && phase_log[2] == 3);

  uv_close((uv_handle_t*)&p_idle, NULL);
  uv_close((uv_handle_t*)&p_prep, NULL);
  uv_close((uv_handle_t*)&p_chk, NULL);
  CHECK(uv_run(&loop, UV_RUN_DEFAULT) == 0);
  CHECK(uv_loop_close(&loop) == 0);
}

/* --- 6. Cross-thread lock-free uv_async_send + uv_thread_create --- */
static uv_async_t g_async;
static _Atomic int g_async_sends = 0;
static int g_async_cb_calls = 0;

static void async_sender_thread(void* arg) {
  uv_async_t* a = (uv_async_t*)arg;
  for (int i = 0; i < 50; i++) {
    atomic_fetch_add(&g_async_sends, 1);
    CHECK(uv_async_send(a) == 0);
    if (i % 10 == 0) uv_sleep(1);
  }
}

static void async_cb(uv_async_t* h) {
  g_async_cb_calls++;
  if (atomic_load(&g_async_sends) >= 200) {
    uv_close((uv_handle_t*)h, NULL);
  }
}

static void test_async_multithread(void) {
  uv_loop_t loop;
  uv_thread_t threads[4];
  CHECK(uv_loop_init(&loop) == 0);
  atomic_store(&g_async_sends, 0);
  g_async_cb_calls = 0;

  CHECK(uv_async_init(&loop, &g_async, async_cb) == 0);
  for (int i = 0; i < 4; i++) {
    CHECK(uv_thread_create(&threads[i], async_sender_thread, &g_async) == 0);
  }
  CHECK(uv_run(&loop, UV_RUN_DEFAULT) == 0);
  for (int i = 0; i < 4; i++) {
    CHECK(uv_thread_join(&threads[i]) == 0);
  }
  CHECK(atomic_load(&g_async_sends) == 200);
  CHECK(g_async_cb_calls >= 1);
  CHECK(uv_loop_close(&loop) == 0);
}

/* --- 7. Threadpool uv_queue_work + after_work_cb on loop thread --- */
static uv_thread_t g_main_tid;
static _Atomic int g_work_ran = 0;
static int g_after_ran = 0;

static void work_cb(uv_work_t* req) {
  int* val = (int*)uv_req_get_data((uv_req_t*)req);
  *val = (*val) * 2 + 1;
  atomic_fetch_add(&g_work_ran, 1);
}

static void after_work_cb(uv_work_t* req, int status) {
  CHECK(status == 0);
  uv_thread_t cur = uv_thread_self();
  CHECK(uv_thread_equal(&g_main_tid, &cur) != 0);
  g_after_ran++;
  (void)req;
}

static void test_queue_work(void) {
  uv_loop_t loop;
  uv_work_t reqs[8];
  int vals[8];
  CHECK(uv_loop_init(&loop) == 0);
  g_main_tid = uv_thread_self();
  atomic_store(&g_work_ran, 0);
  g_after_ran = 0;

  for (int i = 0; i < 8; i++) {
    vals[i] = i + 10;
    uv_req_set_data((uv_req_t*)&reqs[i], &vals[i]);
    CHECK(uv_queue_work(&loop, &reqs[i], work_cb, after_work_cb) == 0);
  }
  CHECK(uv_loop_alive(&loop) != 0);
  CHECK(uv_run(&loop, UV_RUN_DEFAULT) == 0);
  CHECK(atomic_load(&g_work_ran) == 8);
  CHECK(g_after_ran == 8);
  for (int i = 0; i < 8; i++) {
    CHECK(vals[i] == (i + 10) * 2 + 1);
  }
  CHECK(uv_loop_close(&loop) == 0);
}

/* --- 8. Mutex, RWLock, Condvar, Once, TLS Key --- */
static uv_once_t g_once = UV_ONCE_INIT;
static int g_once_cnt = 0;
static void once_cb(void) { g_once_cnt++; }

static void test_sync_primitives(void) {
  uv_mutex_t m;
  CHECK(uv_mutex_init(&m) == 0);
  uv_mutex_lock(&m);
  CHECK(uv_mutex_trylock(&m) != 0);
  uv_mutex_unlock(&m);
  uv_mutex_destroy(&m);

  uv_mutex_t rm;
  CHECK(uv_mutex_init_recursive(&rm) == 0);
  uv_mutex_lock(&rm);
  uv_mutex_lock(&rm);
  uv_mutex_unlock(&rm);
  uv_mutex_unlock(&rm);
  uv_mutex_destroy(&rm);

  uv_rwlock_t rw;
  CHECK(uv_rwlock_init(&rw) == 0);
  uv_rwlock_rdlock(&rw);
  CHECK(uv_rwlock_tryrdlock(&rw) == 0);
  uv_rwlock_rdunlock(&rw);
  uv_rwlock_rdunlock(&rw);
  uv_rwlock_wrlock(&rw);
  CHECK(uv_rwlock_tryrdlock(&rw) != 0);
  uv_rwlock_wrunlock(&rw);
  uv_rwlock_destroy(&rw);

  uv_cond_t cv;
  CHECK(uv_mutex_init(&m) == 0);
  CHECK(uv_cond_init(&cv) == 0);
  uv_mutex_lock(&m);
  int tr = uv_cond_timedwait(&cv, &m, 5000000ULL); /* 5ms timeout */
  CHECK(tr == UV_ETIMEDOUT);
  uv_mutex_unlock(&m);
  uv_cond_destroy(&cv);
  uv_mutex_destroy(&m);

  uv_once(&g_once, once_cb);
  uv_once(&g_once, once_cb);
  CHECK(g_once_cnt == 1);

  uv_key_t key;
  CHECK(uv_key_create(&key) == 0);
  int sentinel = 42;
  uv_key_set(&key, &sentinel);
  CHECK(uv_key_get(&key) == &sentinel);
  uv_key_delete(&key);
}

int main(void) {
  printf("Running stock <uv.h> drop-in Phase 1 suite against tesserlang/libuv...\n");
  RUN_TEST(test_version_and_errors);
  RUN_TEST(test_loop_stop);
  RUN_TEST(test_loop_stop_before_run);
  RUN_TEST(test_timer_again);
  RUN_TEST(test_timer_order);
  RUN_TEST(test_hook_phase_order_and_walk);
  RUN_TEST(test_async_multithread);
  RUN_TEST(test_queue_work);
  RUN_TEST(test_sync_primitives);
  printf("ALL %d STOCK <uv.h> TESTS PASSED!\n", g_pass);
  return 0;
}
