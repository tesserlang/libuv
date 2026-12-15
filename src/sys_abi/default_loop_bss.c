/* Static .bss storage for process-wide uv_default_loop() singleton.
 * Contains zero logic; all initialization and atomic state transitions live in Tesser. */
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/stat.h>

static _Alignas(8) unsigned char tesser_uv_default_loop_buf[1072];
static int32_t tesser_uv_default_loop_init_flag = 0;

void* tesser_uv_default_loop_slot(void) {
  return (void*)tesser_uv_default_loop_buf;
}

int32_t* tesser_uv_default_loop_state(void) {
  return &tesser_uv_default_loop_init_flag;
}

int32_t tesser_uv_errno(void) {
  return errno;
}

int32_t tesser_uv_fstat(int32_t fd, void* st) {
  return fstat(fd, (struct stat*)st);
}

char* tesser_uv_realpath(const char* path, char* resolved) {
  return realpath(path, resolved);
}
