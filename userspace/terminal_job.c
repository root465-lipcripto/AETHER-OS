#include "terminal_job.h"
#include "terminal_core.h"

#define CHUNK 256u
#define FILE_LIMIT 65536u

enum source_type { SOURCE_INPUT, SOURCE_TEXT, SOURCE_FILE };
struct packet { char data[CHUNK]; unsigned length; bool eof, delivered; };
struct process { uint64_t handle; bool done; };
static struct {
    bool active, failed, input_closed, sink_file;
    enum source_type source;
    struct process processes[TERMINAL_STAGE_MAX];
    struct packet packets[TERMINAL_STAGE_MAX + 1u];
    unsigned count, text_length, text_at, sink_length;
    uint64_t file_offset;
    char source_path[AETHER_AFS_PATH_MAX + 1u], sink_path[AETHER_AFS_PATH_MAX + 1u];
    char text[256], sink[FILE_LIMIT];
    const char *error;
} job;

static size_t size_of(const char *s) {
    size_t n = 0;
    while (s[n]) ++n;
    return n;
}
static bool same(const char *a, const char *b) {
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}
static void reset(void) {
    uint8_t *p = (uint8_t *)&job;
    for (size_t i = 0; i < sizeof(job); ++i) p[i] = 0;
}
static int64_t read_file(const char *path, uint64_t offset, char *buf, unsigned n) {
    return aether_syscall6(AETHER_SYS_AFS_PATH_READ, (uintptr_t)path, size_of(path),
                           offset, (uintptr_t)buf, n, 0);
}
static void stop_processes(void) {
    for (unsigned i = 0; i < job.count; ++i)
        if (job.processes[i].handle)
            (void)aether_call1(AETHER_SYS_TASK_TERMINATE, job.processes[i].handle);
    for (unsigned i = 0; i < job.count; ++i)
        if (job.processes[i].handle) {
            (void)aether_call1(AETHER_SYS_TASK_WAIT, job.processes[i].handle);
            job.processes[i].handle = 0;
        }
}
void terminal_job_cancel(void) {
    if (job.active) stop_processes();
    job.active = false;
}
bool terminal_job_active(void) { return job.active; }
bool terminal_job_interactive(void) {
    return job.active && job.source == SOURCE_INPUT && !job.input_closed && job.count;
}
const char *terminal_job_error(void) { return job.error ? job.error : "Pipeline failed."; }
static int fail(const char *message) {
    job.error = message;
    terminal_job_cancel();
    return -1;
}
int64_t terminal_job_input(const char *bytes, unsigned length) {
    if (!terminal_job_interactive()) return -(int64_t)AETHER_EINVAL;
    int64_t result = aether_call3(AETHER_SYS_TASK_INPUT_WRITE, job.processes[0].handle,
                                  (uintptr_t)bytes, length);
    if (!length && result == 0) job.input_closed = true;
    return result;
}

const char *terminal_job_start(const struct terminal_plan *plan, const char *cwd) {
    if (job.active) return "A pipeline is already running.";
    reset();
    if (!plan || !plan->count) return "Invalid pipeline.";
    unsigned first = 0;
    const struct terminal_stage *source = &plan->stages[0];
    if (same(source->words[0], "echo")) {
        if (plan->input_path) return "echo does not accept input redirection.";
        job.source = SOURCE_TEXT;
        for (unsigned i = 1; i < source->count; ++i) {
            if (i > 1) job.text[job.text_length++] = ' ';
            size_t n = size_of(source->words[i]);
            for (size_t j = 0; j < n; ++j) job.text[job.text_length++] = source->words[i][j];
        }
        job.text[job.text_length++] = '\n';
        ++first;
    } else if (same(source->words[0], "cat")) {
        if (source->count != 2 || plan->input_path ||
            !terminal_path(cwd, source->words[1], job.source_path))
            return "Use cat PATH as the first stage.";
        job.source = SOURCE_FILE;
        ++first;
    } else if (plan->input_path) {
        if (!terminal_path(cwd, plan->input_path, job.source_path)) return "Invalid input path.";
        job.source = SOURCE_FILE;
    } else job.source = SOURCE_INPUT;
    if (first == plan->count && !plan->output_path && plan->count > 1)
        return "Invalid pipeline.";
    for (unsigned i = first; i < plan->count; ++i) {
        const struct terminal_stage *stage = &plan->stages[i];
        if (stage->count < 2 || !same(stage->words[0], "run"))
            return "Use run NAME for each program stage.";
        const char *name = stage->words[1];
        if (*name == '/') ++name;
        if (!*name || size_of(name) > AETHER_TASK_FILE_CAP_NAME_MAX)
            return "Invalid program name.";
        for (unsigned j = 2; j < stage->count; ++j)
            if (size_of(stage->words[j]) >= AETHER_TASK_ARG_SIZE) return "Argument too long.";
    }
    if (plan->output_path) {
        if (!terminal_path(cwd, plan->output_path, job.sink_path)) return "Invalid output path.";
        job.sink_file = true;
        if (plan->append) {
            for (;;) {
                char probe;
                unsigned room = FILE_LIMIT - job.sink_length;
                int64_t n = read_file(job.sink_path, job.sink_length,
                    room ? job.sink + job.sink_length : &probe, room ? (room < 4096u ? room : 4096u) : 1u);
                if (n == -AETHER_ENOENT && !job.sink_length) break;
                if (n < 0) return "Cannot read output file for append.";
                if (!n) break;
                if (!room) return "Output exceeds the 64 KiB file limit.";
                job.sink_length += (unsigned)n;
            }
        }
    }
    job.active = true;
    for (unsigned i = first; i < plan->count; ++i) {
        const struct terminal_stage *stage = &plan->stages[i];
        const char *name = stage->words[1];
        if (*name == '/') ++name;
        struct aether_task_args args = {0};
        args.count = stage->count - 2u;
        for (unsigned a = 0; a < args.count; ++a) {
            size_t n = size_of(stage->words[a+2]);
            for (size_t b = 0; b <= n; ++b) args.values[a][b] = stage->words[a+2][b];
        }
        int64_t h = aether_call4(AETHER_SYS_TASK_CREATE_STREAM, (uintptr_t)name,
                                  size_of(name), 0, (uintptr_t)&args);
        if (h <= 0) {
            terminal_job_cancel();
            return "Cannot start pipeline program (missing image or no task slots).";
        }
        job.processes[job.count++].handle = (uint64_t)h;
    }
    return 0;
}

int terminal_job_tick(terminal_emit emit, bool *progress) {
    *progress = false;
    if (!job.active) return job.failed ? -1 : 1;
    struct packet *source = &job.packets[0];
    if (job.source != SOURCE_INPUT && !source->length && !source->eof) {
        if (job.source == SOURCE_TEXT) {
            unsigned n = job.text_length - job.text_at;
            if (n > CHUNK) n = CHUNK;
            for (unsigned i = 0; i < n; ++i) source->data[i] = job.text[job.text_at++];
            source->length = n;
            if (job.text_at == job.text_length) source->eof = true;
        } else {
            int64_t n = read_file(job.source_path, job.file_offset, source->data, CHUNK);
            if (n < 0) return fail("Cannot read input file.");
            source->length = (unsigned)n;
            job.file_offset += (uint64_t)n;
            if (!n) source->eof = true;
        }
        *progress = true;
    }
    /* Forward at most one bounded packet per edge on each pass. A full
       destination retains the packet until its next turn. */
    for (unsigned i = 0; i <= job.count; ++i) {
        struct packet *packet = &job.packets[i];
        if (i == 0 && job.source == SOURCE_INPUT) continue;
        if (packet->length) {
            if (i < job.count) {
                if (!job.processes[i].handle) return fail("A pipeline consumer exited early.");
                int64_t n = aether_call3(AETHER_SYS_TASK_INPUT_WRITE, job.processes[i].handle,
                                         (uintptr_t)packet->data, packet->length);
                if (n == -AETHER_EAGAIN) continue;
                if (n != (int64_t)packet->length) return fail("Pipeline input failed.");
            } else if (job.sink_file) {
                if (packet->length > FILE_LIMIT - job.sink_length)
                    return fail("Output exceeds the 64 KiB file limit.");
                for (unsigned j = 0; j < packet->length; ++j)
                    job.sink[job.sink_length++] = packet->data[j];
            } else {
                for (unsigned j = 0; j < packet->length; ++j) emit(packet->data[j]);
            }
            packet->length = 0;
            *progress = true;
        }
        if (packet->eof && !packet->delivered) {
            if (i < job.count) {
                if (job.processes[i].handle) {
                    int64_t n = aether_call3(AETHER_SYS_TASK_INPUT_WRITE,
                                             job.processes[i].handle, 0, 0);
                    if (n < 0) return fail("Cannot close pipeline input.");
                }
            }
            packet->delivered = true;
            *progress = true;
        }
    }
    for (unsigned i = 0; i < job.count; ++i) {
        struct process *process = &job.processes[i];
        struct packet *out = &job.packets[i+1u];
        if (!process->handle || out->length || out->eof) continue;
        int64_t n = aether_call3(AETHER_SYS_TASK_CAPTURE_READ, process->handle,
                                 (uintptr_t)out->data, CHUNK);
        if (n < 0) return fail("Cannot read pipeline output.");
        if (n > 0) {
            out->length = (unsigned)n;
            *progress = true;
            continue;
        }
        int64_t status = aether_call1(AETHER_SYS_TASK_STATUS, process->handle);
        if (status < 0) return fail("Cannot query pipeline process.");
        if (status == AETHER_TASK_STATUS_EXITED) {
            /* Recheck after observing exit in case the last write raced the
               first read. No further writes are possible after this point. */
            n = aether_call3(AETHER_SYS_TASK_CAPTURE_READ, process->handle,
                             (uintptr_t)out->data, CHUNK);
            if (n < 0) return fail("Cannot drain pipeline output.");
            if (n > 0) { out->length = (unsigned)n; *progress = true; continue; }
            int64_t result = aether_call1(AETHER_SYS_TASK_WAIT, process->handle);
            process->handle = 0;
            process->done = true;
            if (result != 0) return fail("A pipeline program exited with an error.");
            out->eof = true;
            *progress = true;
        }
    }
    if (job.packets[job.count].delivered) {
        for (unsigned i = 0; i < job.count; ++i) if (!job.processes[i].done) return 0;
        if (job.sink_file) {
            int64_t n = aether_call4(AETHER_SYS_AFS_PATH_WRITE, (uintptr_t)job.sink_path,
                size_of(job.sink_path), (uintptr_t)job.sink, job.sink_length);
            if (n != (int64_t)job.sink_length) return fail("Cannot write output file.");
        }
        job.active = false;
        return 1;
    }
    return 0;
}
