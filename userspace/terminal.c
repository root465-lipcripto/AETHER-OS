#include "include/window_client.h"
#include "include/input_keys.h"
#include "terminal_core.h"
#include "terminal_env.h"
#include "terminal_job.h"
#include "terminal_script.h"

#define BG 0xff101923u
#define BAR 0xff1b2b3au
#define INK 0xffd8e3efu
#define ACCENT 0xff80d6f4u
#define MUTED 0xff91a9bdu
#define LINE_COUNT 128u
#define ROW_MAX 24u
#define COL_MAX 78u
#define LINE_MAX 255u
#define PROMPT_MAX (AETHER_AFS_PATH_MAX + TERMINAL_INPUT_MAX + 5u)
#define ROW_HEIGHT 15u
#define CARET_BLINK_TICKS 50u

struct line { char text[LINE_MAX + 1u]; size_t length; };
struct screen_row { char text[COL_MAX + 1u]; int cursor; bool prompt; };
static struct line lines[LINE_COUNT];
static unsigned first, count = 1;
static struct screen_row screen[ROW_MAX], previous[ROW_MAX];
static struct aether_window_client client;
static struct aether_window_reply reply;
static uint32_t window, width = 360, height = 230;
static char cwd[AETHER_AFS_PATH_MAX + 1u] = "/";
static char input[TERMINAL_INPUT_MAX + 1u], history[32][TERMINAL_INPUT_MAX + 1u];
static char draft[TERMINAL_INPUT_MAX + 1u], prompt[PROMPT_MAX];
static unsigned input_length, cursor, history_count, history_at, scroll;
static uint64_t child;
static char pending_input[TERMINAL_INPUT_MAX + 1u];
static unsigned pending_length;
static bool pending_eof;
static char io[4096];
static struct terminal_env environment;
static struct terminal_caret_blink caret_blink;
static unsigned script_depth;
static bool full_redraw = true;
static bool running(void) { return child != 0 || terminal_job_active(); }

static size_t length(const char *s) {
    size_t n = 0;
    while (s[n]) ++n;
    return n;
}
static bool equal(const char *a, const char *b) {
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}
static void copy(char *to, const char *from) {
    while ((*to++ = *from++)) {}
}
static struct line *tail(void) { return &lines[(first + count - 1u) % LINE_COUNT]; }
static void newline(void) {
    if (count == LINE_COUNT) first = (first + 1u) % LINE_COUNT;
    else ++count;
    struct line *line = tail();
    line->length = 0; line->text[0] = 0;
}
static void put(char c) {
    if (c == '\r') return;
    if (c == '\n') { newline(); return; }
    if (c == '\t') { for (unsigned i = 0; i < 4; ++i) put(' '); return; }
    if ((unsigned char)c < 32 || (unsigned char)c > 126) c = '?';
    struct line *line = tail();
    if (line->length == LINE_MAX) { newline(); line = tail(); }
    line->text[line->length++] = c;
    line->text[line->length] = 0;
}
static void output(const char *s) { while (*s) put(*s++); }
static void output_u64(uint64_t value) {
    char digits[20]; unsigned count = 0;
    do { digits[count++] = (char)('0' + value % 10u); value /= 10u; } while (value);
    while (count) put(digits[--count]);
}
static void clear_screen(void) {
    first = 0; count = 1; scroll = 0;
    lines[0].length = 0; lines[0].text[0] = 0;
    full_redraw = true;
}
static void make_prompt(void) {
    size_t n = 0;
    if (running()) {
        struct line *line = tail();
        for (size_t i = 0; i < line->length; ++i) prompt[n++] = line->text[i];
    } else {
        for (size_t i = 0; cwd[i]; ++i) prompt[n++] = cwd[i];
        prompt[n++] = ' '; prompt[n++] = '$'; prompt[n++] = ' ';
    }
    for (unsigned i = 0; i < input_length; ++i) prompt[n++] = input[i];
    prompt[n] = 0;
}
static unsigned row_count(size_t n, unsigned columns, bool caret) {
    return caret ? (unsigned)(n / columns + 1u) :
        (n ? (unsigned)((n + columns - 1u) / columns) : 1u);
}
static bool fill(unsigned x, unsigned y, unsigned w, unsigned h, uint32_t color) {
    return aether_window_client_buffer_fill(&client, window, x, y, w, h, color, &reply);
}
static bool label(unsigned x, unsigned y, const char *s, unsigned n, uint32_t color) {
    while (n) {
        unsigned chunk = n > AETHER_WINDOW_TEXT_CAPACITY ? AETHER_WINDOW_TEXT_CAPACITY : n;
        if (!aether_window_client_text(&client, window, x, y, s, chunk, 2, color, &reply))
            return false;
        x += chunk * 8u; s += chunk; n -= chunk;
    }
    return true;
}
static bool draw(void) {
    unsigned columns = (width - 20u) / 8u;
    unsigned rows = (height - 32u) / ROW_HEIGHT;
    if (columns > COL_MAX) columns = COL_MAX;
    if (rows > ROW_MAX) rows = ROW_MAX;
    if (!columns || !rows) return false;
    make_prompt();
    /* The last output line and the child's editable input share a row. */
    unsigned output_count = running() ? count - 1u : count;
    unsigned total = 0;
    for (unsigned i = 0; i < output_count; ++i)
        total += row_count(lines[(first+i)%LINE_COUNT].length, columns, false);
    unsigned prompt_rows = row_count(length(prompt), columns, true);
    total += prompt_rows;
    unsigned max_scroll = total > rows ? total - rows : 0;
    if (scroll > max_scroll) scroll = max_scroll;
    unsigned start = total > rows + scroll ? total - rows - scroll : 0;
    unsigned visible = total - start - scroll;
    for (unsigned i = 0; i < rows; ++i) {
        screen[i].text[0] = 0; screen[i].cursor = -1; screen[i].prompt = false;
    }
    unsigned visual = 0;
    for (unsigned i = 0; i <= output_count; ++i) {
        bool is_prompt = i == output_count;
        const char *s = is_prompt ? prompt : lines[(first+i)%LINE_COUNT].text;
        size_t n = is_prompt ? length(prompt) : lines[(first+i)%LINE_COUNT].length;
        unsigned nr = row_count(n, columns, is_prompt);
        for (unsigned j = 0; j < nr; ++j, ++visual) {
            if (visual < start || visual >= start + visible) continue;
            struct screen_row *row = &screen[visual - start];
            size_t offset = (size_t)j * columns;
            unsigned take = offset < n ? (unsigned)(n - offset) : 0;
            if (take > columns) take = columns;
            for (unsigned k = 0; k < take; ++k) row->text[k] = s[offset+k];
            row->text[take] = 0; row->prompt = is_prompt;
            size_t caret = (running() ? tail()->length : length(cwd) + 3u) + cursor;
            if (is_prompt && caret_blink.visible && caret / columns == j)
                row->cursor = (int)(caret % columns);
        }
    }
    if (full_redraw) {
        if (!fill(0, 0, width, height, BG) || !fill(0, 0, width, 24, BAR) ||
            !fill(0, 0, 3, 24, ACCENT) || !label(10, 7, "AETHER TERMINAL", 15, INK))
            return false;
    }
    bool changed = full_redraw;
    for (unsigned i = 0; i < rows; ++i) {
        if (!full_redraw && equal(screen[i].text, previous[i].text) &&
            screen[i].cursor == previous[i].cursor && screen[i].prompt == previous[i].prompt)
            continue;
        unsigned y = 29u + i * ROW_HEIGHT;
        if (!fill(8, y, width - 16u, 14, BG)) return false;
        unsigned n = (unsigned)length(screen[i].text);
        if (n && !label(10, y + 1u, screen[i].text, n, screen[i].prompt ? ACCENT : INK))
            return false;
        if (screen[i].cursor >= 0 &&
            !fill(10u + (unsigned)screen[i].cursor * 8u, y + 11u, 6, 2, ACCENT))
            return false;
        previous[i] = screen[i];
        changed = true;
    }
    full_redraw = false;
    return !changed || aether_window_client_present(&client, window, &reply);
}
static void error_code(int64_t result) {
    if (result == -AETHER_ENOENT) output("Not found.\n");
    else if (result == -AETHER_EACCES || result == -AETHER_EPERM) output("Permission denied.\n");
    else if (result == -AETHER_EEXIST) output("Already exists.\n");
    else output("Operation failed.\n");
}
static bool path_for(const char *s, char *path) {
    if (terminal_path(cwd, s, path)) return true;
    output("Invalid path.\n"); return false;
}
static void execute(void);
static int run_script_line(char *line, struct terminal_script_state *script) {
    unsigned start = 0;
    while (line[start] == ' ' || line[start] == '\t') ++start;
    if (!line[start] || line[start] == '#') return 0;
    char probe[TERMINAL_INPUT_MAX + 1u];
    copy(probe, line + start);
    enum terminal_script_line_result decision =
        terminal_script_step(script, &environment, probe);
    if (decision == TERMINAL_SCRIPT_ERROR) {
        output("Script control syntax error.\n");
        return -1;
    }
    if (decision != TERMINAL_SCRIPT_COMMAND) return 0;
    copy(input, line + start);
    execute();
    if (child && child != UINT64_MAX) {
        output("Scripts cannot leave an asynchronous command running.\n");
        (void)aether_call1(AETHER_SYS_TASK_TERMINATE, child);
        (void)aether_call1(AETHER_SYS_TASK_WAIT, child);
        child = 0;
        return -1;
    }
    if (terminal_job_active()) {
        output("Scripts cannot leave an asynchronous command running.\n");
        terminal_job_cancel();
        return -1;
    }
    return child == UINT64_MAX ? 1 : 0;
}

static bool source_script(const char *name) {
    if (script_depth == 4u) { output("Script nesting limit reached.\n"); return false; }
    char path[AETHER_AFS_PATH_MAX + 1u];
    if (!path_for(name, path)) return false;
    char saved[TERMINAL_INPUT_MAX + 1u]; copy(saved, input);
    char chunk[256], line[TERMINAL_INPUT_MAX + 1u];
    unsigned used = 0; uint64_t offset = 0; bool ok = true, ended = false;
    struct terminal_script_state script = {.active = true};
    ++script_depth;
    while (!ended) {
        int64_t n = aether_syscall6(AETHER_SYS_AFS_PATH_READ, (uintptr_t)path, length(path),
                                    offset, (uintptr_t)chunk, sizeof(chunk), 0);
        if (n < 0) { error_code(n); ok = false; break; }
        if (!n) ended = true;
        for (int64_t i = 0; i < n; ++i) {
            ++offset;
            char c = chunk[i];
            if (c == '\n' || c == '\r') {
                if (!used) continue;
                line[used] = 0;
                int action = run_script_line(line, &script);
                if (action < 0) { ok = false; ended = true; break; }
                if (action > 0) { ended = true; break; }
                used = 0;
            } else {
                if (used == TERMINAL_INPUT_MAX) {
                    output("Script line exceeds terminal limit.\n"); ok = false; ended = true; break;
                }
                line[used++] = c;
            }
        }
        if (n < (int64_t)sizeof(chunk)) ended = true;
    }
    if (used && ok && child != UINT64_MAX) {
        line[used] = 0;
        if (run_script_line(line, &script) < 0) ok = false;
    }
    if (ok && child != UINT64_MAX && !terminal_script_complete(&script)) {
        output("Script is missing fi.\n");
        ok = false;
    }
    --script_depth;
    if (child != UINT64_MAX) copy(input, saved);
    if (ok) {
        output("Script complete.\n");
        aether_write("AETHER TERMINAL SCRIPT COMPLETE\n", sizeof("AETHER TERMINAL SCRIPT COMPLETE\n") - 1u);
    }
    return ok;
}
static int64_t list_path(const char *path) {
    return aether_call4(AETHER_SYS_AFS_PATH_LIST, (uintptr_t)path, length(path),
                        (uintptr_t)io, sizeof(io));
}
static void execute(void) {
    bool operators = false;
    for (unsigned i = 0; input[i]; ++i)
        if (input[i] == '|' || input[i] == '<' || input[i] == '>') operators = true;
    if (operators) {
        struct terminal_plan plan;
        if (!terminal_pipeline_parse(input, &plan)) { output("Invalid pipeline syntax.\n"); return; }
        if (plan.has_operators) {
            struct terminal_plan expanded;
            if (!terminal_pipeline_expand(&plan, &environment, &expanded)) {
                output("Invalid or oversized variable expansion.\n"); return;
            }
            const char *error = terminal_job_start(&expanded, cwd);
            if (error) { output(error); put('\n'); }
            return;
        }
    }
    char line[TERMINAL_INPUT_MAX + 1u], *words[TERMINAL_WORDS_MAX];
    copy(line, input);
    int argc = terminal_words(line, words);
    if (argc < 0) { output("Invalid quoting or too many arguments.\n"); return; }
    if (!argc) return;
    char expanded_line[TERMINAL_INPUT_MAX + 1u];
    char *expanded_words[TERMINAL_WORDS_MAX];
    size_t expanded_used = 0;
    for (int i = 0; i < argc; ++i) {
        char expanded[TERMINAL_EXPANDED_MAX + 1u];
        if (!terminal_env_expand(&environment, words[i], expanded)) {
            output("Invalid or oversized variable expansion.\n"); return;
        }
        size_t n = length(expanded);
        if (n + 1u > sizeof(expanded_line) - expanded_used) { output("Expanded command too long.\n"); return; }
        expanded_words[i] = expanded_line + expanded_used;
        for (size_t j = 0; j < n; ++j) expanded_line[expanded_used++] = expanded[j];
        expanded_line[expanded_used++] = 0;
    }
    for (int i = 0; i < argc; ++i) words[i] = expanded_words[i];
    const char *cmd = words[0];
    if (equal(cmd, "help")) {
        output("help  version  ps  free  pwd  df  cd [PATH]  ls [PATH]\n"
               "cat PATH  mkdir PATH  rm PATH  mv OLD NEW\n"
               "echo [TEXT]  set NAME VALUE  unset NAME  env  source PATH\n"
               "clear  run NAME [ARGS]  reboot  poweroff  exit\n"
               "Pipes | and redirection < > >> for run, echo, cat.\n"
               "Up/Down history, PgUp/PgDn scroll, Ctrl+C stop.\n");
        return;
    }
    if (equal(cmd, "version")) { output("AETHER OS x86_64\n"); return; }
    if (equal(cmd, "ps")) {
        if (argc != 1) { output("Usage: ps\n"); return; }
        struct aether_task_system_info entries[AETHER_TASK_SYSTEM_MAX];
        int64_t result = aether_task_system_list(entries, AETHER_TASK_SYSTEM_MAX);
        if (result < 0) { error_code(result); return; }
        if ((uint64_t)result > AETHER_TASK_SYSTEM_MAX) {
            output("Process list invalid.\n"); return;
        }
        output("PID      STATE    COMMAND\n");
        for (int64_t i = 0; i < result; ++i) {
            const struct aether_task_system_info *entry = &entries[i];
            if (entry->name_length > sizeof(entry->name)) {
                output("Process name invalid.\n"); return;
            }
            output_u64(entry->handle);
            output("  ");
            if (entry->state == AETHER_TASK_STATUS_READY) output("READY   ");
            else if (entry->state == AETHER_TASK_STATUS_RUNNING) output("RUNNING ");
            else if (entry->state == AETHER_TASK_STATUS_BLOCKED) output("BLOCKED ");
            else if (entry->state == AETHER_TASK_STATUS_EXITED) output("EXITED  ");
            else { output("UNKNOWN "); }
            for (uint32_t j = 0; j < entry->name_length; ++j) put(entry->name[j]);
            put('\n');
        }
        bool saw_init = false, saw_terminal = false;
        for (int64_t i = 0; i < result; ++i) {
            const struct aether_task_system_info *entry = &entries[i];
            if (entry->name_length == 8u && equal(entry->name, "init.aex")) saw_init = true;
            if (entry->name_length == 8u && equal(entry->name, "terminal")) saw_terminal = true;
        }
        if (saw_init && saw_terminal)
            aether_write("AETHER TERMINAL PROCESS LIST READY\n",
                         sizeof("AETHER TERMINAL PROCESS LIST READY\n") - 1u);
        else output("Process table incomplete.\n");
        return;
    }
    if (equal(cmd, "reboot")) {
        if (argc != 1) { output("Usage: reboot\n"); return; }
        int64_t result = aether_call0(AETHER_SYS_REBOOT);
        if (result < 0) error_code(result);
        return;
    }
    if (equal(cmd, "poweroff")) {
        if (argc != 1) { output("Usage: poweroff\n"); return; }
        int64_t result = aether_call0(AETHER_SYS_POWEROFF);
        if (result < 0) error_code(result);
        return;
    }
    if (equal(cmd, "pwd")) { output(cwd); put('\n'); return; }
    if (equal(cmd, "df")) {
        if (argc != 1) { output("Usage: df\n"); return; }
        struct aether_afs_space_info space;
        int64_t result = aether_call1(AETHER_SYS_AFS_SPACE, (uintptr_t)&space);
        if (result < 0) { error_code(result); return; }
        if (result != 0 || space.free_blocks > space.total_blocks || !space.block_size) {
            output("Filesystem information invalid.\n"); return;
        }
        output("Filesystem 4K-blocks Used Available\nAFS ");
        output_u64(space.total_blocks); put(' ');
        output_u64(space.total_blocks - space.free_blocks); put(' ');
        output_u64(space.free_blocks); output(" blocks\n");
        return;
    }
    if (equal(cmd, "free")) {
        if (argc != 1) { output("Usage: free\n"); return; }
        if (aether_memory_query((struct aether_memory_info *)(uintptr_t)1u) !=
            -AETHER_EFAULT) {
            output("Memory query validation failed.\n"); return;
        }
        struct aether_memory_info memory;
        int64_t result = aether_memory_query(&memory);
        if (result < 0) { error_code(result); return; }
        if (result != 0 || memory.free_pages > memory.managed_pages ||
            memory.free_pages_above_1g > memory.free_pages) {
            output("Memory information invalid.\n"); return;
        }
        output("Physical memory (managed by AETHER)\nManaged  Used  Free  Free>1GiB (KiB)\n");
        output_u64((uint64_t)memory.managed_pages * 4u); put(' ');
        output_u64((uint64_t)(memory.managed_pages - memory.free_pages) * 4u); put(' ');
        output_u64((uint64_t)memory.free_pages * 4u); put(' ');
        output_u64((uint64_t)memory.free_pages_above_1g * 4u); put('\n');
        aether_write("AETHER TERMINAL MEMORY INFO READY\n",
                     sizeof("AETHER TERMINAL MEMORY INFO READY\n") - 1u);
        return;
    }
    if (equal(cmd, "clear")) { clear_screen(); return; }
    if (equal(cmd, "echo")) {
        for (int i = 1; i < argc; ++i) { if (i > 1) put(' '); output(words[i]); }
        put('\n'); return;
    }
    if (equal(cmd, "set")) {
        if (argc < 3) { output("Usage: set NAME VALUE\n"); return; }
        char value[TERMINAL_ENV_VALUE_MAX + 1u]; size_t n = 0;
        for (int i = 2; i < argc; ++i) {
            if (i > 2) { if (n == TERMINAL_ENV_VALUE_MAX) { output("Value too long.\n"); return; } value[n++] = ' '; }
            size_t part = length(words[i]);
            if (part > TERMINAL_ENV_VALUE_MAX - n) { output("Value too long.\n"); return; }
            for (size_t j = 0; j < part; ++j) value[n++] = words[i][j];
        }
        value[n] = 0;
        if (!terminal_env_set(&environment, words[1], value)) output("Invalid name, value or full environment.\n");
        return;
    }
    if (equal(cmd, "unset")) {
        if (argc != 2) { output("Usage: unset NAME\n"); return; }
        (void)terminal_env_unset(&environment, words[1]); return;
    }
    if (equal(cmd, "env")) {
        if (argc != 1) { output("Usage: env\n"); return; }
        for (unsigned i = 0; i < TERMINAL_ENV_COUNT; ++i) if (environment.entries[i].used) {
            output(environment.entries[i].name); put('='); output(environment.entries[i].value); put('\n');
        }
        return;
    }
    if (equal(cmd, "source")) {
        if (argc != 2) { output("Usage: source PATH\n"); return; }
        (void)source_script(words[1]); return;
    }
    if (equal(cmd, "cd") || equal(cmd, "ls")) {
        char path[AETHER_AFS_PATH_MAX + 1u];
        const char *arg = argc > 1 ? words[1] : (equal(cmd, "cd") ? "/" : cwd);
        if (argc > 2 || !path_for(arg, path)) { if (argc > 2) output("Too many arguments.\n"); return; }
        int64_t n = list_path(path);
        if (n < 0) { error_code(n); return; }
        if (equal(cmd, "cd")) copy(cwd, path);
        else for (int64_t i = 0; i < n; ++i) put(io[i]);
        return;
    }
    if (equal(cmd, "cat") || equal(cmd, "mkdir") || equal(cmd, "rm") || equal(cmd, "mv")) {
        bool move = equal(cmd, "mv");
        if (argc != (move ? 3 : 2)) { output("Wrong number of arguments.\n"); return; }
        char path[AETHER_AFS_PATH_MAX + 1u], destination[AETHER_AFS_PATH_MAX + 1u];
        if (!path_for(words[1], path) || (move && !path_for(words[2], destination))) return;
        int64_t result;
        if (equal(cmd, "cat")) {
            uint64_t offset = 0;
            do {
                result = aether_syscall6(AETHER_SYS_AFS_PATH_READ, (uintptr_t)path, length(path),
                                         offset, (uintptr_t)io, sizeof(io), 0);
                if (result < 0) { error_code(result); return; }
                for (int64_t i = 0; i < result; ++i) put(io[i]);
                offset += (uint64_t)result;
            } while (result == (int64_t)sizeof(io));
            if (tail()->length) put('\n');
            return;
        }
        if (move) result = aether_call4(AETHER_SYS_AFS_PATH_RENAME, (uintptr_t)path,
                            length(path), (uintptr_t)destination, length(destination));
        else result = aether_call2(equal(cmd, "mkdir") ? AETHER_SYS_AFS_MKDIR :
                                  AETHER_SYS_AFS_PATH_DELETE, (uintptr_t)path, length(path));
        if (result < 0) error_code(result);
        else if (equal(cmd, "mkdir"))
            aether_write("AETHER TERMINAL DIRECTORY CREATED\n", sizeof("AETHER TERMINAL DIRECTORY CREATED\n") - 1);
        return;
    }
    if (equal(cmd, "run")) {
        if (argc < 2) { output("Usage: run NAME [ARGS]\n"); return; }
        const char *name = words[1];
        if (*name == '/') ++name;
        if (!*name || length(name) > 56) { output("Invalid program name.\n"); return; }
        struct aether_task_args args = {0};
        args.count = (unsigned)(argc - 2);
        for (unsigned i = 0; i < args.count; ++i) {
            if (length(words[i+2]) >= AETHER_TASK_ARG_SIZE) { output("Argument too long.\n"); return; }
            copy(args.values[i], words[i+2]);
        }
        int64_t result = aether_call4(AETHER_SYS_TASK_CREATE_CAPTURE, (uintptr_t)name,
                                      length(name), 0, (uintptr_t)&args);
        if (result <= 0) error_code(result);
        else child = (uint64_t)result;
        return;
    }
    output("Unknown command. Type help.\n");
}
static void submit(void) {
    if (input_length) {
        if (history_count == 32) {
            for (unsigned i = 1; i < 32; ++i) copy(history[i-1], history[i]);
            --history_count;
        }
        copy(history[history_count++], input);
    }
    make_prompt();
    output(prompt); put('\n');
    bool exiting = equal(input, "exit");
    if (!exiting) execute();
    input[0] = 0; input_length = cursor = 0;
    history_at = history_count; scroll = 0;
    if (exiting) child = UINT64_MAX;
}
static void recall(int direction) {
    if (history_at == history_count) copy(draft, input);
    if (direction < 0 && history_at) --history_at;
    else if (direction > 0 && history_at < history_count) ++history_at;
    copy(input, history_at == history_count ? draft : history[history_at]);
    input_length = cursor = (unsigned)length(input);
}
static void submit_child(void) {
    if (pending_length || pending_eof) return;
    for (unsigned i = 0; i < input_length; ++i) {
        pending_input[i] = input[i];
        put(input[i]);
    }
    pending_input[input_length] = '\n';
    pending_length = input_length + 1u;
    put('\n');
    input[0] = 0; input_length = cursor = 0;
}
static bool send_child_input(void) {
    if (pending_length) {
        int64_t result = terminal_job_active() ? terminal_job_input(pending_input, pending_length) :
            aether_call3(AETHER_SYS_TASK_INPUT_WRITE, child, (uintptr_t)pending_input, pending_length);
        if (result == -AETHER_EAGAIN) return true;
        if (result != (int64_t)pending_length) {
            pending_length = 0; pending_eof = false;
            output("[Input delivery failed]\n"); return false;
        }
        pending_length = 0;
    }
    if (pending_eof) {
        int64_t result = terminal_job_active() ? terminal_job_input(0, 0) :
            aether_call3(AETHER_SYS_TASK_INPUT_WRITE, child, 0, 0);
        pending_eof = false;
        if (result < 0) { output("[Input close failed]\n"); return false; }
    }
    return true;
}
static void key(uint32_t c) {
    caret_blink.changed_at = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
    caret_blink.visible = true;
    if (c == 3) {
        if (terminal_job_active()) {
            terminal_job_cancel();
            input[0] = 0; input_length = cursor = 0;
            pending_length = 0; pending_eof = false;
            if (tail()->length) put('\n');
            output("[Pipeline cancelled]\n");
        } else if (child) {
            input[0] = 0; input_length = cursor = 0;
            pending_length = 0; pending_eof = false;
            (void)aether_call1(AETHER_SYS_TASK_TERMINATE, child);
        }
        else { make_prompt(); output(prompt); output("^C\n"); input[0] = 0; input_length = cursor = 0; }
        scroll = 0; return;
    }
    if (c == AETHER_KEY_PAGE_UP) { scroll += (height - 32u) / ROW_HEIGHT; return; }
    if (c == AETHER_KEY_PAGE_DOWN) {
        unsigned amount = (height - 32u) / ROW_HEIGHT;
        scroll = scroll > amount ? scroll - amount : 0; return;
    }
    scroll = 0;
    if (running() && (pending_length || pending_eof)) return;
    if (terminal_job_active() && !terminal_job_interactive()) return;
    if (c == 4 && !input_length) {
        if (running()) pending_eof = true;
        else child = UINT64_MAX;
        return;
    }
    if (c == 12) { clear_screen(); return; }
    if (c == 1 || c == AETHER_KEY_HOME) { cursor = 0; return; }
    if (c == 5 || c == AETHER_KEY_END) { cursor = input_length; return; }
    if (c == AETHER_KEY_LEFT) { if (cursor) --cursor; return; }
    if (c == AETHER_KEY_RIGHT) { if (cursor < input_length) ++cursor; return; }
    if (c == AETHER_KEY_UP || c == AETHER_KEY_DOWN) {
        if (!running()) recall(c == AETHER_KEY_UP ? -1 : 1);
        return;
    }
    if (c == '\n' || c == '\r') {
        if (running()) submit_child(); else submit();
        return;
    }
    if (c == 8 || c == 127 || c == AETHER_KEY_DELETE) {
        if (c != AETHER_KEY_DELETE) { if (!cursor) return; --cursor; }
        else if (cursor == input_length) return;
        for (unsigned i = cursor; i < input_length; ++i) input[i] = input[i+1];
        --input_length; return;
    }
    if (c >= 32 && c <= 126 && input_length < TERMINAL_INPUT_MAX) {
        for (unsigned i = input_length + 1u; i > cursor; --i) input[i] = input[i-1];
        input[cursor++] = (char)c; ++input_length;
    }
}
/* While a child runs, poll the mailbox so the window can still close or stop it. */
static bool poll_event(struct aether_window_event *event) {
    if (client.event_count) return aether_window_client_event(&client, event);
    union aether_window_client_message message;
    uint64_t sender = 0;
    int64_t n = aether_call3(AETHER_SYS_IPC_RECEIVE_FROM, (uintptr_t)message.bytes,
                            sizeof(message.bytes), (uintptr_t)&sender);
    if (n != (int64_t)sizeof(message.event) || sender != client.compositor ||
        message.event.version != AETHER_WINDOW_PROTOCOL_VERSION ||
        !aether_window_client_event_type(message.event.type)) return false;
    *event = message.event;
    return aether_window_client_ack_event(&client, event);
}
static bool drain(void) {
    /* A busy writer must not prevent the window from processing input. */
    for (unsigned pass = 0; pass < 18u; ++pass) {
        int64_t n = aether_call3(AETHER_SYS_TASK_CAPTURE_READ, child, (uintptr_t)io, 256);
        if (n > 0) { for (int64_t i = 0; i < n; ++i) put(io[i]); continue; }
        if (n == -AETHER_E2BIG) { output("\n[Output truncated]\n"); continue; }
        return n == 0;
    }
    return true;
}
int64_t aether_main(void) {
    caret_blink.changed_at = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
    caret_blink.visible = true;
    if (!aether_window_client_connect(&client) ||
        !aether_window_client_open(&client, 100, 55, width, height, &window, &reply)) return 1;
    (void)aether_window_client_title(&client, window, "TERMINAL", &reply);
    output("AETHER terminal. Type help to get started.\n\n");
    if (!draw()) return 2;
    aether_write("AETHER TERMINAL READY\n", sizeof("AETHER TERMINAL READY\n") - 1);
    for (;;) {
        if (child == UINT64_MAX) break;
        if (terminal_caret_blink_tick(&caret_blink,
                (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS), CARET_BLINK_TICKS) &&
            !draw()) return 2;
        bool job_progress = false;
        if (terminal_job_active()) {
            (void)send_child_input();
            int result = terminal_job_tick(put, &job_progress);
            if (result) {
                pending_length = 0; pending_eof = false;
                input[0] = 0; input_length = cursor = 0;
                if (tail()->length) put('\n');
                if (result < 0) { output(terminal_job_error()); put('\n'); }
                if (!draw()) return 2;
                if (result > 0)
                    aether_write("AETHER TERMINAL PIPELINE OK\n", sizeof("AETHER TERMINAL PIPELINE OK\n") - 1);
            } else if (!draw()) return 2;
        }
        if (child) {
            bool completed_ok = false;
            if (!drain()) return 3;
            (void)send_child_input();
            int64_t status = aether_call1(AETHER_SYS_TASK_STATUS, child);
            if (status == AETHER_TASK_STATUS_EXITED) {
                if (!drain()) return 3;
                int64_t result = aether_call1(AETHER_SYS_TASK_WAIT, child);
                child = 0;
                pending_length = 0; pending_eof = false;
                input[0] = 0; input_length = cursor = 0;
                if (result < 0) output("[Program exited with an error]\n");
                else if (result != 0) output("[Program exited with a nonzero status]\n");
                completed_ok = result == 0;
                if (tail()->length) put('\n');
            } else if (status < 0) { child = 0; output("[Program status unavailable]\n"); }
            if (!draw()) return 2;
            if (completed_ok)
                aether_write("AETHER TERMINAL PROGRAM EXIT OK\n", sizeof("AETHER TERMINAL PROGRAM EXIT OK\n") - 1);
        }
        struct aether_window_event event;
        if (running()) {
            if (!poll_event(&event)) {
                if (!job_progress) (void)aether_call1(AETHER_SYS_WAIT_EVENT, 2);
                continue;
            }
        } else {
            if (!client.event_count) {
                int64_t wake = aether_call1(AETHER_SYS_WAIT_EVENT, 25);
                if (wake == 0) continue;
                if (wake < 0) return 4;
            }
            if (!aether_window_client_event(&client, &event)) return 4;
        }
        if (event.type == AETHER_WINDOW_EVENT_CLOSE_REQUEST) break;
        if (event.type == AETHER_WINDOW_EVENT_RESIZE) {
            width = event.code & 0xffffu; height = event.code >> 16;
            if (width < 200 || height < 100) {
                if (!aether_window_client_move(&client, window, 0, 0, &reply) ||
                    !aether_window_client_resize(&client, window, 200, 100, &reply) ||
                    !aether_window_client_move(&client, window, 100, 55, &reply)) return 5;
                width = 200; height = 100;
            }
            full_redraw = true;
        } else if (event.type == AETHER_WINDOW_EVENT_KEY) key(event.code);
        else if (event.type == AETHER_WINDOW_EVENT_MOUSE && event.wheel_delta) {
            unsigned amount = (unsigned)(event.wheel_delta > 0 ? event.wheel_delta :
                                         -event.wheel_delta) * 3u;
            if (event.wheel_delta > 0) {
                if (scroll <= UINT32_MAX - amount) scroll += amount;
            } else scroll = scroll > amount ? scroll - amount : 0;
        }
        if (!draw()) return 2;
    }
    if (terminal_job_active()) terminal_job_cancel();
    if (child && child != UINT64_MAX) {
        (void)aether_call1(AETHER_SYS_TASK_TERMINATE, child);
        (void)aether_call1(AETHER_SYS_TASK_WAIT, child);
    }
    if (!aether_window_client_close(&client, window, &reply)) return 6;
    aether_write("AETHER TERMINAL CLOSED\n", sizeof("AETHER TERMINAL CLOSED\n") - 1);
    return 0;
}
