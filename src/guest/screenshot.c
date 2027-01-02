#include "agent.h"
#include "v9xremote/crc32.h"
#include "v9xremote/protocol.h"
#include "v9xremote/shotxf.h"
#include "v9xremote/status.h"

#define V9X_SCREEN_MAX_BYTES 16777216ul
#define V9X_SCREEN_HELPER_TIMEOUT 7500ul

static const char v9x_screen_helper[] = "C:\\V9XREMOTE\\V9XSHOT.EXE";
static const char v9x_screen_capture[] = "C:\\V9XREMOTE\\TEMP\\CAPTURE.$$$";
static const char v9x_screen_metadata[] = "C:\\V9XREMOTE\\TEMP\\CAPTURE.DAT";

/* The payload is the path string, optionally followed by a V9xShotOptions
   block (V9X_CAP_SCREENSHOT_OPTIONS). Without one, options are all zero:
   the capture goes out untouched, as before 0.13.0. */
static int v9x_screen_path(const unsigned char *payload, unsigned long length,
                           char *path, V9xShotOptions *options)
{
    unsigned long path_length;
    unsigned long index;
    options->flags = 0ul;
    options->x = 0ul;
    options->y = 0ul;
    options->width = 0ul;
    options->height = 0ul;
    options->scale_percent = 0ul;
    if (length < 3ul) return 0;
    path_length = (unsigned long)v9x_read_u16(payload);
    if (path_length == 0ul || path_length > 259ul) return 0;
    if (path_length + 2ul + V9X_SHOT_OPTIONS_SIZE == length) {
        if (!v9x_shot_options_decode(payload + 2ul + path_length,
                                     V9X_SHOT_OPTIONS_SIZE, options)) return 0;
    } else if (path_length + 2ul != length) {
        return 0;
    }
    for (index = 0ul; index < path_length; ++index) {
        if (payload[index + 2ul] == 0u || payload[index + 2ul] > 0x7fu) return 0;
        path[index] = (char)payload[index + 2ul];
    }
    path[path_length] = '\0';
    return 1;
}

static int v9x_ascii_path_equal(const char *left, const char *right)
{
    unsigned char a;
    unsigned char b;
    for (;;) {
        a = (unsigned char)*left++;
        b = (unsigned char)*right++;
        if (a >= 'a' && a <= 'z') a = (unsigned char)(a - ('a' - 'A'));
        if (b >= 'a' && b <= 'z') b = (unsigned char)(b - ('a' - 'A'));
        if (a != b) return 0;
        if (a == 0u) return 1;
    }
}

static int v9x_screen_error(V9xConnection *conn, DWORD request_id,
                            DWORD status, DWORD native_error,
                            const char *detail)
{
    unsigned long offset = 8ul;
    v9x_write_u32(conn->screen_response, status);
    v9x_write_u32(conn->screen_response + 4, native_error);
    if (!v9x_append_string(conn->screen_response, sizeof(conn->screen_response),
                           &offset, detail)) return 0;
    return v9x_send_frame(conn, V9X_MSG_ERROR_RESPONSE, request_id,
                          conn->screen_response, offset);
}

static int v9x_write_all(HANDLE file, const unsigned char *data, DWORD length,
                         DWORD *native_error)
{
    DWORD offset = 0ul;
    DWORD written;
    while (offset < length) {
        if (!WriteFile(file, data + offset, length - offset, &written, 0) ||
            written == 0ul) {
            *native_error = GetLastError();
            return 0;
        }
        offset += written;
    }
    return 1;
}

static int v9x_read_all(HANDLE file, unsigned char *data, DWORD length,
                        DWORD *native_error)
{
    DWORD offset = 0ul;
    DWORD received;
    while (offset < length) {
        if (!ReadFile(file, data + offset, length - offset, &received, 0) ||
            received == 0ul) {
            *native_error = GetLastError();
            return 0;
        }
        offset += received;
    }
    return 1;
}

int v9x_desktop_ready(void)
{
    HWND desktop = GetDesktopWindow();
    HWND shell_desktop = FindWindowA("Progman", 0);
    HWND taskbar = FindWindowA("Shell_TrayWnd", 0);
    return desktop != 0 && IsWindowVisible(desktop) &&
           (shell_desktop != 0 || taskbar != 0);
}

void v9x_screen_info(DWORD *width, DWORD *height, DWORD *bits_per_pixel)
{
    /* Keep HELLO and INFO out of GDI.  A damaged display driver must not be
       able to fault the long-lived agent merely because a client connects. */
    *width = (DWORD)GetSystemMetrics(SM_CXSCREEN);
    *height = (DWORD)GetSystemMetrics(SM_CYSCREEN);
    *bits_per_pixel = 0ul;
}

static int v9x_run_screen_helper(DWORD *native_error)
{
    STARTUPINFOA startup;
    PROCESS_INFORMATION process;
    char command_line[64];
    DWORD wait_result;
    DWORD exit_code = 0ul;
    unsigned long index;

    for (index = 0ul; index < sizeof(startup); ++index)
        ((unsigned char *)&startup)[index] = 0u;
    for (index = 0ul; index < sizeof(process); ++index)
        ((unsigned char *)&process)[index] = 0u;
    startup.cb = sizeof(startup);
    for (index = 0ul; v9x_screen_helper[index] != '\0'; ++index)
        command_line[index] = v9x_screen_helper[index];
    command_line[index] = '\0';

    (void)DeleteFileA(v9x_screen_capture);
    (void)DeleteFileA(v9x_screen_metadata);
    if (!CreateProcessA(v9x_screen_helper, command_line, 0, 0, FALSE,
                        CREATE_NEW_PROCESS_GROUP, 0, "C:\\V9XREMOTE\\TEMP",
                        &startup, &process)) {
        *native_error = GetLastError();
        return 0;
    }
    CloseHandle(process.hThread);
    wait_result = WaitForSingleObject(process.hProcess,
                                      V9X_SCREEN_HELPER_TIMEOUT);
    if (wait_result == WAIT_TIMEOUT) {
        v9x_log_line("screenshot-helper-timeout");
        (void)TerminateProcess(process.hProcess, ERROR_TIMEOUT);
        (void)WaitForSingleObject(process.hProcess, 1000ul);
        *native_error = ERROR_TIMEOUT;
        CloseHandle(process.hProcess);
        return 0;
    }
    if (wait_result != WAIT_OBJECT_0 ||
        !GetExitCodeProcess(process.hProcess, &exit_code)) {
        *native_error = GetLastError();
        CloseHandle(process.hProcess);
        return 0;
    }
    CloseHandle(process.hProcess);
    if (exit_code != 0ul) {
        v9x_log_line("screenshot-helper-failed");
        *native_error = exit_code;
        return 0;
    }
    return 1;
}

int v9x_capture_screenshot(V9xConnection *conn, unsigned long request_id,
                           const unsigned char *payload,
                           unsigned long length)
{
    char path[260];
    unsigned char metadata[20];
    unsigned char *image = 0;
    HGLOBAL allocation = 0;
    HGLOBAL shaped_allocation = 0;
    HGLOBAL work_allocation = 0;
    V9xShotOptions options;
    v9x_u16 shaped_status = V9X_SHOTXF_OK;
    HANDLE file = INVALID_HANDLE_VALUE;
    DWORD width;
    DWORD height;
    DWORD source_bpp;
    DWORD file_bytes;
    DWORD actual_bytes;
    DWORD native_error = 0ul;
    DWORD crc;
    unsigned long response_offset = 20ul;
    int success = 0;
    int locked = 0;

    if (!v9x_screen_path(payload, length, path, &options)) {
        return v9x_screen_error(conn, request_id, V9X_STATUS_INVALID_PAYLOAD,
                                ERROR_INVALID_PARAMETER,
                                "invalid screenshot path");
    }
    if (v9x_ascii_path_equal(path, v9x_screen_capture) ||
        v9x_ascii_path_equal(path, v9x_screen_metadata)) {
        return v9x_screen_error(conn, request_id, V9X_STATUS_INVALID_PAYLOAD,
                                ERROR_INVALID_PARAMETER,
                                "screenshot path is reserved");
    }
    if (v9x_execution_any_active(conn->machine)) {
        return v9x_screen_error(conn, request_id, V9X_STATUS_BUSY, 0ul,
                                "execution active");
    }
    if (!v9x_desktop_ready()) {
        return v9x_screen_error(conn, request_id, V9X_STATUS_BUSY, 0ul,
                                "desktop not ready for screenshot");
    }
    /* The helper and its output files (CAPTURE.$$$/CAPTURE.DAT) are a single
       machine-wide resource, so only one connection may capture at a time. */
    EnterCriticalSection(&conn->machine->screenshot_lock);
    locked = 1;
    v9x_log_line("screenshot-helper-start");
    if (!v9x_run_screen_helper(&native_error)) goto cleanup;

    file = CreateFileA(v9x_screen_metadata, GENERIC_READ, FILE_SHARE_READ, 0,
                       OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0);
    if (file == INVALID_HANDLE_VALUE) { native_error = GetLastError(); goto cleanup; }
    if (GetFileSize(file, 0) != sizeof(metadata) ||
        !v9x_read_all(file, metadata, sizeof(metadata), &native_error)) goto cleanup;
    CloseHandle(file);
    file = INVALID_HANDLE_VALUE;
    if (v9x_read_u32(metadata) != 0x31533956ul) {
        native_error = ERROR_INVALID_DATA; goto cleanup;
    }
    width = v9x_read_u32(metadata + 4);
    height = v9x_read_u32(metadata + 8);
    source_bpp = v9x_read_u32(metadata + 12);
    file_bytes = v9x_read_u32(metadata + 16);
    if (width == 0ul || height == 0ul || width > 4096ul || height > 4096ul ||
        file_bytes < 54ul || file_bytes > V9X_SCREEN_MAX_BYTES + 54ul) {
        native_error = ERROR_INVALID_DATA; goto cleanup;
    }

    file = CreateFileA(v9x_screen_capture, GENERIC_READ, FILE_SHARE_READ, 0,
                       OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0);
    if (file == INVALID_HANDLE_VALUE) { native_error = GetLastError(); goto cleanup; }
    actual_bytes = GetFileSize(file, 0);
    if (actual_bytes != file_bytes || actual_bytes == 0xfffffffful) {
        native_error = ERROR_INVALID_DATA; goto cleanup;
    }
    allocation = GlobalAlloc(GMEM_FIXED, file_bytes);
    if (allocation == 0) { native_error = ERROR_NOT_ENOUGH_MEMORY; goto cleanup; }
    image = (unsigned char *)allocation;
    if (!v9x_read_all(file, image, file_bytes, &native_error)) goto cleanup;
    CloseHandle(file);
    file = INVALID_HANDLE_VALUE;
    if (image[0] != 'B' || image[1] != 'M' ||
        v9x_read_u32(image + 2) != file_bytes ||
        v9x_read_u32(image + 18) != width ||
        v9x_read_u32(image + 22) != height) {
        native_error = ERROR_INVALID_DATA; goto cleanup;
    }

    if (v9x_shot_options_active(&options)) {
        /* Crop/scale/repack before anything is written or sent. The plan
           fixes the output size, and with it both buffer sizes. */
        v9x_u32 region_x, region_y, region_width, region_height;
        v9x_u32 output_width, output_height, output_bits, output_bytes;
        v9x_u32 output_capacity;
        v9x_u32 work_capacity;
        shaped_status = v9x_shotxf_plan(&options, width, height,
                                        &region_x, &region_y,
                                        &region_width, &region_height,
                                        &output_width, &output_height);
        if (shaped_status != V9X_SHOTXF_OK) {
            native_error = ERROR_INVALID_PARAMETER; goto cleanup;
        }
        output_capacity = v9x_shotxf_output_capacity(output_width, output_height);
        work_capacity = v9x_shotxf_work_capacity(output_width, output_height);
        shaped_allocation = GlobalAlloc(GMEM_FIXED, output_capacity);
        work_allocation = GlobalAlloc(GMEM_FIXED, work_capacity);
        if (shaped_allocation == 0 || work_allocation == 0) {
            native_error = ERROR_NOT_ENOUGH_MEMORY; goto cleanup;
        }
        shaped_status = v9x_shotxf_apply(image, file_bytes, &options,
                                         (v9x_u8 *)shaped_allocation, output_capacity,
                                         (v9x_u8 *)work_allocation, work_capacity,
                                         &output_bytes, &output_width,
                                         &output_height, &output_bits);
        if (shaped_status != V9X_SHOTXF_OK) {
            native_error = ERROR_INVALID_DATA; goto cleanup;
        }
        image = (unsigned char *)shaped_allocation;
        file_bytes = output_bytes;
        width = output_width;
        height = output_height;
    }

    file = CreateFileA(path, GENERIC_WRITE, 0, 0, CREATE_ALWAYS,
                       FILE_ATTRIBUTE_NORMAL, 0);
    if (file == INVALID_HANDLE_VALUE) { native_error = GetLastError(); goto cleanup; }
    if (!v9x_write_all(file, image, file_bytes, &native_error) ||
        !FlushFileBuffers(file)) {
        if (native_error == 0ul) native_error = GetLastError();
        goto cleanup;
    }
    CloseHandle(file);
    file = INVALID_HANDLE_VALUE;
    crc = v9x_crc32_begin();
    crc = v9x_crc32_update(crc, image, file_bytes);
    crc = v9x_crc32_end(crc);
    v9x_write_u32(conn->screen_response, width);
    v9x_write_u32(conn->screen_response + 4, height);
    v9x_write_u32(conn->screen_response + 8, source_bpp);
    v9x_write_u32(conn->screen_response + 12, file_bytes);
    v9x_write_u32(conn->screen_response + 16, crc);
    if (!v9x_append_string(conn->screen_response, sizeof(conn->screen_response),
                           &response_offset, path)) goto cleanup;
    success = 1;

cleanup:
    if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
    if (!success) (void)DeleteFileA(path);
    if (allocation != 0) (void)GlobalFree(allocation);
    if (shaped_allocation != 0) (void)GlobalFree(shaped_allocation);
    if (work_allocation != 0) (void)GlobalFree(work_allocation);
    (void)DeleteFileA(v9x_screen_capture);
    (void)DeleteFileA(v9x_screen_metadata);
    if (locked) LeaveCriticalSection(&conn->machine->screenshot_lock);
    if (!success && shaped_status == V9X_SHOTXF_BAD_OPTIONS) {
        return v9x_screen_error(conn, request_id, V9X_STATUS_INVALID_PAYLOAD,
                                ERROR_INVALID_PARAMETER,
                                "invalid screenshot options (unknown flag, "
                                "scale over 100 or region off screen)");
    }
    if (!success) {
        return v9x_screen_error(conn, request_id, V9X_STATUS_IO_FAILED,
                                native_error, "screenshot helper failed");
    }
    v9x_log_line("screenshot-complete");
    return v9x_send_frame(conn, V9X_MSG_SCREENSHOT_RESPONSE, request_id,
                          conn->screen_response, response_offset);
}

/* No strip for this long and the capture has failed. The time is per strip,
   not for the whole screen: on an 8-bit bus a full read-back takes many
   seconds, and a limit on the total would kill a capture that is working. */
#define V9X_STRIP_TIMEOUT 15000ul

/* Read exactly `length` bytes from the helper's pipe. */
static int v9x_strip_read(HANDLE pipe_handle, HANDLE process, unsigned char *data,
                          DWORD length, DWORD *native_error)
{
    DWORD last_tick = GetTickCount();
    DWORD available;
    DWORD received;
    int exited = 0;
    while (length != 0ul) {
        available = 0ul;
        if (!PeekNamedPipe(pipe_handle, 0, 0ul, 0, &available, 0)) {
            /* The helper closed its end: its exit code says why. */
            *native_error = GetLastError();
            if (WaitForSingleObject(process, 1000ul) == WAIT_OBJECT_0 &&
                GetExitCodeProcess(process, &available) && available != 0ul)
                *native_error = available;
            return 0;
        }
        if (available != 0ul) {
            if (available > length) available = length;
            if (!ReadFile(pipe_handle, data, available, &received, 0) ||
                received == 0ul) {
                *native_error = GetLastError();
                return 0;
            }
            data += received;
            length -= received;
            last_tick = GetTickCount();
            continue;
        }
        /* The helper may exit with its last bytes still in the pipe, so look
           once more after seeing it gone. */
        if (exited) {
            if (!GetExitCodeProcess(process, native_error) ||
                *native_error == 0ul) *native_error = ERROR_BROKEN_PIPE;
            return 0;
        }
        if (GetTickCount() - last_tick > V9X_STRIP_TIMEOUT) {
            *native_error = ERROR_TIMEOUT;
            return 0;
        }
        /* Waiting on the process, not Sleep, so its exit ends the wait. */
        if (WaitForSingleObject(process, 10ul) == WAIT_OBJECT_0) exited = 1;
    }
    return 1;
}

static int v9x_start_strip_helper(const unsigned char *options, HANDLE *pipe_handle,
                                  HANDLE *process_handle, DWORD *native_error)
{
    static const char digits[] = "0123456789ABCDEF";
    STARTUPINFOA startup;
    PROCESS_INFORMATION process;
    HANDLE write_local = 0;
    HANDLE write_child = 0;
    char command_line[96];
    unsigned long index;
    unsigned long at;
    BOOL created;

    for (index = 0ul; index < sizeof(startup); ++index)
        ((unsigned char *)&startup)[index] = 0u;
    for (at = 0ul; v9x_screen_helper[at] != '\0'; ++at)
        command_line[at] = v9x_screen_helper[at];
    command_line[at++] = ' ';
    command_line[at++] = '/';
    command_line[at++] = 'S';
    for (index = 0ul; index < V9X_SHOT_OPTIONS_SIZE; ++index) {
        command_line[at++] = digits[options[index] >> 4];
        command_line[at++] = digits[options[index] & 15u];
    }
    command_line[at] = '\0';

    /* As in execute.c: only the child's copy of the write end is inheritable. */
    if (!CreatePipe(pipe_handle, &write_local, 0, 16384ul)) {
        *native_error = GetLastError();
        *pipe_handle = 0;
        return 0;
    }
    if (!DuplicateHandle(GetCurrentProcess(), write_local, GetCurrentProcess(),
                         &write_child, 0ul, TRUE, DUPLICATE_SAME_ACCESS)) {
        *native_error = GetLastError();
        CloseHandle(write_local);
        return 0;
    }
    CloseHandle(write_local);
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdOutput = write_child;
    created = CreateProcessA(v9x_screen_helper, command_line, 0, 0, TRUE,
                             CREATE_NEW_PROCESS_GROUP, 0, 0, &startup, &process);
    if (!created) *native_error = GetLastError();
    CloseHandle(write_child);
    if (!created) return 0;
    CloseHandle(process.hThread);
    *process_handle = process.hProcess;
    return 1;
}

int v9x_stream_screenshot(V9xConnection *conn, unsigned long request_id,
                          const unsigned char *payload,
                          unsigned long length)
{
    V9xShotOptions options;
    v9x_u8 wire[V9X_SHOT_OPTIONS_SIZE];
    unsigned char size_bytes[4];
    HANDLE pipe_handle = 0;
    HANDLE process = 0;
    DWORD native_error = 0ul;
    DWORD strip_length;
    DWORD strips = 0ul;
    DWORD total = 0ul;
    DWORD crc = v9x_crc32_begin();
    int connected = 1;
    int success = 0;

    if (!v9x_shot_options_decode(payload, length, &options)) {
        return v9x_screen_error(conn, request_id, V9X_STATUS_INVALID_PAYLOAD,
                                ERROR_INVALID_PARAMETER,
                                "invalid screenshot options");
    }
    if (v9x_execution_any_active(conn->machine)) {
        return v9x_screen_error(conn, request_id, V9X_STATUS_BUSY, 0ul,
                                "execution active");
    }
    if (!v9x_desktop_ready()) {
        return v9x_screen_error(conn, request_id, V9X_STATUS_BUSY, 0ul,
                                "desktop not ready for screenshot");
    }
    v9x_shot_options_encode(&options, wire);
    EnterCriticalSection(&conn->machine->screenshot_lock);
    v9x_log_line("screenshot-stream-start");
    if (!v9x_start_strip_helper(wire, &pipe_handle, &process, &native_error))
        goto cleanup;
    /* Each message is a length and that many bytes, relayed as they are; a
       zero length introduces the 12-byte summary. The request is decoded by
       now, so its buffer holds the strips. */
    for (;;) {
        if (!v9x_strip_read(pipe_handle, process, size_bytes, 4ul, &native_error))
            goto cleanup;
        strip_length = v9x_read_u32(size_bytes);
        if (strip_length == 0ul) break;
        if (strip_length > V9X_MAX_PAYLOAD) {
            native_error = ERROR_INVALID_DATA;
            goto cleanup;
        }
        if (!v9x_strip_read(pipe_handle, process, conn->payload, strip_length,
                            &native_error)) goto cleanup;
        crc = v9x_crc32_update(crc, conn->payload, strip_length);
        if (!v9x_send_frame(conn, V9X_MSG_SCREENSHOT_STRIP, request_id,
                            conn->payload, strip_length)) {
            connected = 0;
            goto cleanup;
        }
        ++strips;
        total += strip_length;
    }
    if (!v9x_strip_read(pipe_handle, process, conn->screen_response, 12ul,
                        &native_error)) goto cleanup;
    v9x_write_u32(conn->screen_response + 12, strips);
    v9x_write_u32(conn->screen_response + 16, total);
    v9x_write_u32(conn->screen_response + 20, v9x_crc32_end(crc));
    success = 1;

cleanup:
    if (process != 0) {
        if (WaitForSingleObject(process, success ? 1000ul : 0ul) != WAIT_OBJECT_0) {
            (void)TerminateProcess(process, ERROR_TIMEOUT);
            (void)WaitForSingleObject(process, 1000ul);
        }
        CloseHandle(process);
    }
    if (pipe_handle != 0) CloseHandle(pipe_handle);
    LeaveCriticalSection(&conn->machine->screenshot_lock);
    if (!connected) return 0;
    if (!success) {
        v9x_log_line("screenshot-stream-failed");
        if (native_error == ERROR_INVALID_PARAMETER) {
            return v9x_screen_error(conn, request_id, V9X_STATUS_INVALID_PAYLOAD,
                                    native_error,
                                    "invalid screenshot options (unknown flag, "
                                    "scale over 100 or region off screen)");
        }
        return v9x_screen_error(conn, request_id, V9X_STATUS_IO_FAILED,
                                native_error, "screenshot helper failed");
    }
    v9x_log_line("screenshot-complete");
    return v9x_send_frame(conn, V9X_MSG_SCREENSHOT_COMPLETE, request_id,
                          conn->screen_response, 24ul);
}
