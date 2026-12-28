#include "service_config.h"
#include "include/service_control.h"
#include "include/service_registry.h"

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
static uint8_t allowed[AETHER_SERVICE_MAX][AETHER_SERVICE_MAX];
static bool connected[AETHER_SERVICE_MAX][AETHER_SERVICE_MAX];
struct pending_reply {
    bool active;
    uint64_t deadline;
    struct aether_registry_reply message;
};
static struct pending_reply replies[AETHER_SERVICE_MAX];
static size_t service_count, log_length;
static int64_t iid_secret_error_code;
static char config[AETHER_SERVICE_CONFIG_MAX + 1u], log_data[LOG_MAX + 256u];
static const char config_name[] = "supervisor.cfg", log_name[] = "supervisor.log";
static const char acl_name[] = "supervisor.acl";
static const char iid_secret_name[] = "ipv6-iid.key";
#define IID_SECRET_SIZE 32u

static size_t length(const char *s) { size_t n = 0; while (s[n]) ++n; return n; }
static bool equal(const char *left, const char *right) {
    size_t i = 0;
    while (left[i] && left[i] == right[i]) ++i;
    return left[i] == right[i];
}
static bool all_zero(const uint8_t *bytes, size_t count) {
    uint8_t aggregate = 0;
    for (size_t i = 0; i < count; ++i) aggregate |= bytes[i];
    return aggregate == 0;
}
static void clear_secret(uint8_t *bytes, size_t count) {
    volatile uint8_t *target = bytes;
    while (count--) *target++ = 0;
}
static const char *provision_iid_secret(bool required, bool *ready) {
    uint8_t secret[IID_SECRET_SIZE], verify[IID_SECRET_SIZE];
    *ready = false;
    int64_t got = aether_syscall6(AETHER_SYS_AFS_READ, (uintptr_t)iid_secret_name,
        sizeof(iid_secret_name) - 1u, 0, (uintptr_t)secret, sizeof(secret), 0);
    if (got != (int64_t)sizeof(secret)) {
        if (got == -AETHER_ENOENT && !required) {
            clear_secret(secret, sizeof(secret));
            return 0;
        }
        iid_secret_error_code = got;
        clear_secret(secret, sizeof(secret));
        return "READ FAILED";
    }
    if (!all_zero(secret, sizeof(secret))) {
        *ready = true;
        clear_secret(secret, sizeof(secret));
        return 0;
    }
    if (aether_call2(AETHER_SYS_RANDOM, (uintptr_t)secret, sizeof(secret)) !=
            (int64_t)sizeof(secret) || all_zero(secret, sizeof(secret))) {
        iid_secret_error_code = -AETHER_ENODEV;
        clear_secret(secret, sizeof(secret));
        return required ? "RANDOM SOURCE FAILED" : 0;
    }
    int64_t written = aether_syscall6(AETHER_SYS_AFS_WRITE,
        (uintptr_t)iid_secret_name, sizeof(iid_secret_name) - 1u,
        (uintptr_t)secret, sizeof(secret), 0, 0);
    if (written != (int64_t)sizeof(secret)) {
        iid_secret_error_code = written;
        clear_secret(secret, sizeof(secret));
        return "WRITE FAILED";
    }
    got = aether_syscall6(AETHER_SYS_AFS_READ, (uintptr_t)iid_secret_name,
        sizeof(iid_secret_name) - 1u, 0, (uintptr_t)verify, sizeof(verify), 0);
    bool valid = got == (int64_t)sizeof(verify);
    iid_secret_error_code = valid ? 0 : got;
    uint8_t difference = 0;
    if (valid) for (size_t i = 0; i < sizeof(secret); ++i)
        difference |= secret[i] ^ verify[i];
    *ready = valid && difference == 0;
    clear_secret(secret, sizeof(secret));
    clear_secret(verify, sizeof(verify));
    return *ready ? 0 : "READBACK FAILED";
}
static bool needs_iid_secret(void) {
    for (size_t i = 0; i < service_count; ++i)
        for (uint32_t j = 0; j < services[i].spec.file_cap_count; ++j) {
            const struct aether_task_file_cap *cap = &services[i].spec.file_caps[j];
            if (cap->name_length == sizeof(iid_secret_name) - 1u &&
                equal(cap->name, iid_secret_name) &&
                (cap->rights & AETHER_TASK_RIGHT_AFS_READ)) return true;
        }
    return false;
}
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
static void log_connection(size_t from, size_t to, const char *action) {
    char event[80]; size_t n = 0;
    while (*action && n + 1u < sizeof(event)) event[n++] = *action++;
    if (n + 1u < sizeof(event)) event[n++] = '-';
    const char *name = services[to].spec.name;
    while (*name && n + 1u < sizeof(event)) event[n++] = *name++;
    event[n] = 0;
    log_event(services[from].spec.name, event, 0);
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
    uint64_t create = s->spec.file_cap_count
        ? AETHER_SYS_TASK_CREATE_WITH_CAPS_AND_ARGS : AETHER_SYS_TASK_CREATE_WITH_ARGS;
    int64_t handle = aether_syscall6(create, (uintptr_t)s->spec.image,
        s->spec.image_length, s->spec.rights,
        (uintptr_t)s->spec.file_caps, s->spec.file_cap_count,
        (uintptr_t)&s->spec.args);
    if (handle < 0) {
        s->last = handle; log_event(s->spec.name, "start-failed", handle);
        schedule(s, now, true); return;
    }
    s->handle = (uint64_t)handle; s->started = now; s->state = S_RUNNING;
    log_event(s->spec.name, "started", 0);
}
static void disconnect_pair(size_t a, size_t b) {
    if (!connected[a][b]) return;
    (void)aether_call2(AETHER_SYS_IPC_REVOKE, services[a].handle, services[b].handle);
    (void)aether_call2(AETHER_SYS_IPC_REVOKE, services[b].handle, services[a].handle);
    connected[a][b] = connected[b][a] = false;
    if (replies[a].active && replies[a].message.peer == services[b].handle) {
        replies[a].message.status = -AETHER_EAGAIN; replies[a].message.peer = 0;
    }
    if (replies[b].active && replies[b].message.peer == services[a].handle) {
        replies[b].message.status = -AETHER_EAGAIN; replies[b].message.peer = 0;
    }
    log_connection(a, b, "disconnected");
}
static void disconnect_service(size_t index) {
    uint64_t old = services[index].handle;
    if (!old) { replies[index].active = false; return; }
    for (size_t i = 0; i < service_count; ++i) {
        if (i != index) disconnect_pair(index, i);
        if (replies[i].active && replies[i].message.peer == old) {
            replies[i].message.status = -AETHER_EAGAIN;
            replies[i].message.peer = 0;
        }
    }
    replies[index].active = false;
}
static void stop(struct service *s) {
    if (s->handle) {
        int64_t result = aether_call1(AETHER_SYS_TASK_TERMINATE, s->handle);
        if (result < 0) { log_event(s->spec.name, "stop-failed", result); return; }
        disconnect_service((size_t)(s - services));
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
static void registry_request(const struct aether_registry_request *request, uint64_t sender) {
    size_t from = service_count, to = service_count, len = 0;
    for (size_t i = 0; i < service_count; ++i)
        if (services[i].handle == sender && services[i].state == S_RUNNING &&
            aether_call1(AETHER_SYS_TASK_STATUS, sender) != AETHER_TASK_STATUS_EXITED) from = i;
    if (from == service_count || replies[from].active) return;
    while (len < sizeof(request->name) && request->name[len]) ++len;
    for (size_t i = 0; i < service_count; ++i)
        if (len == services[i].spec.name_length && matches(request->name, services[i].spec.name, len))
            to = i;
    struct pending_reply *reply = &replies[from];
    reply->message.magic = AETHER_REGISTRY_MAGIC;
    reply->message.operation = request->operation | AETHER_REGISTRY_REPLY;
    reply->message.status = -AETHER_EACCES; reply->message.peer = 0;
    if (request->operation < AETHER_REGISTRY_LOOKUP || request->operation > AETHER_REGISTRY_DISCONNECT)
        reply->message.status = -AETHER_EINVAL;
    else if (to < service_count && to != from && allowed[from][to]) {
        struct service *target = &services[to];
        if (target->state != S_RUNNING || !target->handle ||
            aether_call1(AETHER_SYS_TASK_STATUS, target->handle) == AETHER_TASK_STATUS_EXITED)
            reply->message.status = -AETHER_EAGAIN;
        else if (request->operation == AETHER_REGISTRY_CONNECT) {
            int64_t first = aether_call2(AETHER_SYS_IPC_GRANT, sender, target->handle);
            int64_t second = first ? first : aether_call2(AETHER_SYS_IPC_GRANT, target->handle, sender);
            if (second) {
                if (!connected[from][to])
                    (void)aether_call2(AETHER_SYS_IPC_REVOKE, sender, target->handle);
                reply->message.status = second;
            } else {
                if (!connected[from][to]) log_connection(from, to, "connected");
                connected[from][to] = connected[to][from] = true;
                reply->message.status = 0; reply->message.peer = target->handle;
            }
        } else {
            if (request->operation == AETHER_REGISTRY_DISCONNECT) disconnect_pair(from, to);
            reply->message.status = 0;
            if (request->operation == AETHER_REGISTRY_LOOKUP) reply->message.peer = target->handle;
        }
    }
    reply->deadline = ticks() + AETHER_CLOCK_HZ;
    reply->active = true;
}
static bool flush_replies(void) {
    bool pending = false;
    uint64_t now = ticks();
    for (size_t i = 0; i < service_count; ++i) {
        struct pending_reply *reply = &replies[i];
        if (!reply->active) continue;
        if (!services[i].handle || (int64_t)(now - reply->deadline) >= 0) {
            reply->active = false; continue;
        }
        int64_t result = aether_call3(AETHER_SYS_IPC_SEND, services[i].handle,
            (uintptr_t)&reply->message, sizeof(reply->message));
        if (result != -AETHER_EAGAIN) reply->active = false;
        else pending = true;
    }
    return pending;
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
    union { struct aether_service_control control; struct aether_registry_request registry; } message;
    uint64_t sender = 0;
    int64_t n = aether_call3(AETHER_SYS_IPC_RECEIVE_FROM, (uintptr_t)&message,
                             sizeof(message), (uintptr_t)&sender);
    if (n != (int64_t)sizeof(message)) return true;
    if (message.registry.magic == AETHER_REGISTRY_MAGIC) {
        registry_request(&message.registry, sender); return true;
    }
    struct aether_service_control request = message.control;
    if (sender != parent || request.magic != AETHER_SERVICE_CONTROL_MAGIC) return true;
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
    for (size_t i = 0; i < service_count; ++i) services[i].spec = specs[i];
    bool secret_ready = false;
    const char *secret_error = provision_iid_secret(needs_iid_secret(), &secret_ready);
    if (secret_error) {
        char error_number[24];
        (void)number(error_number, iid_secret_error_code);
        print("AETHER IID SECRET "); print(secret_error); print(" ");
        print(error_number); print("\n"); return 5;
    }
    if (secret_ready) print("AETHER IID SECRET READY\n");
    n = aether_syscall6(AETHER_SYS_AFS_READ, (uintptr_t)acl_name, sizeof(acl_name) - 1u,
                        0, (uintptr_t)config, sizeof(config), 0);
    if (n == -AETHER_ENOENT) n = 0;
    if (n < 0 || n > AETHER_SERVICE_CONFIG_MAX ||
        !aether_service_acl_parse(config, (size_t)n, specs, service_count, allowed)) {
        print("AETHER SERVICE ACL INVALID\n"); return 4;
    }
    n = aether_syscall6(AETHER_SYS_AFS_READ, (uintptr_t)log_name,
        sizeof(log_name) - 1u, 0, (uintptr_t)log_data, LOG_MAX + 1u, 0);
    if (n > 0 && n <= LOG_MAX) log_length = (size_t)n;
    else if (n != -AETHER_ENOENT && (n < 0 || n > LOG_MAX)) {
        print("AETHER SERVICE LOG READ FAILED\n"); return 3;
    }
    for (size_t i = 0; i < service_count; ++i) {
        start(&services[i], ticks());
    }
    print("AETHER SERVICE SUPERVISOR READY\n");
    while (control(parent)) {
        uint64_t now = ticks();
        for (size_t i = 0; i < service_count; ++i) {
            struct service *s = &services[i];
            if (s->state == S_RUNNING) {
                int64_t state = aether_call1(AETHER_SYS_TASK_STATUS, s->handle);
                if (state == AETHER_TASK_STATUS_EXITED) {
                    disconnect_service(i);
                    s->last = aether_call1(AETHER_SYS_TASK_WAIT, s->handle); s->handle = 0;
                    if (now - s->started >= STABLE_TICKS) s->failures = 0;
                    log_event(s->spec.name, "exited", s->last);
                    schedule(s, now, s->last != 0);
                } else if (state < 0) {
                    disconnect_service(i);
                    s->handle = 0; s->last = state; s->state = S_FAILED;
                    log_event(s->spec.name, "status-failed", state);
                }
            }
            if (s->state == S_RETRY && (int64_t)(now - s->next) >= 0)
                start(s, now);
        }
        bool pending = flush_replies();
        (void)aether_call1(AETHER_SYS_WAIT_EVENT, pending ? 1u : AETHER_CLOCK_HZ);
    }
    for (size_t i = 0; i < service_count; ++i) stop(&services[i]);
    print("AETHER SERVICE SUPERVISOR STOPPED\n");
    return 0;
}
