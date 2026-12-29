#include "agent.h"
#include "platform_win.h"
#include "v9xremote/protocol.h"
#include "v9xremote/status.h"

#define V9X_EXEC_MAX_APPLICATION 259ul
#define V9X_EXEC_MAX_COMMAND 2047ul
#define V9X_EXEC_MAX_DIRECTORY 259ul
#define V9X_EXEC_MAX_TIMEOUT 3600000ul
#define V9X_EXEC_MAX_OUTPUT 1048576ul
#define V9X_EXEC_CHUNK 1024ul
#define V9X_EXEC_EOF_GRACE 2000ul

static void v9x_zero_bytes(void *target, unsigned long length)
{
    unsigned char *bytes = (unsigned char *)target;
    unsigned long index;
    for (index = 0ul; index < length; ++index) bytes[index] = 0u;
}

static unsigned long v9x_exec_dec(char *target, unsigned long offset,
                                  unsigned long value)
{
    char reversed[10];
    unsigned long count = 0ul;
    unsigned long index;
    do {
        reversed[count++] = (char)('0' + (value % 10ul));
        value /= 10ul;
    } while (value != 0ul && count < sizeof(reversed));
    for (index = 0ul; index < count; ++index) {
        target[offset + index] = reversed[count - index - 1ul];
    }
    return offset + count;
}

static unsigned long v9x_exec_label(char *target, unsigned long offset,
                                    const char *key, unsigned long value)
{
    while (*key != '\0') target[offset++] = *key++;
    offset = v9x_exec_dec(target, offset, value);
    target[offset++] = ' ';
    return offset;
}

/* Copy up to a bounded number of printable characters from a job string into
   an audit detail buffer, replacing anything unprintable with '?'. */
static unsigned long v9x_exec_text(char *target, unsigned long offset,
                                   const char *text, unsigned long maximum)
{
    unsigned long index = 0ul;
    while (text[index] != '\0' && index < maximum) {
        unsigned char ch = (unsigned char)text[index];
        if (ch < 0x20u || ch > 0x7eu) ch = '?';
        target[offset++] = (char)ch;
        ++index;
    }
    target[offset] = '\0';
    return offset;
}

static int v9x_read_string(const unsigned char *payload, unsigned long length,
                           unsigned long *offset, char *target,
                           unsigned long maximum)
{
    unsigned long string_length;
    unsigned long index;
    if (*offset > length || length - *offset < 2ul) return 0;
    string_length = (unsigned long)v9x_read_u16(payload + *offset);
    *offset += 2ul;
    if (string_length > maximum || string_length > length - *offset) return 0;
    for (index = 0ul; index < string_length; ++index) {
        if (payload[*offset + index] == 0u || payload[*offset + index] > 0x7fu) {
            return 0;
        }
        target[index] = (char)payload[*offset + index];
    }
    target[string_length] = '\0';
    *offset += string_length;
    return 1;
}

static int v9x_contains_quote(const char *text)
{
    while (*text != '\0') {
        if (*text == '"') return 1;
        ++text;
    }
    return 0;
}

static int v9x_append_text(char *target, unsigned long capacity,
                           unsigned long *offset, const char *text)
{
    while (*text != '\0') {
        if (*offset + 1ul >= capacity) return 0;
        target[(*offset)++] = *text++;
    }
    target[*offset] = '\0';
    return 1;
}

static int v9x_build_command_line(const V9xExecSlot *job, char *target,
                                  unsigned long capacity)
{
    unsigned long offset = 0ul;
    target[0] = '\0';
    if (job->mode == V9X_EXEC_MODE_SHELL) {
        return v9x_append_text(target, capacity, &offset,
                               v9x_platform_shell_prefix()) &&
               v9x_append_text(target, capacity, &offset, job->command);
    }
    if (v9x_contains_quote(job->application)) return 0;
    if (!v9x_append_text(target, capacity, &offset, "\"") ||
        !v9x_append_text(target, capacity, &offset, job->application) ||
        !v9x_append_text(target, capacity, &offset, "\"")) return 0;
    if (job->command[0] != '\0') {
        if (!v9x_append_text(target, capacity, &offset, " ") ||
            !v9x_append_text(target, capacity, &offset, job->command)) return 0;
    }
    return 1;
}

/* A hidden GUI child never receives WM_PAINT, so applying the show-window
   flag to a GUI-subsystem executable deadlocks paint-driven test programs.
   Direct mode therefore reads the target's PE optional header and leaves a
   GUI child's initial window state to the application, matching START. */
#define V9X_APP_OTHER 0   /* not a PE32 image: DOS, Win16, batch, missing */
#define V9X_APP_CONSOLE 1
#define V9X_APP_GUI 2

static int v9x_application_kind(const char *path)
{
    HANDLE file;
    unsigned char header[96];
    DWORD read_count = 0ul;
    unsigned long pe_offset;
    int kind = V9X_APP_OTHER;
    file = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                       0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0);
    if (file == INVALID_HANDLE_VALUE) return 0;
    if (ReadFile(file, header, 64ul, &read_count, 0) && read_count == 64ul &&
        header[0] == 'M' && header[1] == 'Z') {
        pe_offset = v9x_read_u32(header + 60);
        if (pe_offset >= 64ul && pe_offset <= 0x08000000ul &&
            SetFilePointer(file, (LONG)pe_offset, 0, FILE_BEGIN) == pe_offset &&
            ReadFile(file, header, 96ul, &read_count, 0) && read_count == 96ul &&
            header[0] == 'P' && header[1] == 'E' &&
            header[2] == 0u && header[3] == 0u &&
            v9x_read_u16(header + 20) >= 70u &&
            v9x_read_u16(header + 24) == 0x010bu) {
            kind = v9x_read_u16(header + 92) == 2u ? V9X_APP_GUI
                                                    : V9X_APP_CONSOLE;
        }
    }
    CloseHandle(file);
    return kind;
}

static int v9x_application_is_gui(const char *path)
{
    return v9x_application_kind(path) == V9X_APP_GUI;
}

/* Win9x has no PROC_THREAD_ATTRIBUTE handle lists, so inheritance is
   controlled the classic way: create the pipe with both ends non-inheritable,
   then hand the child an inheritable duplicate of only the write end. The
   agent-side read end can then never leak into the child or its
   descendants, and every write handle disappears when the child's process
   tree stops holding its duplicates. */
static int v9x_create_capture_pipe(HANDLE *read_end, HANDLE *child_write)
{
    HANDLE write_local = 0;
    *read_end = 0;
    *child_write = 0;
    if (!CreatePipe(read_end, &write_local, 0, 4096ul)) return 0;
    if (!DuplicateHandle(GetCurrentProcess(), write_local,
                         GetCurrentProcess(), child_write, 0ul, TRUE,
                         DUPLICATE_SAME_ACCESS)) {
        CloseHandle(write_local);
        CloseHandle(*read_end);
        *read_end = 0;
        *child_write = 0;
        return 0;
    }
    CloseHandle(write_local);
    return 1;
}

static int v9x_send_pipe_data(V9xExecSlot *job, HANDLE pipe_handle,
                              unsigned short message_type, DWORD limit,
                              DWORD *total, DWORD *sent_total, DWORD *flags,
                              DWORD truncate_flag, int *broken)
{
    unsigned char buffer[V9X_EXEC_CHUNK];
    DWORD available = 0ul;
    DWORD read_count = 0ul;
    DWORD send_count;
    if (*broken) return 1;
    if (!PeekNamedPipe(pipe_handle, 0, 0ul, 0, &available, 0)) {
        if (GetLastError() == ERROR_BROKEN_PIPE) *broken = 1;
        return 1;
    }
    if (available == 0ul) return 1;
    if (available > sizeof(buffer)) available = sizeof(buffer);
    if (!ReadFile(pipe_handle, buffer, available, &read_count, 0)) {
        if (GetLastError() == ERROR_BROKEN_PIPE) *broken = 1;
        return 1;
    }
    if (0xfffffffful - *total < read_count) *total = 0xfffffffful;
    else *total += read_count;
    send_count = read_count;
    if (*sent_total >= limit) send_count = 0ul;
    else if (send_count > limit - *sent_total) send_count = limit - *sent_total;
    if (send_count != 0ul) {
        if (!v9x_send_frame(job->owner, message_type, job->request_id,
                            buffer, send_count)) return 0;
        *sent_total += send_count;
    }
    if (send_count != read_count) *flags |= truncate_flag;
    return 1;
}

/* ---- detached children: remembered for their exit code ---------------- */

static void v9x_detached_clear(V9xDetachedJob *job)
{
    if (job->process != 0) CloseHandle(job->process);
    job->process = 0;
    job->process_id = 0ul;
}

/* Under detached_lock. */
static void v9x_detached_reap_locked(V9xAgentState *machine)
{
    unsigned long i;
    for (i = 0ul; i < V9X_DETACHED_MAX; ++i) {
        V9xDetachedJob *job = &machine->detached[i];
        if (job->process == 0 ||
            WaitForSingleObject(job->process, 0ul) != WAIT_OBJECT_0) continue;
        if (GetExitCodeProcess(job->process, &job->exit_code)) {
            CloseHandle(job->process);
            job->process = 0;
        } else {
            v9x_detached_clear(job);
        }
    }
}

/* Note the exit codes of finished children and let go of their handles. */
void v9x_detached_reap(V9xAgentState *machine)
{
    EnterCriticalSection(&machine->detached_lock);
    v9x_detached_reap_locked(machine);
    LeaveCriticalSection(&machine->detached_lock);
}

/* Takes over `process`. A full table forgets its oldest finished child, or
   its oldest one when all still run. */
static void v9x_detached_track(V9xAgentState *machine, DWORD process_id,
                               HANDLE process)
{
    V9xDetachedJob *chosen = 0;
    unsigned long i;
    EnterCriticalSection(&machine->detached_lock);
    v9x_detached_reap_locked(machine);
    for (i = 0ul; i < V9X_DETACHED_MAX; ++i) {
        if (machine->detached[i].process_id == process_id) {
            v9x_detached_clear(&machine->detached[i]);
        }
    }
    for (i = 0ul; i < V9X_DETACHED_MAX; ++i) {
        V9xDetachedJob *job = &machine->detached[i];
        if (job->process_id == 0ul) {
            chosen = job;
            break;
        }
        if (chosen == 0 ||
            (job->process == 0 && chosen->process != 0) ||
            ((job->process == 0) == (chosen->process == 0) &&
             job->order < chosen->order)) chosen = job;
    }
    v9x_detached_clear(chosen);
    chosen->process_id = process_id;
    chosen->process = process;
    chosen->exit_code = 0ul;
    chosen->order = ++machine->detached_order;
    LeaveCriticalSection(&machine->detached_lock);
}

/* V9X_EXIT_*; *exit_code is set only for V9X_EXIT_EXITED. */
DWORD v9x_detached_exit(V9xAgentState *machine, DWORD process_id,
                        DWORD *exit_code)
{
    DWORD state = V9X_EXIT_UNKNOWN;
    unsigned long i;
    EnterCriticalSection(&machine->detached_lock);
    v9x_detached_reap_locked(machine);
    for (i = 0ul; i < V9X_DETACHED_MAX; ++i) {
        V9xDetachedJob *job = &machine->detached[i];
        if (job->process_id != process_id) continue;
        state = job->process != 0 ? V9X_EXIT_RUNNING : V9X_EXIT_EXITED;
        if (state == V9X_EXIT_EXITED) *exit_code = job->exit_code;
        break;
    }
    LeaveCriticalSection(&machine->detached_lock);
    return state;
}

/* Windows may give a finished child's pid to another program. When `process`
   (opened from that pid) runs although our child has exited, forget the
   child, so its exit code is never reported for the other program. */
void v9x_detached_check_reuse(V9xAgentState *machine, DWORD process_id,
                              HANDLE process)
{
    unsigned long i;
    EnterCriticalSection(&machine->detached_lock);
    for (i = 0ul; i < V9X_DETACHED_MAX; ++i) {
        V9xDetachedJob *job = &machine->detached[i];
        if (job->process_id == process_id && job->process == 0 &&
            WaitForSingleObject(process, 0ul) == WAIT_TIMEOUT) {
            v9x_detached_clear(job);
        }
    }
    LeaveCriticalSection(&machine->detached_lock);
}

static DWORD WINAPI v9x_execution_worker(LPVOID parameter)
{
    V9xExecSlot *job = (V9xExecSlot *)parameter;
    SECURITY_ATTRIBUTES security;
    STARTUPINFOA startup;
    PROCESS_INFORMATION process;
    HANDLE stdout_read = 0;
    HANDLE stdout_write = 0;
    HANDLE stderr_read = 0;
    HANDLE stderr_write = 0;
    HANDLE stdin_handle = INVALID_HANDLE_VALUE;
    DWORD result = V9X_EXEC_RESULT_INTERNAL;
    DWORD native_error = 0ul;
    DWORD exit_code = 0xfffffffful;
    DWORD flags;
    DWORD stdout_total = 0ul;
    DWORD stderr_total = 0ul;
    DWORD stdout_sent = 0ul;
    DWORD stderr_sent = 0ul;
    DWORD started = GetTickCount();
    DWORD wait_result;
    DWORD drain_count;
    DWORD eof_tick = 0ul;
    int stdout_broken = 0;
    int stderr_broken = 0;
    int eof_seen = 0;
    int detach;
    DWORD child_pid = 0ul;
    unsigned char complete[32];
    char command_line[2320];
    BOOL created = FALSE;

    detach = (job->options & V9X_EXEC_OPTION_DETACH) != 0u;
    flags = detach ? V9X_EXEC_FLAG_DETACHED : V9X_EXEC_FLAG_PIPE_CAPTURE;

    v9x_zero_bytes(&security, sizeof(security));
    v9x_zero_bytes(&startup, sizeof(startup));
    v9x_zero_bytes(&process, sizeof(process));
    security.nLength = sizeof(security);
    security.bInheritHandle = TRUE;
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    if (job->mode == V9X_EXEC_MODE_DIRECT &&
        v9x_application_is_gui(job->application)) {
        flags |= V9X_EXEC_FLAG_GUI_WINDOW;
    } else {
        startup.dwFlags |= STARTF_USESHOWWINDOW;
        startup.wShowWindow = job->show_window ? SW_SHOWNORMAL : SW_HIDE;
    }

    if (!v9x_build_command_line(job, command_line, sizeof(command_line))) {
        native_error = ERROR_INVALID_PARAMETER;
        result = V9X_EXEC_RESULT_CREATE_FAILED;
        goto complete_job;
    }
    {
        char detail[160];
        unsigned long at = 0ul;
        at = v9x_exec_label(detail, at, "rid=", job->request_id);
        at = v9x_exec_label(detail, at, "mode=", job->mode);
        detail[at++] = 'c'; detail[at++] = 'm'; detail[at++] = 'd';
        detail[at++] = '=';
        (void)v9x_exec_text(detail, at,
                            job->mode == V9X_EXEC_MODE_SHELL ?
                                job->command : job->application, 96ul);
        v9x_log_event("exec-start", detail);
    }
    if (!detach &&
        (!v9x_create_capture_pipe(&stdout_read, &stdout_write) ||
         !v9x_create_capture_pipe(&stderr_read, &stderr_write))) {
        native_error = GetLastError();
        result = V9X_EXEC_RESULT_CREATE_FAILED;
        goto complete_job;
    }
    stdin_handle = CreateFileA("NUL",
                               detach ? GENERIC_READ | GENERIC_WRITE :
                                        GENERIC_READ,
                               FILE_SHARE_READ | FILE_SHARE_WRITE, &security,
                               OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0);
    if (stdin_handle == INVALID_HANDLE_VALUE) {
        native_error = GetLastError();
        result = V9X_EXEC_RESULT_CREATE_FAILED;
        goto complete_job;
    }
    startup.hStdInput = stdin_handle;
    startup.hStdOutput = detach ? stdin_handle : stdout_write;
    startup.hStdError = detach ? stdin_handle : stderr_write;
    created = CreateProcessA(job->mode == V9X_EXEC_MODE_DIRECT ?
                                 job->application : 0,
                             command_line, 0, 0, TRUE, 0ul, 0,
                             job->directory[0] != '\0' ? job->directory : 0,
                             &startup, &process);
    native_error = created ? 0ul : GetLastError();
    CloseHandle(stdin_handle); stdin_handle = INVALID_HANDLE_VALUE;
    if (stdout_write != 0) { CloseHandle(stdout_write); stdout_write = 0; }
    if (stderr_write != 0) { CloseHandle(stderr_write); stderr_write = 0; }
    if (!created) {
        result = V9X_EXEC_RESULT_CREATE_FAILED;
        goto complete_job;
    }
    CloseHandle(process.hThread); process.hThread = 0;
    child_pid = process.dwProcessId;
    if (!detach) job->process_id = child_pid;

    result = V9X_EXEC_RESULT_OK;
    if (detach) {
        /* Fire-and-forget launch: no capture and no wait, so a child that
           lives past this request (installer, START-style spawn) can never
           hold the execution slot. Exit code 0 is nominal; the real one is
           PROCESS_EXIT's to report, from the handle kept here. */
        exit_code = 0ul;
        v9x_detached_track(job->owner->machine, child_pid, process.hProcess);
        process.hProcess = 0;
        goto complete_job;
    }
    for (;;) {
        if (!v9x_send_pipe_data(job, stdout_read, V9X_MSG_EXEC_STDOUT,
                                job->stdout_limit, &stdout_total, &stdout_sent,
                                &flags, V9X_EXEC_FLAG_STDOUT_TRUNCATED,
                                &stdout_broken) ||
            !v9x_send_pipe_data(job, stderr_read, V9X_MSG_EXEC_STDERR,
                                job->stderr_limit, &stderr_total, &stderr_sent,
                                &flags, V9X_EXEC_FLAG_STDERR_TRUNCATED,
                                &stderr_broken)) {
            InterlockedExchange(&job->cancel, 1l);
        }
        if (v9x_flag_read(&job->cancel) != 0l) {
            flags |= V9X_EXEC_FLAG_CANCELLED;
            result = V9X_EXEC_RESULT_CANCELLED;
            (void)TerminateProcess(process.hProcess, 0xfffffffeul);
            break;
        }
        if (job->timeout_ms != 0ul && GetTickCount() - started >= job->timeout_ms) {
            flags |= V9X_EXEC_FLAG_TIMED_OUT;
            result = V9X_EXEC_RESULT_TIMEOUT;
            (void)TerminateProcess(process.hProcess, 0xfffffffdul);
            break;
        }
        if (job->mode == V9X_EXEC_MODE_SHELL && stdout_broken && stderr_broken) {
            /* Every write handle on both pipes is gone, so COMMAND.COM has
               finished, yet the process handle is still unsignaled: on Win9x
               the DOS-VM wrapper lingers while START-spawned or Win16
               descendants keep it alive, and without job objects nothing can
               wait on the tree. After a short grace, discard the wrapper and
               report the command complete instead of burning the timeout. */
            if (!eof_seen) {
                eof_seen = 1;
                eof_tick = GetTickCount();
            } else if (GetTickCount() - eof_tick >= V9X_EXEC_EOF_GRACE) {
                flags |= V9X_EXEC_FLAG_ORPHANED;
                (void)TerminateProcess(process.hProcess, 0ul);
                break;
            }
        }
        wait_result = WaitForSingleObject(process.hProcess, 20ul);
        if (wait_result == WAIT_OBJECT_0) break;
        if (wait_result == WAIT_FAILED) {
            native_error = GetLastError();
            result = V9X_EXEC_RESULT_INTERNAL;
            (void)TerminateProcess(process.hProcess, 0xfffffffcul);
            break;
        }
    }
    (void)WaitForSingleObject(process.hProcess, 5000ul);
    for (drain_count = 0ul; drain_count < 32ul; ++drain_count) {
        DWORD before_stdout = stdout_total;
        DWORD before_stderr = stderr_total;
        (void)v9x_send_pipe_data(job, stdout_read, V9X_MSG_EXEC_STDOUT,
                                 job->stdout_limit, &stdout_total, &stdout_sent,
                                 &flags, V9X_EXEC_FLAG_STDOUT_TRUNCATED,
                                 &stdout_broken);
        (void)v9x_send_pipe_data(job, stderr_read, V9X_MSG_EXEC_STDERR,
                                 job->stderr_limit, &stderr_total, &stderr_sent,
                                 &flags, V9X_EXEC_FLAG_STDERR_TRUNCATED,
                                 &stderr_broken);
        if (before_stdout == stdout_total && before_stderr == stderr_total) break;
    }
    if (!GetExitCodeProcess(process.hProcess, &exit_code) && native_error == 0ul) {
        native_error = GetLastError();
        result = V9X_EXEC_RESULT_INTERNAL;
    }

complete_job:
    job->process_id = 0ul;
    if (stdout_write != 0) CloseHandle(stdout_write);
    if (stderr_write != 0) CloseHandle(stderr_write);
    if (stdin_handle != INVALID_HANDLE_VALUE) CloseHandle(stdin_handle);
    if (stdout_read != 0) CloseHandle(stdout_read);
    if (stderr_read != 0) CloseHandle(stderr_read);
    if (process.hThread != 0) CloseHandle(process.hThread);
    if (process.hProcess != 0) CloseHandle(process.hProcess);
    v9x_write_u32(complete, result);
    v9x_write_u32(complete + 4, exit_code);
    v9x_write_u32(complete + 8, native_error);
    v9x_write_u32(complete + 12, GetTickCount() - started);
    v9x_write_u32(complete + 16, stdout_total);
    v9x_write_u32(complete + 20, stderr_total);
    v9x_write_u32(complete + 24, flags);
    v9x_write_u32(complete + 28, child_pid);
    (void)v9x_send_frame(job->owner, V9X_MSG_EXEC_COMPLETE, job->request_id,
                         complete,
                         (job->options & V9X_EXEC_OPTION_PID) != 0u ? 32ul : 28ul);
    {
        char detail[160];
        unsigned long at = 0ul;
        at = v9x_exec_label(detail, at, "rid=", job->request_id);
        at = v9x_exec_label(detail, at, "result=", result);
        at = v9x_exec_label(detail, at, "exit=", exit_code);
        at = v9x_exec_label(detail, at, "ms=", GetTickCount() - started);
        at = v9x_exec_label(detail, at, "out=", stdout_total);
        at = v9x_exec_label(detail, at, "err=", stderr_total);
        at = v9x_exec_label(detail, at, "flags=", flags);
        if (at != 0ul) detail[at - 1ul] = '\0';
        v9x_log_event("exec-complete", detail);
    }
    InterlockedExchange(&job->cancel, 0l);
    InterlockedExchange(&job->active, 0l);
    return 0ul;
}

unsigned long v9x_execution_prepare(V9xConnection *conn,
                                    unsigned long request_id,
                                    const unsigned char *payload,
                                    unsigned long length)
{
    V9xAgentState *machine = conn->machine;
    unsigned long offset = 16ul;
    DWORD thread_id = 0ul;
    V9xExecSlot *slot = 0;
    unsigned long i;
    if (length < 22ul) return V9X_STATUS_INVALID_PAYLOAD;
    /* Claim the first free pool slot atomically; BUSY only when every slot is
       already running a job. The exchange winner owns the slot. */
    for (i = 0ul; i < V9X_EXEC_POOL_SIZE; ++i) {
        if (v9x_flag_acquire(&machine->exec_pool[i].active)) {
            slot = &machine->exec_pool[i];
            break;
        }
    }
    if (slot == 0) return V9X_STATUS_BUSY;
    if (slot->thread != 0) {
        CloseHandle(slot->thread);
        slot->thread = 0;
    }
    slot->owner = conn;
    slot->request_id = request_id;
    slot->mode = payload[0];
    slot->show_window = payload[1];
    slot->options = v9x_read_u16(payload + 2);
    slot->timeout_ms = v9x_read_u32(payload + 4);
    slot->stdout_limit = v9x_read_u32(payload + 8);
    slot->stderr_limit = v9x_read_u32(payload + 12);
    if ((slot->options & ~V9X_EXEC_OPTION_MASK) != 0u ||
        slot->mode > V9X_EXEC_MODE_SHELL || slot->show_window > 1u ||
        slot->timeout_ms > V9X_EXEC_MAX_TIMEOUT ||
        slot->stdout_limit > V9X_EXEC_MAX_OUTPUT ||
        slot->stderr_limit > V9X_EXEC_MAX_OUTPUT ||
        !v9x_read_string(payload, length, &offset, slot->application,
                         V9X_EXEC_MAX_APPLICATION) ||
        !v9x_read_string(payload, length, &offset, slot->command,
                         V9X_EXEC_MAX_COMMAND) ||
        !v9x_read_string(payload, length, &offset, slot->directory,
                         V9X_EXEC_MAX_DIRECTORY) || offset != length ||
        (slot->mode == V9X_EXEC_MODE_DIRECT && slot->application[0] == '\0') ||
        (slot->mode == V9X_EXEC_MODE_SHELL && slot->command[0] == '\0')) {
        InterlockedExchange(&slot->active, 0l);
        return V9X_STATUS_INVALID_PAYLOAD;
    }
    /* With allow_dos_vm=0 on Win9x only Win32 GUI-subsystem executables may
       run: COMMAND.COM, console-subsystem EXEs and DOS programs all make
       Windows create a virtual machine, hidden or not. On NT CMD.EXE and
       console EXEs are native Win32; only DOS and Win16 images start NTVDM,
       so only a non-PE direct-mode target is refused there. */
    if (!conn->machine->allow_dos_vm &&
        (v9x_platform_is_nt() ?
             (slot->mode == V9X_EXEC_MODE_DIRECT &&
              v9x_application_kind(slot->application) == V9X_APP_OTHER) :
             (slot->mode == V9X_EXEC_MODE_SHELL ||
              !v9x_application_is_gui(slot->application)))) {
        InterlockedExchange(&slot->active, 0l);
        return V9X_STATUS_UNSUPPORTED_OPERATION;
    }
    InterlockedExchange(&slot->cancel, 0l);
    slot->thread = CreateThread(0, 65536ul, v9x_execution_worker,
                                slot, CREATE_SUSPENDED, &thread_id);
    if (slot->thread == 0) {
        InterlockedExchange(&slot->active, 0l);
        return V9X_STATUS_CREATE_FAILED;
    }
    conn->pending_exec = slot;
    return V9X_STATUS_OK;
}

int v9x_execution_resume(V9xConnection *conn)
{
    V9xExecSlot *slot = conn->pending_exec;
    conn->pending_exec = 0;
    if (slot == 0) return 0;
    if (slot->thread != 0 && ResumeThread(slot->thread) != 0xfffffffful) {
        return 1;
    }
    if (slot->thread != 0) {
        (void)TerminateThread(slot->thread, 1ul);
        CloseHandle(slot->thread);
        slot->thread = 0;
    }
    InterlockedExchange(&slot->active, 0l);
    return 0;
}

/* Cancel is scoped to (owner, request_id): request ids are unique only per
   owner, so never match on request_id alone. */
int v9x_execution_cancel(V9xConnection *conn, unsigned long request_id)
{
    V9xAgentState *machine = conn->machine;
    unsigned long i;
    for (i = 0ul; i < V9X_EXEC_POOL_SIZE; ++i) {
        V9xExecSlot *slot = &machine->exec_pool[i];
        if (v9x_flag_read(&slot->active) != 0l &&
            slot->owner == conn && slot->request_id == request_id) {
            InterlockedExchange(&slot->cancel, 1l);
            return 1;
        }
    }
    return 0;
}

void v9x_execution_disconnect(V9xConnection *conn)
{
    V9xAgentState *machine = conn->machine;
    unsigned long i;
    for (i = 0ul; i < V9X_EXEC_POOL_SIZE; ++i) {
        V9xExecSlot *slot = &machine->exec_pool[i];
        if (slot->owner != conn) continue;
        if (v9x_flag_read(&slot->active) != 0l) {
            InterlockedExchange(&slot->cancel, 1l);
            if (slot->thread != 0 &&
                WaitForSingleObject(slot->thread, 5000ul) == WAIT_TIMEOUT) {
                (void)TerminateThread(slot->thread, 1ul);
                InterlockedExchange(&slot->active, 0l);
            }
        }
        if (slot->thread != 0) {
            CloseHandle(slot->thread);
            slot->thread = 0;
        }
    }
}

/* 1 while any execution slot this connection started is still running. */
int v9x_execution_owned(const V9xConnection *conn)
{
    unsigned long i;
    for (i = 0ul; i < V9X_EXEC_POOL_SIZE; ++i) {
        const V9xExecSlot *slot = &conn->machine->exec_pool[i];
        if (slot->owner == conn && v9x_flag_read(&slot->active) != 0l) return 1;
    }
    return 0;
}

int v9x_execution_any_active(V9xAgentState *machine)
{
    unsigned long i;
    for (i = 0ul; i < V9X_EXEC_POOL_SIZE; ++i) {
        if (v9x_flag_read(&machine->exec_pool[i].active) != 0l) {
            return 1;
        }
    }
    return 0;
}
