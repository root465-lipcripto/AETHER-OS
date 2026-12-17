#include "service_config.h"
#include "include/service_control.h"

#define LOG_MAX 4096u
#define STABLE_TICKS (10u * AETHER_CLOCK_HZ)
#define RETRY_LIMIT 5u

enum service_state { S_STOPPED, S_RUNNING, S_RETRY, S_FAILED };
struct service {
    struct aether_service_spec spec;
    uint64_t handle, started, next;
    int64_t last;
    unsigned failures;
    enum service_state state;
};
static struct aether_service_spec specs[AETHER_SERVICE_MAX];
static struct service services[AETHER_SERVICE_MAX];
static size_t service_count, log_length;
static char config[AETHER_SERVICE_CONFIG_MAX + 1u], log_data[LOG_MAX + 256u];
static const char config_name[] = "supervisor.cfg", log_name[] = "supervisor.log";

static size_t length(const char *s) { size_t n = 0; while (s[n]) ++n; return n; }
static void print(const char *s) {
    size_t n = length(s);
    while (n) {
        size_t chunk = n > 256u ? 256u : n;
        aether_write(s, chunk); s += chunk; n -= chunk;
    }
}
static uint64_t ticks(void) { return (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS); }
static size_t number(char *out, int64_t value) {
    char reversed[20]; size_t n = 0, at = 0;
    uint64_t v = value < 0 ? (uint64_t)(-(value + 1)) + 1u : (uint64_t)value;
    if (value < 0) out[at++] = '-';
    do { reversed[n++] = (char)('0' + v % 10u); v /= 10u; } while (v);
    while (n) out[at++] = reversed[--n];
    out[at] = 0; return at;
}
static void log_event(const char *name, const char *event, int64_t result) {
    char line[256], num[24]; size_t n = number(line, (int64_t)ticks());
    const char *parts[] = {" ", name, " ", event, " ", num, "\n"};
    (void)number(num, result);
    for (size_t p = 0; p < sizeof(parts) / sizeof(parts[0]); ++p)
        for (size_t i = 0; parts[p][i] && n + 1u < sizeof(line); ++i)
            line[n++] = parts[p][i];
    line[n] = 0;
    print("AETHER SERVICE "); print(line);
    while (log_length + n > LOG_MAX) {
        size_t drop = 0;
        while (drop < log_length && log_data[drop++] != '\n') {}
        for (size_t i = drop; i < log_length; ++i) log_data[i - drop] = log_data[i];
        log_length -= drop;
    }
    for (size_t i = 0; i < n; ++i) log_data[log_length++] = line[i];
    int64_t written = aether_syscall6(AETHER_SYS_AFS_WRITE, (uintptr_t)log_name,
        sizeof(log_name) - 1u, (uintptr_t)log_data, log_length, 0, 0);
    if (written != (int64_t)log_length) print("AETHER SERVICE LOG WRITE FAILED\n");
}
static void schedule(struct service *s, uint64_t now, bool failure) {
    bool retry = s->spec.policy == SERVICE_ALWAYS ||
                 (s->spec.policy == SERVICE_ON_FAILURE && failure);
    if (!retry) { s->state = failure ? S_FAILED : S_STOPPED; return; }
    if (++s->failures > RETRY_LIMIT) {
        s->state = S_FAILED; log_event(s->spec.name, "retry-limit", s->last); return;
    }
    s->next = now + ((uint64_t)AETHER_CLOCK_HZ << (s->failures - 1u));
    s->state = S_RETRY;
}
static void start(struct service *s, uint64_t now) {
    int64_t handle = aether_syscall6(AETHER_SYS_TASK_CREATE_WITH_ARGS,
        (uintptr_t)s->spec.image, s->spec.image_length, s->spec.rights, 0, 0,
        (uintptr_t)&s->spec.args);
    if (handle < 0) {
        s->last = handle; log_event(s->spec.name, "start-failed", handle);
        schedule(s, now, true); return;
    }
    s->handle = (uint64_t)handle; s->started = now; s->state = S_RUNNING;
    log_event(s->spec.name, "started", 0);
}
static void stop(struct service *s) {
    if (s->handle) {
        int64_t result = aether_call1(AETHER_SYS_TASK_TERMINATE, s->handle);
        if (result < 0) { log_event(s->spec.name, "stop-failed", result); return; }
        s->last = aether_call1(AETHER_SYS_TASK_WAIT, s->handle);
        s->handle = 0;
    }
    s->state = S_STOPPED; s->failures = 0;
    log_event(s->spec.name, "stopped", s->last);
}
static bool matches(const char *a, const char *b, size_t n) {
    for (size_t i = 0; i < n; ++i) if (a[i] != b[i]) return false;
    return true;
}
static void status(void) {
    const char *states[] = {"stopped", "running", "retry", "failed"};
    for (size_t i = 0; i < service_count; ++i) {
        char num[24]; print("AETHER SERVICE STATUS "); print(services[i].spec.name);
        print(" "); print(states[services[i].state]); print(" last=");
        (void)number(num, services[i].last); print(num); print("\n");
    }
    print("AETHER SERVICE STATUS END\n");
}
static bool control(uint64_t parent) {
    struct aether_service_control request; uint64_t sender = 0;
    int64_t n = aether_call3(AETHER_SYS_IPC_RECEIVE_FROM, (uintptr_t)&request,
                             sizeof(request), (uintptr_t)&sender);
    if (n != (int64_t)sizeof(request) || sender != parent ||
        request.magic != AETHER_SERVICE_CONTROL_MAGIC) return true;
    if (request.operation == AETHER_SERVICE_STATUS) { status(); return true; }
    if (request.operation == AETHER_SERVICE_SHUTDOWN) return false;
    size_t len = 0;
    while (len < sizeof(request.name) && request.name[len]) ++len;
    for (size_t i = 0; i < service_count; ++i) {
        struct service *s = &services[i];
        if (len != s->spec.name_length || !matches(request.name, s->spec.name, len)) continue;
        if (request.operation == AETHER_SERVICE_STOP || request.operation == AETHER_SERVICE_RESTART)
            stop(s);
        if ((request.operation == AETHER_SERVICE_START || request.operation == AETHER_SERVICE_RESTART) &&
            !s->handle) { s->failures = 0; start(s, ticks()); }
        return true;
    }
    print("AETHER SERVICE UNKNOWN\n"); return true;
}
int aether_main(int argc, char **argv, uint64_t parent) {
    (void)argc; (void)argv;
    if (!parent) return 1;
    int64_t n = aether_syscall6(AETHER_SYS_AFS_READ, (uintptr_t)config_name,
        sizeof(config_name) - 1u, 0, (uintptr_t)config, sizeof(config), 0);
    if (n < 0 || n > AETHER_SERVICE_CONFIG_MAX ||
        !aether_service_config_parse(config, (size_t)n, specs, AETHER_SERVICE_MAX, &service_count)) {
        print("AETHER SERVICE CONFIG INVALID\n"); return 2;
    }
    n = aether_syscall6(AETHER_SYS_AFS_READ, (uintptr_t)log_name,
        sizeof(log_name) - 1u, 0, (uintptr_t)log_data, LOG_MAX + 1u, 0);
    if (n > 0 && n <= LOG_MAX) log_length = (size_t)n;
    else if (n != -AETHER_ENOENT && (n < 0 || n > LOG_MAX)) {
        print("AETHER SERVICE LOG READ FAILED\n"); return 3;
    }
    for (size_t i = 0; i < service_count; ++i) {
        services[i].spec = specs[i];
        start(&services[i], ticks());
    }
    print("AETHER SERVICE SUPERVISOR READY\n");
    while (control(parent)) {
        uint64_t now = ticks();
        for (size_t i = 0; i < service_count; ++i) {
            struct service *s = &services[i];
            if (s->state == S_RUNNING) {
                int64_t state = aether_call1(12u, s->handle);
                if (state == 4) {
                    s->last = aether_call1(AETHER_SYS_TASK_WAIT, s->handle); s->handle = 0;
                    if (now - s->started >= STABLE_TICKS) s->failures = 0;
                    log_event(s->spec.name, "exited", s->last);
                    schedule(s, now, s->last != 0);
                } else if (state < 0) {
                    s->handle = 0; s->last = state; s->state = S_FAILED;
                    log_event(s->spec.name, "status-failed", state);
                }
            }
            if (s->state == S_RETRY && (int64_t)(now - s->next) >= 0)
                start(s, now);
        }
        (void)aether_call1(AETHER_SYS_WAIT_EVENT, AETHER_CLOCK_HZ);
    }
    for (size_t i = 0; i < service_count; ++i) stop(&services[i]);
    print("AETHER SERVICE SUPERVISOR STOPPED\n");
    return 0;
}
