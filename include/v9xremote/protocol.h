#ifndef V9XREMOTE_PROTOCOL_H
#define V9XREMOTE_PROTOCOL_H

#define V9X_PROTOCOL_MAGIC_0 'V'
#define V9X_PROTOCOL_MAGIC_1 '9'
#define V9X_PROTOCOL_MAGIC_2 'X'
#define V9X_PROTOCOL_MAGIC_3 'R'
#define V9X_PROTOCOL_VERSION 0x0100u
#define V9X_HEADER_SIZE 24u
#define V9X_MAX_PAYLOAD 65536ul
#define V9X_DEFAULT_PORT 9869u

#define V9X_MSG_HELLO_REQUEST  0x0001u
#define V9X_MSG_HELLO_RESPONSE 0x8001u
#define V9X_MSG_PING_REQUEST   0x0002u
#define V9X_MSG_PING_RESPONSE  0x8002u
#define V9X_MSG_EXEC_REQUEST   0x0010u
#define V9X_MSG_EXEC_ACCEPTED  0x8010u
#define V9X_MSG_EXEC_STDOUT    0x9010u
#define V9X_MSG_EXEC_STDERR    0x9011u
#define V9X_MSG_EXEC_COMPLETE  0x8011u
#define V9X_MSG_CANCEL_REQUEST 0x0011u
#define V9X_MSG_CANCEL_RESPONSE 0x8012u
#define V9X_MSG_FILE_STAT_REQUEST    0x0020u
#define V9X_MSG_FILE_STAT_RESPONSE   0x8020u
#define V9X_MSG_FILE_LIST_REQUEST    0x0021u
#define V9X_MSG_FILE_LIST_RESPONSE   0x8021u
#define V9X_MSG_FILE_MKDIR_REQUEST   0x0022u
#define V9X_MSG_FILE_MKDIR_RESPONSE  0x8022u
#define V9X_MSG_FILE_OPEN_WRITE      0x0023u
#define V9X_MSG_FILE_WRITE_READY     0x8023u
#define V9X_MSG_FILE_WRITE_CHUNK     0x0024u
#define V9X_MSG_FILE_WRITE_ACK       0x8024u
#define V9X_MSG_FILE_COMMIT          0x0025u
#define V9X_MSG_FILE_WRITE_COMPLETE  0x8025u
#define V9X_MSG_FILE_OPEN_READ       0x0026u
#define V9X_MSG_FILE_READ_CHUNK      0x9026u
#define V9X_MSG_FILE_READ_COMPLETE   0x8026u
#define V9X_MSG_DOWNLOAD_REQUEST     0x0027u
#define V9X_MSG_DOWNLOAD_PROGRESS    0x9027u
#define V9X_MSG_DOWNLOAD_COMPLETE    0x8027u
/* File tools (V9X_CAP_FILE_TOOLS, agent 0.13.0+). */
#define V9X_MSG_FILE_DELETE_REQUEST  0x0028u
#define V9X_MSG_FILE_DELETE_RESPONSE 0x8028u
#define V9X_MSG_FILE_HASH_REQUEST    0x0029u
#define V9X_MSG_FILE_HASH_RESPONSE   0x8029u
#define V9X_MSG_FILE_READ_TEXT_REQUEST  0x002Au
#define V9X_MSG_FILE_READ_TEXT_RESPONSE 0x802Au
/* FILE_FIND and FILE_RENAME (0.21.0+). The capability word is full, so hosts
   send them and take UNSUPPORTED_OPERATION as "agent too old". */
#define V9X_MSG_FILE_FIND_REQUEST    0x002Bu
#define V9X_MSG_FILE_FIND_RESPONSE   0x802Bu
#define V9X_FIND_MORE        0x00000001ul  /* ask again with a larger skip */
#define V9X_MSG_FILE_RENAME_REQUEST  0x002Cu
#define V9X_MSG_FILE_RENAME_RESPONSE 0x802Cu
#define V9X_RENAME_REPLACE   0x00000001ul  /* an existing file may be replaced */
#define V9X_DELETE_RECURSIVE 0x00000001ul
#define V9X_DELETE_FORCE     0x00000002ul  /* clear read-only/hidden/system first */
/* Processes (V9X_CAP_PROCESS) and registry (V9X_CAP_REGISTRY), 0.13.0+. */
#define V9X_MSG_PROCESS_LIST_REQUEST  0x0080u
#define V9X_MSG_PROCESS_LIST_RESPONSE 0x8080u
#define V9X_MSG_PROCESS_KILL_REQUEST  0x0081u
#define V9X_MSG_PROCESS_KILL_RESPONSE 0x8081u
#define V9X_MSG_PROCESS_WAIT_REQUEST 0x0082u
#define V9X_MSG_PROCESS_WAIT_RESPONSE 0x8082u
/* Exit code of a detached EXEC child (0.21.0+, detected like FILE_FIND). */
#define V9X_MSG_PROCESS_EXIT_REQUEST  0x0083u
#define V9X_MSG_PROCESS_EXIT_RESPONSE 0x8083u
#define V9X_EXIT_UNKNOWN 0ul  /* not a detached child this agent remembers */
#define V9X_EXIT_RUNNING 1ul
#define V9X_EXIT_EXITED  2ul
#define V9X_PROCESS_AGENT_JOB 0x00000001ul  /* started by an EXEC request */
#define V9X_PROCESS_AGENT     0x00000002ul  /* the agent itself */
/* Top-level windows (V9X_CAP_WINDOWS, 0.13.0+). */
#define V9X_MSG_WINDOW_LIST_REQUEST  0x0062u
#define V9X_MSG_WINDOW_LIST_RESPONSE 0x8062u
#define V9X_WINDOW_FOREGROUND 0x00000001ul
#define V9X_WINDOW_MINIMIZED  0x00000002ul
/* One window's own text and its child controls' text (V9X_CAP_WINDOW_TOOLS,
   0.16.0+): what a fault or message box says, read without a screenshot. */
#define V9X_MSG_WINDOW_TEXT_REQUEST  0x0063u
#define V9X_MSG_WINDOW_TEXT_RESPONSE 0x8063u
#define V9X_WINDOW_CHILD_VISIBLE 0x00000001ul
#define V9X_WINDOW_TEXT_MAX 4095ul
/* Ask a top-level window to close (WM_CLOSE posted, so a hung program does
   not hang the agent). Refuses the desktop, the taskbar and the agent's own
   windows. */
#define V9X_MSG_WINDOW_CLOSE_REQUEST  0x0064u
#define V9X_MSG_WINDOW_CLOSE_RESPONSE 0x8064u
/* Bounded guest-side desktop wait, optionally cancelling a Win9x logon. */
#define V9X_MSG_DESKTOP_WAIT_REQUEST  0x0065u
#define V9X_MSG_DESKTOP_WAIT_RESPONSE 0x8065u
#define V9X_DESKTOP_DISMISS_LOGON 0x00000001ul
#define V9X_DESKTOP_READY         0x00000001ul
#define V9X_DESKTOP_LOGON_DISMISSED 0x00000002ul
#define V9X_MSG_REG_QUERY_REQUEST  0x0090u
#define V9X_MSG_REG_QUERY_RESPONSE 0x8090u
#define V9X_MSG_REG_WRITE_REQUEST 0x0091u
#define V9X_MSG_REG_WRITE_RESPONSE 0x8091u
#define V9X_REG_SET_STRING 1ul
#define V9X_REG_SET_DWORD 2ul
#define V9X_REG_DELETE_VALUE 3ul
#define V9X_REG_TRUNCATED 0x00000001ul
/* A line for the tester's activity log, EVENTS.LOG (V9X_CAP_EVENT_LOG,
   0.15.0+): "attempting driver test 12", "rebooting to try VBE". */
#define V9X_MSG_EVENT_NOTE_REQUEST  0x00A0u
#define V9X_MSG_EVENT_NOTE_RESPONSE 0x80A0u
#define V9X_EVENT_NOTE_MAX 200ul
/* DOS agent probes (0.20.0+, DOS build only; the Win9x and NT agents answer
   UNSUPPORTED_OPERATION). 0x00B0-0x00BF is reserved for them. */
#define V9X_MSG_MEM_READ_REQUEST    0x00B0u
#define V9X_MSG_MEM_READ_RESPONSE   0x80B0u
#define V9X_MSG_MEM_WRITE_REQUEST   0x00B1u
#define V9X_MSG_MEM_WRITE_RESPONSE  0x80B1u
#define V9X_MSG_IO_IN_REQUEST       0x00B2u
#define V9X_MSG_IO_IN_RESPONSE      0x80B2u
#define V9X_MSG_IO_OUT_REQUEST      0x00B3u
#define V9X_MSG_IO_OUT_RESPONSE     0x80B3u
#define V9X_MSG_SCREEN_REQUEST      0x00B4u
#define V9X_MSG_SCREEN_RESPONSE     0x80B4u
#define V9X_MSG_KEYS_REQUEST        0x00B5u
#define V9X_MSG_KEYS_RESPONSE       0x80B5u
#define V9X_MSG_REBOOT_DOS_REQUEST  0x00B6u
#define V9X_MSG_REBOOT_DOS_RESPONSE 0x80B6u
#define V9X_MSG_INFO_REQUEST   0x0030u
#define V9X_MSG_INFO_RESPONSE  0x8030u
#define V9X_MSG_REBOOT_REQUEST   0x0040u
#define V9X_MSG_REBOOT_ACCEPTED  0x8040u
#define V9X_MSG_SHUTDOWN_REQUEST 0x0041u
#define V9X_MSG_SHUTDOWN_ACCEPTED 0x8041u
#define V9X_MSG_UPDATE_REQUEST   0x0042u
#define V9X_MSG_UPDATE_ACCEPTED  0x8042u
#define V9X_MSG_RESET_REQUEST    0x0043u
#define V9X_MSG_RESET_ACCEPTED   0x8043u
#define V9X_MSG_SCREENSHOT_REQUEST  0x0050u
#define V9X_MSG_SCREENSHOT_RESPONSE 0x8050u
/* The capture as strips over the connection, with no file in the guest
   (after 0.21.0, detected like FILE_FIND). */
#define V9X_MSG_SCREENSHOT_STREAM_REQUEST 0x0051u
#define V9X_MSG_SCREENSHOT_STRIP    0x9051u
#define V9X_MSG_SCREENSHOT_COMPLETE 0x8051u
#define V9X_MSG_INPUT_REQUEST       0x0060u
#define V9X_MSG_INPUT_RESPONSE      0x8060u
#define V9X_MSG_INPUT_TARGET_REQUEST 0x0066u
#define V9X_MSG_INPUT_TARGET_RESPONSE 0x8066u
#define V9X_MSG_DISPLAY_REQUEST 0x0067u
#define V9X_MSG_DISPLAY_RESPONSE 0x8067u
#define V9X_MSG_INVENTORY_REQUEST   0x0070u
#define V9X_MSG_INVENTORY_RESPONSE  0x8070u
#define V9X_MSG_ERROR_RESPONSE 0x8fffu

#define V9X_CAP_INFO 0x00000001ul
#define V9X_CAP_PING 0x00000002ul
#define V9X_CAP_EXEC_DIRECT 0x00000004ul
#define V9X_CAP_EXEC_SHELL  0x00000008ul
#define V9X_CAP_EXEC_CANCEL 0x00000010ul
#define V9X_CAP_FILE_READ   0x00000020ul
#define V9X_CAP_FILE_WRITE  0x00000040ul
#define V9X_CAP_POWER_CONTROL  0x00000080ul
#define V9X_CAP_SCREENSHOT_BMP 0x00000100ul
#define V9X_CAP_DRIVER_UPDATE  0x00000200ul
#define V9X_CAP_INPUT_INJECT   0x00000400ul
#define V9X_CAP_EXEC_DETACH    0x00000800ul
#define V9X_CAP_HTTP_DOWNLOAD  0x00001000ul
#define V9X_CAP_INVENTORY      0x00002000ul
/* INFO accepts a u32 flags payload; V9X_INFO_FLAG_EXTENDED appends the
   install ID after allowed_client. Opt-in, so older hosts (which reject
   trailing INFO data) never see it. */
#define V9X_CAP_INSTALL_ID     0x00004000ul
/* INPUT accepts V9X_INPUT_OP_MOUSE_MOVE_RELATIVE (agent 0.8.1+). Older agents
   reject the whole request as malformed, so hosts check this bit first. */
#define V9X_CAP_INPUT_RELATIVE 0x00008000ul
/* RESET_REQUEST (agent 0.10.0+): flush, then a hardware reset without
   Windows' real-mode restart path. Win9x only; withheld on NT. */
#define V9X_CAP_HARD_RESET     0x00010000ul
/* SCREENSHOT_REQUEST accepts a V9xShotOptions block after the path (agent
   0.13.0+): region, scale, lossless 8-bit/RLE8 or greyscale (shotxf.h).
   Older agents reject the trailing bytes, so hosts check this bit first. */
#define V9X_CAP_SCREENSHOT_OPTIONS 0x00020000ul
/* FILE_DELETE, FILE_HASH and FILE_READ_TEXT (0.13.0+); reads also flush
   Windows 9x's INI write cache first, so a file written with
   WritePrivateProfileString is read as it is now, not as last flushed. */
#define V9X_CAP_FILE_TOOLS     0x00040000ul
/* PROCESS_LIST and PROCESS_KILL (0.13.0+). */
#define V9X_CAP_PROCESS        0x00080000ul
/* REG_QUERY, read-only (0.13.0+). */
#define V9X_CAP_REGISTRY       0x00100000ul
/* WINDOW_LIST: visible top-level windows with title, class, rect, pid
   (0.13.0+); what wait-window, exec -WaitForWindow and screenshot -Window
   poll instead of a caller's fixed sleep. */
#define V9X_CAP_WINDOWS        0x00200000ul
/* EXEC_REQUEST accepts V9X_EXEC_OPTION_PID (0.14.0+): EXEC_COMPLETE grows to
   32 bytes with the child's pid, so a detached launch can be waited on
   (PROCESS_LIST) or killed. Older agents reject the option bit, so hosts
   check this capability first. */
#define V9X_CAP_EXEC_PID       0x00400000ul
/* EVENT_NOTE (0.15.0+). The agent also writes its own plain-English lines
   to C:\V9XREMOTE\EVENTS.LOG (connected, idle, reboot requested) and keeps
   the remote-help chat in CHAT.LOG across reboots. */
#define V9X_CAP_EVENT_LOG      0x00800000ul
/* WINDOW_TEXT and WINDOW_CLOSE (0.16.0+); hosts poll WINDOW_TEXT with
   WINDOW_LIST and PROCESS_LIST for wait-fault, and close the dialog. */
#define V9X_CAP_WINDOW_TOOLS   0x01000000ul
/* DESKTOP_WAIT, including opt-in logon cancellation (0.17.0+, Win9x only). */
#define V9X_CAP_LOGON_DISMISS  0x02000000ul
#define V9X_CAP_REG_WRITE      0x04000000ul
#define V9X_CAP_DISPLAY        0x08000000ul
#define V9X_CAP_INPUT_TARGET   0x10000000ul
#define V9X_CAP_PROCESS_WAIT   0x20000000ul
/* DOS agent probes (0.20.0+, DOS build only): memory and port read/write;
   text screen, BIOS keyboard buffer and reboot. These are the last two bits
   of the capability word: a further capability needs a second word. */
#define V9X_CAP_DOS_HW_ACCESS  0x40000000ul
#define V9X_CAP_DOS_CONSOLE    0x80000000ul
#define V9X_INFO_FLAG_EXTENDED 0x00000001ul
#define V9X_CAPABILITIES (V9X_CAP_INFO | V9X_CAP_PING | \
                          V9X_CAP_EXEC_DIRECT | V9X_CAP_EXEC_SHELL | \
                          V9X_CAP_EXEC_CANCEL | V9X_CAP_FILE_READ | \
                          V9X_CAP_FILE_WRITE | V9X_CAP_POWER_CONTROL | \
                          V9X_CAP_SCREENSHOT_BMP | V9X_CAP_DRIVER_UPDATE | \
                          V9X_CAP_INPUT_INJECT | V9X_CAP_EXEC_DETACH | \
                          V9X_CAP_HTTP_DOWNLOAD | V9X_CAP_INVENTORY | \
                          V9X_CAP_INSTALL_ID | V9X_CAP_INPUT_RELATIVE | \
                          V9X_CAP_HARD_RESET | V9X_CAP_SCREENSHOT_OPTIONS | \
                          V9X_CAP_FILE_TOOLS | V9X_CAP_PROCESS | \
                          V9X_CAP_REGISTRY | V9X_CAP_WINDOWS | \
                          V9X_CAP_EXEC_PID | V9X_CAP_EVENT_LOG | \
                          V9X_CAP_WINDOW_TOOLS | V9X_CAP_LOGON_DISMISS | \
                          V9X_CAP_REG_WRITE | V9X_CAP_DISPLAY | \
                          V9X_CAP_INPUT_TARGET | V9X_CAP_PROCESS_WAIT)

/* PUT/GET (0.11.0+, 256 MiB before) and DOWNLOAD all stream 32 KiB chunks
 * straight to disk. 2 GiB - 1 keeps every size inside the u32 wire fields
 * and a signed 32-bit file length (DOS filelength, FAT16's own limit). */
#define V9X_MAX_FILE_SIZE 2147483647ul
#define V9X_MAX_DOWNLOAD_SIZE V9X_MAX_FILE_SIZE
#define V9X_FILE_CHUNK_SIZE 32768ul

#define V9X_EXEC_MODE_DIRECT 0u
#define V9X_EXEC_MODE_SHELL  1u
#define V9X_EXEC_OPTION_DETACH 0x0001u
#define V9X_EXEC_OPTION_PID    0x0002u  /* append the child pid to EXEC_COMPLETE */
#define V9X_EXEC_OPTION_MASK   0x0003u
#define V9X_EXEC_RESULT_OK            0ul
#define V9X_EXEC_RESULT_CREATE_FAILED 1ul
#define V9X_EXEC_RESULT_TIMEOUT       2ul
#define V9X_EXEC_RESULT_CANCELLED     3ul
#define V9X_EXEC_RESULT_INTERNAL      4ul
#define V9X_EXEC_FLAG_STDOUT_TRUNCATED 0x00000001ul
#define V9X_EXEC_FLAG_STDERR_TRUNCATED 0x00000002ul
#define V9X_EXEC_FLAG_TIMED_OUT        0x00000004ul
#define V9X_EXEC_FLAG_CANCELLED        0x00000008ul
#define V9X_EXEC_FLAG_PIPE_CAPTURE     0x00000010ul
#define V9X_EXEC_FLAG_GUI_WINDOW       0x00000020ul
#define V9X_EXEC_FLAG_DETACHED         0x00000040ul
#define V9X_EXEC_FLAG_ORPHANED         0x00000080ul

/* Input-injection action opcodes (V9X_MSG_INPUT_REQUEST payload).
   Payload: u16 action count, then that many actions, each a u8 opcode
   followed by opcode-specific little-endian fields described below. */
#define V9X_INPUT_OP_MOUSE_MOVE   1u  /* s32 x, s32 y (absolute screen pixels) */
#define V9X_INPUT_OP_MOUSE_BUTTON 2u  /* u8 button, u8 down */
#define V9X_INPUT_OP_MOUSE_WHEEL  3u  /* s16 notches (positive = away from user) */
#define V9X_INPUT_OP_KEY          4u  /* u8 virtual-key, u8 down */
#define V9X_INPUT_OP_TYPE         5u  /* u16 length, ASCII bytes */
#define V9X_INPUT_OP_DELAY        6u  /* u16 milliseconds */
/* s32 dx, s32 dy: a relative mouse_event, as a real mouse moves, for
   programs that read motion deltas and recentre the cursor (games) and so
   never see an absolute SetCursorPos jump as motion. Sent in steps of at most
   V9X_INPUT_RELATIVE_STEP pixels so Windows' mouse acceleration (threshold 6
   by default) leaves the distance unscaled. */
#define V9X_INPUT_OP_MOUSE_MOVE_RELATIVE 7u
#define V9X_INPUT_RELATIVE_STEP 4l

#define V9X_INPUT_BUTTON_LEFT   0u
#define V9X_INPUT_BUTTON_RIGHT  1u
#define V9X_INPUT_BUTTON_MIDDLE 2u

#define V9X_INPUT_MAX_ACTIONS 256ul
#define V9X_INPUT_MAX_DELAY_MS 10000ul

typedef struct V9xFrameHeader {
    unsigned short version;
    unsigned short type;
    unsigned long request_id;
    unsigned long flags;
    unsigned long payload_length;
    unsigned long reserved;
} V9xFrameHeader;

unsigned short v9x_read_u16(const unsigned char *source);
unsigned long v9x_read_u32(const unsigned char *source);
void v9x_write_u16(unsigned char *target, unsigned short value);
void v9x_write_u32(unsigned char *target, unsigned long value);
int v9x_decode_header(const unsigned char *source, V9xFrameHeader *header);
void v9x_encode_header(unsigned char *target, const V9xFrameHeader *header);
unsigned long v9x_bounded_length(const char *text, unsigned long maximum);
int v9x_append_string(unsigned char *target, unsigned long capacity,
                      unsigned long *offset, const char *text);

#endif
