/* Hardware probes for the DOS agent: memory, I/O ports, the text screen, the
   BIOS keyboard buffer and reboot. They run between programs, while the agent
   is in the foreground.

   The command set, and the reboot sequence in v9x_dos_reboot(), follow Kevin
   Moonlight's COMrade (https://github.com/yyzkevin/COMrade, MIT licence), which
   does the same over a serial line; no code is copied from it.

   DOS/4GW maps the first megabyte one to one into the flat data segment, so a
   linear address below 1 MB is used directly as a pointer. The HMA is not:
   under EMM386 (VCPI) DOS/4GW pages, and linear 1 MB is its own memory or
   unmapped, so the HMA is reached through a DPMI physical mapping. */

#include <conio.h>
#include <dos.h>
#include <i86.h>
#include <process.h>
#include <stdio.h>
#include <string.h>

#include "dosagent.h"
#include "v9xremote/protocol.h"
#include "v9xremote/status.h"

#define V9X_DOS_HMA_BASE   0x100000ul
#define V9X_DOS_HMA_SIZE   0xFFF0ul
#define V9X_DOS_MEM_LIMIT  (V9X_DOS_HMA_BASE + V9X_DOS_HMA_SIZE)
#define V9X_DOS_MEM_CHUNK  32768ul
#define V9X_DOS_IO_MAX     4096ul

#define BDA(offset) ((volatile unsigned char *)(0x400ul + (offset)))
#define BDA16(offset) (*(volatile unsigned short *)(0x400ul + (offset)))

static unsigned long g_hma_linear;  /* 0 until mapped */

/* Linear address of the HMA via DPMI 0800h (physical address mapping), which
   DOS/4GW provides under raw, XMS and VCPI alike. 0 if it is refused. */
static unsigned long v9x_hma_linear(void)
{
    union REGS regs;
    if (g_hma_linear != 0ul) return g_hma_linear;
    memset(&regs, 0, sizeof(regs));
    regs.w.ax = 0x0800u;
    regs.w.bx = (unsigned short)(V9X_DOS_HMA_BASE >> 16);
    regs.w.cx = (unsigned short)(V9X_DOS_HMA_BASE & 0xFFFFul);
    regs.w.si = (unsigned short)(V9X_DOS_HMA_SIZE >> 16);
    regs.w.di = (unsigned short)(V9X_DOS_HMA_SIZE & 0xFFFFul);
    int386(0x31, &regs, &regs);
    if (regs.w.cflag) return 0ul;
    g_hma_linear = ((unsigned long)regs.w.bx << 16) | regs.w.cx;
    return g_hma_linear;
}

/* Set *pointer for [address, address + length) and return 1, or return 0
   when the range is empty, outside the first megabyte plus the HMA, or
   crosses the 1 MB line (the two halves are not contiguous in the agent's
   address space). Linear 0 is the interrupt vector table, so a null pointer
   is a real address here: success is the return value, not the pointer. */
static int v9x_mem_pointer(unsigned long address, unsigned long length,
                           unsigned char **pointer)
{
    unsigned long hma;
    if (length == 0ul || address >= V9X_DOS_MEM_LIMIT ||
        length > V9X_DOS_MEM_LIMIT - address) return 0;
    if (address < V9X_DOS_HMA_BASE) {
        if (length > V9X_DOS_HMA_BASE - address) return 0;
        *pointer = (unsigned char *)address;
        return 1;
    }
    hma = v9x_hma_linear();
    if (hma == 0ul) return 0;
    *pointer = (unsigned char *)(hma + (address - V9X_DOS_HMA_BASE));
    return 1;
}

static int v9x_mem_read(V9xDos *dos, unsigned long request_id,
                        const unsigned char *payload, unsigned long length)
{
    unsigned long count;
    unsigned char *source;
    if (length != 8ul) goto invalid;
    count = v9x_read_u32(payload + 4);
    if (count > V9X_DOS_MEM_CHUNK ||
        !v9x_mem_pointer(v9x_read_u32(payload), count, &source)) goto invalid;
    /* Copy first: Watt-32's send() refuses a buffer below linear 4096
       (EFAULT), which is the interrupt vector table and the BIOS data area. */
    memcpy(dos->file_buffer, source, count);
    return v9x_send_frame(dos, V9X_MSG_MEM_READ_RESPONSE, request_id,
                          dos->file_buffer, count);
invalid:
    return v9x_send_error(dos, request_id, V9X_STATUS_INVALID_PAYLOAD,
                          "invalid memory range");
}

static int v9x_mem_write(V9xDos *dos, unsigned long request_id,
                         const unsigned char *payload, unsigned long length)
{
    unsigned long count;
    unsigned char *target;
    if (length < 5ul) goto invalid;
    count = length - 4ul;
    if (!v9x_mem_pointer(v9x_read_u32(payload), count, &target)) goto invalid;
    memcpy(target, payload + 4, count);
    v9x_write_u32(dos->response, count);
    return v9x_send_frame(dos, V9X_MSG_MEM_WRITE_RESPONSE, request_id,
                          dos->response, 4ul);
invalid:
    return v9x_send_error(dos, request_id, V9X_STATUS_INVALID_PAYLOAD,
                          "invalid memory range");
}

/* Payload: u16 port, u8 width (1 or 2), u16 count, then for OUT count values.
   Repeated access to one port, as a data or status register is read. */
static int v9x_io(V9xDos *dos, unsigned long request_id, int out,
                  const unsigned char *payload, unsigned long length)
{
    unsigned short port;
    unsigned int width;
    unsigned long count;
    unsigned long index;
    unsigned char *values = dos->file_response;
    if (length < 5ul) goto invalid;
    port = v9x_read_u16(payload);
    width = payload[2];
    count = v9x_read_u16(payload + 3);
    if ((width != 1u && width != 2u) || count == 0ul || count > V9X_DOS_IO_MAX ||
        length != 5ul + (out ? count * width : 0ul)) goto invalid;
    for (index = 0ul; index < count; ++index) {
        if (out) {
            const unsigned char *value = payload + 5ul + index * width;
            if (width == 1u) outp(port, value[0]);
            else outpw(port, v9x_read_u16(value));
        } else if (width == 1u) {
            values[index] = (unsigned char)inp(port);
        } else {
            v9x_write_u16(values + index * 2ul, (unsigned short)inpw(port));
        }
    }
    if (out) {
        v9x_write_u32(dos->response, count);
        return v9x_send_frame(dos, V9X_MSG_IO_OUT_RESPONSE, request_id,
                              dos->response, 4ul);
    }
    return v9x_send_frame(dos, V9X_MSG_IO_IN_RESPONSE, request_id, values,
                          count * width);
invalid:
    return v9x_send_error(dos, request_id, V9X_STATUS_INVALID_PAYLOAD,
                          "invalid port request");
}

/* Response: u8 mode, u8 columns, u8 rows, u8 cursor column, u8 cursor row,
   u8 page, then columns x rows character/attribute pairs. The XT BIOS does not
   keep the row count (40:84h), so 25 is assumed when it reads 0. */
static int v9x_screen(V9xDos *dos, unsigned long request_id)
{
    unsigned char mode = *BDA(0x49);
    unsigned char columns = *BDA(0x4A);
    unsigned char rows = (unsigned char)(*BDA(0x84) + 1u);
    unsigned char page = *BDA(0x62);
    unsigned long base = (mode == 7u) ? 0xB0000ul : 0xB8000ul;
    unsigned long size;
    unsigned char *out = dos->file_response;
    if (rows < 2u || rows > 60u) rows = 25u;
    if (columns == 0u || columns > 132u) columns = 80u;
    size = (unsigned long)columns * rows * 2ul;
    out[0] = mode;
    out[1] = columns;
    out[2] = rows;
    out[3] = *BDA(0x50 + page * 2u);
    out[4] = *BDA(0x51 + page * 2u);
    out[5] = page;
    memcpy(out + 6, (const void *)(base + BDA16(0x4E)), size);
    return v9x_send_frame(dos, V9X_MSG_SCREEN_RESPONSE, request_id, out,
                          6ul + size);
}

/* Payload: u16 words (scan code high, character low) appended to the BIOS
   keyboard buffer, as INT 16h would return them. Stops when the buffer fills. */
static int v9x_keys(V9xDos *dos, unsigned long request_id,
                    const unsigned char *payload, unsigned long length)
{
    unsigned short start = BDA16(0x80);
    unsigned short end = BDA16(0x82);
    unsigned long index;
    unsigned long stuffed = 0ul;
    if (length == 0ul || (length & 1ul) != 0ul) {
        return v9x_send_error(dos, request_id, V9X_STATUS_INVALID_PAYLOAD,
                              "invalid key list");
    }
    if (start == 0u || end <= start) {  /* the 1981 BIOS leaves these unset */
        start = 0x1Eu;
        end = 0x3Eu;
    }
    for (index = 0ul; index < length; index += 2ul) {
        unsigned short tail;
        unsigned short next;
        _disable();
        tail = BDA16(0x1C);
        next = (unsigned short)(tail + 2u);
        if (next >= end) next = start;
        if (next == BDA16(0x1A)) {
            _enable();
            break;
        }
        *(volatile unsigned short *)(0x400ul + tail) = v9x_read_u16(payload + index);
        BDA16(0x1C) = next;
        _enable();
        ++stuffed;
    }
    /* The keys are for the next program: stop the agent's own Esc check
       from reading them until the buffer has been emptied. */
    if (stuffed != 0ul) dos->keys_pending = 1;
    v9x_write_u32(dos->response, stuffed);
    return v9x_send_frame(dos, V9X_MSG_KEYS_RESPONSE, request_id,
                          dos->response, 4ul);
}

/* The reset vector is real-mode code, so the restart runs as a small real-mode
   .COM child, with the steps of COMrade's do_reboot(). 1234h at 40:72h makes
   it a warm start; FEh to port 64h pulses an AT keyboard controller's reset
   line (an XT has none); the far jump to FFFF:0000 restarts the BIOS either
   way. */
/* Write REBOOT.COM before the reply, so a full or read-only disk is reported
   to the host instead of a success that never happens. */
static int v9x_dos_write_reboot(int warm)
{
    unsigned char code[] = {
        0xB8, 0x40, 0x00,                   /* mov ax, 0040h          */
        0x8E, 0xD8,                         /* mov ds, ax             */
        0xC7, 0x06, 0x72, 0x00, 0x00, 0x00, /* mov word [0072h], flag */
        0xB0, 0xFE,                         /* mov al, 0FEh           */
        0xE6, 0x64,                         /* out 64h, al            */
        0xEA, 0x00, 0x00, 0xFF, 0xFF        /* jmp far FFFF:0000      */
    };
    FILE *file;
    int ok;
    if (warm) {
        code[9] = 0x34u;
        code[10] = 0x12u;
    }
    file = fopen(V9X_DOS_REBOOT_COM, "wb");
    if (file == 0) return 0;
    ok = fwrite(code, sizeof(code), 1u, file) == 1u;
    if (fclose(file) != 0) ok = 0;
    if (!ok) (void)remove(V9X_DOS_REBOOT_COM);
    return ok;
}

/* Run REBOOT.COM (written by the REBOOT_DOS request). Returns only if the
   spawn failed, which the host can no longer be told about: it is logged
   and the agent listens again. */
void v9x_dos_reboot(void)
{
    (void)spawnl(P_WAIT, V9X_DOS_REBOOT_COM, V9X_DOS_REBOOT_COM, (char *)0);
    (void)remove(V9X_DOS_REBOOT_COM);
}

int v9x_is_hw_message(unsigned short type)
{
    return type >= V9X_MSG_MEM_READ_REQUEST && type <= V9X_MSG_REBOOT_DOS_REQUEST;
}

int v9x_handle_hw_message(V9xDos *dos, unsigned short type,
                          unsigned long request_id,
                          const unsigned char *payload, unsigned long length)
{
    switch (type) {
    case V9X_MSG_MEM_READ_REQUEST:
        return v9x_mem_read(dos, request_id, payload, length);
    case V9X_MSG_MEM_WRITE_REQUEST:
        return v9x_mem_write(dos, request_id, payload, length);
    case V9X_MSG_IO_IN_REQUEST:
        return v9x_io(dos, request_id, 0, payload, length);
    case V9X_MSG_IO_OUT_REQUEST:
        return v9x_io(dos, request_id, 1, payload, length);
    case V9X_MSG_SCREEN_REQUEST:
        if (length != 0ul) break;
        return v9x_screen(dos, request_id);
    case V9X_MSG_KEYS_REQUEST:
        return v9x_keys(dos, request_id, payload, length);
    case V9X_MSG_REBOOT_DOS_REQUEST:
        if (length != 1ul || payload[0] > 1u) break;
        if (!v9x_dos_write_reboot(payload[0] != 0u)) {
            return v9x_send_error(dos, request_id, V9X_STATUS_INTERNAL_ERROR,
                                  "cannot write REBOOT.COM");
        }
        dos->reboot = payload[0] ? 2 : 1;
        return v9x_send_frame(dos, V9X_MSG_REBOOT_DOS_RESPONSE, request_id,
                              0, 0ul);
    }
    return v9x_send_error(dos, request_id, V9X_STATUS_INVALID_PAYLOAD,
                          "invalid probe request");
}
