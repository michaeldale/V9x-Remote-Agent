#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "v9xremote/shotxf.h"

#define V9X_SCREEN_MAX_BYTES 16777216ul

static const char v9x_capture_path[] = "C:\\V9XREMOTE\\TEMP\\CAPTURE.$$$";
static const char v9x_metadata_path[] = "C:\\V9XREMOTE\\TEMP\\CAPTURE.DAT";

static void v9x_zero(void *target, unsigned long length)
{
    unsigned char *bytes = (unsigned char *)target;
    unsigned long index;
    for (index = 0ul; index < length; ++index) bytes[index] = 0u;
}

static void v9x_put_u32(unsigned char *target, DWORD value)
{
    target[0] = (unsigned char)(value & 0xfful);
    target[1] = (unsigned char)((value >> 8) & 0xfful);
    target[2] = (unsigned char)((value >> 16) & 0xfful);
    target[3] = (unsigned char)((value >> 24) & 0xfful);
}

static int v9x_write_all(HANDLE file, const unsigned char *data, DWORD length)
{
    DWORD offset = 0ul;
    DWORD written;
    while (offset < length) {
        if (!WriteFile(file, data + offset, length - offset, &written, 0) ||
            written == 0ul) return 0;
        offset += written;
    }
    return 1;
}

static DWORD v9x_capture(void)
{
    HDC screen = 0;
    HDC memory = 0;
    HBITMAP bitmap = 0;
    HGDIOBJ old_object = 0;
    BITMAPINFO info;
    unsigned char bitmap_header[14];
    unsigned char dib_header[40];
    unsigned char metadata[20];
    unsigned char *pixels = 0;
    HGLOBAL allocation = 0;
    HANDLE file = INVALID_HANDLE_VALUE;
    DWORD width;
    DWORD height;
    DWORD stable_width;
    DWORD stable_height;
    DWORD source_bpp;
    DWORD row_bytes;
    DWORD image_bytes;
    DWORD file_bytes;
    DWORD result = ERROR_GEN_FAILURE;

    (void)DeleteFileA(v9x_capture_path);
    (void)DeleteFileA(v9x_metadata_path);
    width = (DWORD)GetSystemMetrics(SM_CXSCREEN);
    height = (DWORD)GetSystemMetrics(SM_CYSCREEN);
    Sleep(250ul);
    stable_width = (DWORD)GetSystemMetrics(SM_CXSCREEN);
    stable_height = (DWORD)GetSystemMetrics(SM_CYSCREEN);
    if (width != stable_width || height != stable_height) return ERROR_RETRY;
    if (width == 0ul || height == 0ul || width > 4096ul || height > 4096ul ||
        width > (0xfffffffful - 3ul) / 3ul) return ERROR_INVALID_DATA;
    row_bytes = (width * 3ul + 3ul) & ~3ul;
    if (height > V9X_SCREEN_MAX_BYTES / row_bytes) return ERROR_NOT_ENOUGH_MEMORY;
    image_bytes = row_bytes * height;
    file_bytes = 54ul + image_bytes;

    screen = GetDC(0);
    if (screen == 0) { result = GetLastError(); goto cleanup; }
    source_bpp = (DWORD)(GetDeviceCaps(screen, BITSPIXEL) *
                         GetDeviceCaps(screen, PLANES));
    memory = CreateCompatibleDC(screen);
    if (memory == 0) { result = GetLastError(); goto cleanup; }
    bitmap = CreateCompatibleBitmap(screen, (int)width, (int)height);
    if (bitmap == 0) { result = GetLastError(); goto cleanup; }
    old_object = SelectObject(memory, bitmap);
    if (old_object == 0 || old_object == HGDI_ERROR) {
        result = GetLastError(); goto cleanup;
    }
    if (!BitBlt(memory, 0, 0, (int)width, (int)height,
                screen, 0, 0, SRCCOPY)) {
        result = GetLastError(); goto cleanup;
    }
    (void)SelectObject(memory, old_object);
    old_object = 0;
    v9x_zero(&info, sizeof(info));
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = (LONG)width;
    info.bmiHeader.biHeight = (LONG)height;
    info.bmiHeader.biPlanes = 1u;
    info.bmiHeader.biBitCount = 24u;
    info.bmiHeader.biCompression = BI_RGB;
    info.bmiHeader.biSizeImage = image_bytes;
    allocation = GlobalAlloc(GMEM_FIXED, image_bytes);
    if (allocation == 0) { result = ERROR_NOT_ENOUGH_MEMORY; goto cleanup; }
    pixels = (unsigned char *)allocation;
    if (GetDIBits(screen, bitmap, 0u, (UINT)height, pixels, &info,
                  DIB_RGB_COLORS) != (int)height) {
        result = GetLastError(); goto cleanup;
    }

    v9x_zero(bitmap_header, sizeof(bitmap_header));
    bitmap_header[0] = 'B'; bitmap_header[1] = 'M';
    v9x_put_u32(bitmap_header + 2, file_bytes);
    v9x_put_u32(bitmap_header + 10, 54ul);
    v9x_zero(dib_header, sizeof(dib_header));
    v9x_put_u32(dib_header, 40ul);
    v9x_put_u32(dib_header + 4, width);
    v9x_put_u32(dib_header + 8, height);
    dib_header[12] = 1u;
    dib_header[14] = 24u;
    v9x_put_u32(dib_header + 20, image_bytes);
    file = CreateFileA(v9x_capture_path, GENERIC_WRITE, 0, 0, CREATE_ALWAYS,
                       FILE_ATTRIBUTE_NORMAL, 0);
    if (file == INVALID_HANDLE_VALUE) { result = GetLastError(); goto cleanup; }
    if (!v9x_write_all(file, bitmap_header, sizeof(bitmap_header)) ||
        !v9x_write_all(file, dib_header, sizeof(dib_header)) ||
        !v9x_write_all(file, pixels, image_bytes) || !FlushFileBuffers(file)) {
        result = GetLastError(); goto cleanup;
    }
    CloseHandle(file);
    file = INVALID_HANDLE_VALUE;

    v9x_put_u32(metadata, 0x31533956ul); /* V9S1 */
    v9x_put_u32(metadata + 4, width);
    v9x_put_u32(metadata + 8, height);
    v9x_put_u32(metadata + 12, source_bpp);
    v9x_put_u32(metadata + 16, file_bytes);
    file = CreateFileA(v9x_metadata_path, GENERIC_WRITE, 0, 0, CREATE_ALWAYS,
                       FILE_ATTRIBUTE_NORMAL, 0);
    if (file == INVALID_HANDLE_VALUE) { result = GetLastError(); goto cleanup; }
    if (!v9x_write_all(file, metadata, sizeof(metadata)) ||
        !FlushFileBuffers(file)) {
        result = GetLastError(); goto cleanup;
    }
    result = 0ul;

cleanup:
    if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
    if (allocation != 0) (void)GlobalFree(allocation);
    if (old_object != 0 && memory != 0) (void)SelectObject(memory, old_object);
    if (bitmap != 0) (void)DeleteObject(bitmap);
    if (memory != 0) (void)DeleteDC(memory);
    if (screen != 0) (void)ReleaseDC(0, screen);
    if (result != 0ul) {
        (void)DeleteFileA(v9x_capture_path);
        (void)DeleteFileA(v9x_metadata_path);
    }
    return result;
}

/* Red, green and blue masks of a 16-bit screen, or 0 when it is not one. A
   DIB section with the screen's own layout copies without conversion, about
   half the time of a 24-bit one on a slow display. */
static int v9x_screen_masks(HDC screen, DWORD *masks)
{
    struct { BITMAPINFOHEADER header; DWORD colours[256]; } info;
    HBITMAP bitmap;
    int good;
    if (GetDeviceCaps(screen, BITSPIXEL) * GetDeviceCaps(screen, PLANES) != 16 &&
        GetDeviceCaps(screen, BITSPIXEL) * GetDeviceCaps(screen, PLANES) != 15) return 0;
    bitmap = CreateCompatibleBitmap(screen, 1, 1);
    if (bitmap == 0) return 0;
    v9x_zero(&info, sizeof(info));
    info.header.biSize = sizeof(BITMAPINFOHEADER);
    /* The first call fills in the format, the second its masks. */
    good = GetDIBits(screen, bitmap, 0u, 1u, 0, (BITMAPINFO *)&info, DIB_RGB_COLORS) != 0 &&
           info.header.biBitCount == 16u;
    if (good && info.header.biCompression == BI_BITFIELDS) {
        good = GetDIBits(screen, bitmap, 0u, 1u, 0, (BITMAPINFO *)&info,
                         DIB_RGB_COLORS) != 0;
        masks[0] = info.colours[0];
        masks[1] = info.colours[1];
        masks[2] = info.colours[2];
    } else {
        masks[0] = 0x7C00ul;
        masks[1] = 0x03E0ul;
        masks[2] = 0x001Ful;
    }
    (void)DeleteObject(bitmap);
    if (!good || masks[2] != 0x001Ful) return 0;
    return (masks[0] == 0xF800ul && masks[1] == 0x07E0ul) ||
           (masks[0] == 0x7C00ul && masks[1] == 0x03E0ul);
}

/* Widened as GetDIBits does it, by repeating the lowest bit, so a capture has
   the same colours whichever way it was taken. */
static unsigned char v9x_widen(DWORD value, unsigned int bits)
{
    DWORD fill = (value & 1ul) != 0ul ? (1ul << bits) - 1ul : 0ul;
    return (unsigned char)((value << bits) | fill);
}

/* A 16-bit row to B, G, R bytes. */
static void v9x_widen_row(const unsigned short *from, unsigned char *to,
                          DWORD width, int six_green)
{
    DWORD last = 0xfffffffful;
    unsigned char blue = 0u;
    unsigned char green = 0u;
    unsigned char red = 0u;
    while (width-- != 0ul) {
        DWORD value = *from++;
        if (value != last) {
            last = value;
            blue = v9x_widen(value & 31ul, 3u);
            if (six_green) {
                green = v9x_widen((value >> 5) & 63ul, 2u);
                value >>= 1;
            } else {
                green = v9x_widen((value >> 5) & 31ul, 3u);
            }
            red = v9x_widen((value >> 10) & 31ul, 3u);
        }
        *to++ = blue;
        *to++ = green;
        *to++ = red;
    }
}

static int v9x_hex_value(char digit)
{
    if (digit >= '0' && digit <= '9') return digit - '0';
    if (digit >= 'A' && digit <= 'F') return digit - 'A' + 10;
    return -1;
}

/* Capture to the standard output in strips (see v9x_stream_screenshot): per
   strip a u32 length, u32 first row, u32 rows and a BMP; then a zero length
   and u32 width, height and screen bits per pixel. Rows are read a strip at a
   time into one small buffer, so nothing the size of the screen is held. */
static DWORD v9x_stream(const char *hex)
{
    HANDLE pipe_handle = GetStdHandle(STD_OUTPUT_HANDLE);
    V9xShotOptions options;
    v9x_u8 wire[V9X_SHOT_OPTIONS_SIZE];
    struct { BITMAPINFOHEADER header; DWORD masks[3]; } info;
    unsigned char head[16];
    HDC screen = 0;
    HDC memory = 0;
    HBITMAP bitmap = 0;
    HGDIOBJ old_object = 0;
    HGLOBAL allocation = 0;
    void *bits16 = 0;
    v9x_u8 *pixels;
    v9x_u8 *output;
    v9x_u8 *work;
    v9x_u32 x, y, width, height, out_width, out_height;
    v9x_u32 first, rows, per_strip, source_first, source_rows, most_rows;
    v9x_u32 out_capacity, work_capacity, bytes, out_bits;
    DWORD stride24;
    DWORD stride16;
    DWORD screen_width;
    DWORD screen_height;
    DWORD source_bpp;
    DWORD result = ERROR_GEN_FAILURE;
    unsigned long index;
    int direct16;

    for (index = 0ul; index < V9X_SHOT_OPTIONS_SIZE; ++index) {
        int high = v9x_hex_value(hex[index * 2ul]);
        int low = high < 0 ? -1 : v9x_hex_value(hex[index * 2ul + 1ul]);
        if (low < 0) return ERROR_INVALID_PARAMETER;
        wire[index] = (v9x_u8)(high * 16 + low);
    }
    (void)v9x_shot_options_decode(wire, V9X_SHOT_OPTIONS_SIZE, &options);
    screen_width = (DWORD)GetSystemMetrics(SM_CXSCREEN);
    screen_height = (DWORD)GetSystemMetrics(SM_CYSCREEN);
    if (v9x_shotxf_plan(&options, screen_width, screen_height, &x, &y,
                        &width, &height, &out_width, &out_height) !=
        V9X_SHOTXF_OK) return ERROR_INVALID_PARAMETER;
    per_strip = v9x_shotxf_strip_rows(out_width, options.scale_percent);
    /* No strip covers more than its share of the region, rounded up twice. */
    most_rows = (per_strip * height) / out_height + 2ul;
    stride24 = (width * 3ul + 3ul) & ~3ul;
    stride16 = (width * 2ul + 3ul) & ~3ul;
    out_capacity = v9x_shotxf_output_capacity(out_width, per_strip);
    work_capacity = v9x_shotxf_work_capacity(out_width, per_strip);
    allocation = GlobalAlloc(GMEM_FIXED, stride24 * most_rows + out_capacity +
                                         work_capacity);
    if (allocation == 0) return ERROR_NOT_ENOUGH_MEMORY;
    pixels = (v9x_u8 *)allocation;
    output = pixels + stride24 * most_rows;
    work = output + out_capacity;

    screen = GetDC(0);
    if (screen == 0) { result = GetLastError(); goto cleanup; }
    source_bpp = (DWORD)(GetDeviceCaps(screen, BITSPIXEL) *
                         GetDeviceCaps(screen, PLANES));
    memory = CreateCompatibleDC(screen);
    if (memory == 0) { result = GetLastError(); goto cleanup; }
    v9x_zero(&info, sizeof(info));
    direct16 = v9x_screen_masks(screen, info.masks);
    info.header.biSize = sizeof(BITMAPINFOHEADER);
    info.header.biWidth = (LONG)width;
    info.header.biPlanes = 1u;
    if (direct16) {
        info.header.biHeight = (LONG)most_rows;
        info.header.biBitCount = 16u;
        info.header.biCompression = BI_BITFIELDS;
        bitmap = CreateDIBSection(screen, (BITMAPINFO *)&info, DIB_RGB_COLORS,
                                  &bits16, 0, 0ul);
        if (bitmap == 0 || bits16 == 0) direct16 = 0;
    }
    if (!direct16) {
        if (bitmap != 0) (void)DeleteObject(bitmap);
        bitmap = CreateCompatibleBitmap(screen, (int)width, (int)most_rows);
        info.header.biBitCount = 24u;
        info.header.biCompression = BI_RGB;
    }
    if (bitmap == 0) { result = GetLastError(); goto cleanup; }

    for (first = 0ul; first < out_height; first += rows) {
        rows = out_height - first;
        if (rows > per_strip) rows = per_strip;
        v9x_shotxf_strip_source(height, out_height, first, rows,
                                &source_first, &source_rows);
        if (source_rows > most_rows) { result = ERROR_INVALID_DATA; goto cleanup; }
        old_object = SelectObject(memory, bitmap);
        if (old_object == 0 || old_object == HGDI_ERROR) {
            result = GetLastError(); goto cleanup;
        }
        /* At the bottom of the bitmap, which is where its rows start. */
        if (!BitBlt(memory, 0, (int)(most_rows - source_rows), (int)width,
                    (int)source_rows, screen, (int)x, (int)(y + source_first),
                    SRCCOPY)) {
            result = GetLastError(); goto cleanup;
        }
        (void)GdiFlush();
        (void)SelectObject(memory, old_object);
        old_object = 0;
        if (direct16) {
            for (index = 0ul; index < source_rows; ++index) {
                v9x_widen_row((const unsigned short *)((const unsigned char *)bits16 +
                                                       index * stride16),
                              pixels + index * stride24, width,
                              info.masks[1] == 0x07E0ul);
            }
        } else {
            info.header.biHeight = (LONG)source_rows;
            if (GetDIBits(screen, bitmap, 0u, (UINT)source_rows, pixels,
                          (BITMAPINFO *)&info, DIB_RGB_COLORS) != (int)source_rows) {
                result = GetLastError(); goto cleanup;
            }
        }
        if (v9x_shotxf_strip(pixels, source_first, source_rows, width, height,
                             out_width, out_height, first, rows, options.flags,
                             output, out_capacity, work, work_capacity,
                             &bytes, &out_bits) != V9X_SHOTXF_OK) {
            result = ERROR_INVALID_DATA; goto cleanup;
        }
        v9x_put_u32(head, bytes + 8ul);
        v9x_put_u32(head + 4, first);
        v9x_put_u32(head + 8, rows);
        if (!v9x_write_all(pipe_handle, head, 12ul) ||
            !v9x_write_all(pipe_handle, output, bytes)) {
            result = GetLastError(); goto cleanup;
        }
    }
    if ((DWORD)GetSystemMetrics(SM_CXSCREEN) != screen_width ||
        (DWORD)GetSystemMetrics(SM_CYSCREEN) != screen_height) {
        result = ERROR_RETRY; goto cleanup;  /* the mode changed on the way */
    }
    v9x_put_u32(head, 0ul);
    v9x_put_u32(head + 4, out_width);
    v9x_put_u32(head + 8, out_height);
    v9x_put_u32(head + 12, source_bpp);
    result = v9x_write_all(pipe_handle, head, 16ul) ? 0ul : GetLastError();

cleanup:
    if (old_object != 0 && old_object != HGDI_ERROR && memory != 0)
        (void)SelectObject(memory, old_object);
    if (bitmap != 0) (void)DeleteObject(bitmap);
    if (memory != 0) (void)DeleteDC(memory);
    if (screen != 0) (void)ReleaseDC(0, screen);
    (void)GlobalFree(allocation);
    return result;
}

void WINAPI V9xScreenshotEntry(void)
{
    const char *argument;
    (void)SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX |
                       SEM_NOOPENFILEERRORBOX);
    /* "/S" and the options in hex, as the agent writes them; no argument is the
       older capture to a file. */
    argument = GetCommandLineA();
    while (*argument != '\0' && !(argument[0] == ' ' && argument[1] == '/' &&
                                  argument[2] == 'S')) ++argument;
    ExitProcess(*argument != '\0' ? v9x_stream(argument + 3) : v9x_capture());
}
