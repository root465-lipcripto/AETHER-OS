#ifndef AETHER_TERMINAL_JOB_H
#define AETHER_TERMINAL_JOB_H
#include "terminal_pipeline.h"

typedef void (*terminal_emit)(char byte);
const char *terminal_job_start(const struct terminal_plan *plan, const char *cwd);
bool terminal_job_active(void);
bool terminal_job_interactive(void);
int64_t terminal_job_input(const char *bytes, unsigned length);
/* 0 means running, 1 means success, -1 means failure. */
int terminal_job_tick(terminal_emit emit, bool *progress);
const char *terminal_job_error(void);
void terminal_job_cancel(void);
#endif
