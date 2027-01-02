# Protocol v1

All integers are unsigned little-endian. Strings are 16-bit byte-length-prefixed
7-bit ASCII. Every frame begins with this 24-byte header:

| Offset | Size | Field |
|---:|---:|---|
| 0 | 4 | `V9XR` magic |
| 4 | 2 | version (`0x0100`) |
| 6 | 2 | message type |
| 8 | 4 | nonzero request ID |
| 12 | 4 | flags |
| 16 | 4 | payload length, at most 65,536 |
| 20 | 4 | reserved, zero |

The first request on every connection must be `HELLO_REQUEST` (`0x0001`). Its
payload is minimum version, maximum version, and client-label string.

`HELLO_RESPONSE` (`0x8001`) contains selected version (u16), reserved (u16),
capabilities (u32), maximum payload (u32), boot counter (u32), port (u16),
Winsock version (u16), build-ID string, pending-job string, desktop-ready byte,
three reserved bytes, screen width, height, and source bits-per-pixel (u32),
then configured listen-address and allowed-client strings.

After handshake, `PING_REQUEST` (`0x0002`) returns `PING_RESPONSE` (`0x8002`)
with uptime milliseconds and boot counter (both u32).

`INFO_REQUEST` (`0x0030`) returns `INFO_RESPONSE` (`0x8030`) containing boot
counter, uptime, capabilities, port, Winsock version, raw `GetVersion` value,
then strings for agent version, build ID, computer name, reported Windows
version, system directory, Windows directory, current directory, and pending
job. The strings are followed by the same 16-byte desktop/screen block used by
`HELLO_RESPONSE`. Older M1-M3 responses that end after the original fields
remain accepted by the host parser.

An agent that advertises `V9X_CAP_INSTALL_ID` (`0x4000`, 0.8.0+, Win9x and
DOS) also accepts an `INFO_REQUEST` whose payload is one u32 of flags. Flag
`0x1` (`V9X_INFO_FLAG_EXTENDED`) appends one more string after
allowed-client: the install ID, a lowercase RFC 4122 v4 UUID from
`AGENT.INI [agent] install_id`. Hosts send the flags only when the capability
is present (older agents require an empty INFO payload), and agents append
the ID only when asked (older hosts reject trailing INFO data), so every
host/agent combination keeps working.

`INVENTORY_REQUEST` (`0x0070`, empty payload, capability `V9X_CAP_INVENTORY`
`0x2000`, agent 0.7.0+) returns `INVENTORY_RESPONSE` (`0x8070`): a u16 record
count, then per record a type string, a u16 field count, and that many
key string / value string pairs. The format is deliberately schema-free:
clients must ignore record types and keys they do not know, and a key may
repeat inside one record. Values are printable ASCII (other bytes become `?`);
sizes are decimal strings so they are not limited to 32 bits. Records emitted
today:

| Record | Fields |
|---|---|
| `os` (1) | `product_name`, `version_number`, `sub_version`, `plus_version`, `product_type` (NT only: `WinNT`, `ServerNT`, `LanmanNT`), `major`, `minor`, `build`, `platform`, `csd`, `registered_owner`, `registered_org`, `directx`, `ie_version`, `clean_boot` |
| `cpu` (1) | `count`, `type`, `vendor`, `brand`, `family`, `model`, `stepping`, `features` (space separated: fpu tsc cmov mmx mmxext 3dnow 3dnowext sse sse2 sse3), `mhz`, `reg_vendor`, `reg_identifier` |
| `memory` (1) | `total_phys`, `avail_phys`, `total_page`, `avail_page` (bytes), `load` (percent) |
| `drive` (per letter) | `letter`, `type` (removable/fixed/network/cdrom/ramdisk/unknown); fixed and RAM disks add `label`, `fs`, `serial`, `total`, `free` (bytes) |
| `display` (1) | `desc`, `provider`, `width`, `height`, `bpp`, `refresh` (NT only, Hz) |
| `net` (1) | `hostname`, `ip` (repeated) |
| `bios` (0-1) | `date`, `name` (9x only), `version`, `video_version` (NT only) |
| `device` (many) | `class`, `desc`, `provider`, `driver_date`, `id` (hardware key; on NT the device instance ID), `problem` (Configuration Manager code, only when nonzero) |
| `meta` (1, last) | `devices` (`live`: loaded devices from `HKEY_DYN_DATA\Config Manager\Enum`, or on NT the present instances under `HKLM\SYSTEM\CurrentControlSet\Enum` as reported by `CFGMGR32`; `registry`: every installed instance, used when there is no live tree), `truncated=1` when the reply hit the 16 KiB response buffer, `install_id` (0.8.0+), `discovery` (0.8.0+: `off`, `on`, or `unavailable` when the mDNS socket could not bind or join) |

Fields with no value are omitted. Only fixed and RAM disks are probed, with
critical-error dialogs suppressed, so removable, CD-ROM and network drives
report letter and type only. The clock speed is measured by timing the TSC
against the performance counter for about 200 ms, so the reply takes at least
that long on a TSC-capable CPU.

On Windows 2000 (agent 0.9.0+) the same records come from the NT locations:
`os` from `SOFTWARE\Microsoft\Windows NT\CurrentVersion` (`version_number`
is `CurrentVersion.CurrentBuildNumber`, e.g. `5.0.2195`), `bios` from
`HARDWARE\DESCRIPTION\System` (multi-string values are joined with ` / `),
`bpp` and `refresh` from `EnumDisplaySettingsA`, and device names from
`SYSTEM\CurrentControlSet\Control\Class`. Keys a platform has no value for
are simply absent.

The reported port and network strings reflect `AGENT.INI`. IPv4 filtering is
performed before protocol handshake, so a disallowed source is disconnected
without receiving a HELLO response.

Unknown operations return `ERROR_RESPONSE` (`0x8fff`). Malformed framing closes
the connection. Operational requests before HELLO receive an error and close.

## Guest desktop wait and logon cancellation (0.17.0+)

`V9X_CAP_LOGON_DISMISS` (`0x02000000`, Windows 9x only) advertises
`DESKTOP_WAIT_REQUEST` (`0x0065`) / `DESKTOP_WAIT_RESPONSE` (`0x8065`).
Request: flags (u32; bit 0 permits cancelling a startup logon, all others
reserved), then timeout milliseconds (u32, 0-60,000). The wait runs
inside the guest; callers allow the timeout plus transport overhead when
reading the response. This occupies one connection, not an execution slot.
The one-minute cap matches PROCESS_WAIT: the guest cannot see a client drop
mid-wait, so a longer bound would let a dead caller hold a connection or
relay session. Hosts repeat the request until their own deadline, and treat
logon-dismissed from any earlier response as sticky.

Response: six u32 fields: flags (bit 0 desktop ready, bit 1 logon dismissed),
boot counter, screen width, screen height, bits per pixel (0: unknown), and
elapsed milliseconds. A deadline returns an ordinary response with desktop
ready clear; CLI maps that to exit 44. Invalid flags/size/timeout are
`INVALID_PAYLOAD`; NT returns `UNSUPPORTED_OPERATION` and withholds the cap.

Cancellation is opt-in, before Explorer is ready, and only for a visible,
enabled `#32770` dialog titled exactly `Enter Network Password` or `Enter
Windows Password`, with a visible, enabled `IDCANCEL` control. The agent
posts `WM_COMMAND IDCANCEL` once and reports dismissal only after that dialog
is gone/hidden. It records the cancellation request in `EVENTS.LOG` and
does not inject input, send credentials or alter the logon provider/PWL.
Other languages and NT secure logon are unsupported. Flags 0 only wait.

Reboot/reset wire formats are unchanged. Hosts preflight the new capability
before power control and send the desktop wait on the proven reconnect,
after checking the changed boot counter and exact resume token. A separate
timeout bounds each phase. Older agents and NT retain the INFO-based plain
desktop wait; opting into cancellation on them is refused.

## Operator tools (0.17.0+)

New capability bits: registry writes `0x04000000`, display mode tools
`0x08000000`, targeted/reported input `0x10000000`, and process-handle waits
`0x20000000`. The last is withheld wherever PROCESS_LIST is unsupported.
Old request/response formats are unchanged; hosts check capabilities first.

`REG_WRITE_REQUEST` `0x0091` / response `0x8091`: request is hive (u32, same
as REG_QUERY), operation (u32: 1 REG_SZ, 2 REG_DWORD, 3 delete value), key
path string, value name string (empty: default), data length u32, data.
REG_SZ includes its terminating NUL and otherwise contains non-NUL ASCII;
DWORD is exactly four little-endian bytes; deletion has zero bytes. New and
old values are limited to 1024 bytes; an unreadable/oversized old value
refuses mutation. Set may create a key, but deletion never removes keys.
Response is previous-exists (u32 boolean), previous type (u32), previous
data length (u32), and exact old bytes. Deleting an absent value in an
existing key is idempotent. The guest logs the operation and previous value
(long/binary old values use bounded hex log lines), then writes and flushes.
It refuses hive roots, HKLM SYSTEM/SECURITY/SAM/HARDWARE branches, HKCC/HKDD,
and its own startup/update/uninstall values/keys.

`DISPLAY_REQUEST` `0x0067` / response `0x8067`: request flags u32 (bit 0:
restore registry mode with ChangeDisplaySettings(NULL, 0)). Response: flags
u32 (bit 0 current valid, bit 1 registry valid, bit 2 restored), display API
result u32, current width/height/bpp/Hz (four u32), then saved width/height/
bpp/Hz. Unavailable modes are zero-filled with their valid bit clear.
Restore needs a ready desktop; a non-success display API result is an error.
CLI display failures use exit 51. `kill -RestoreDisplay` is a host composition
of kill, verified process exit, then display restore, on one connection. If
the exit wait (10 s) or the restore fails, the completed kill is still
reported: the CLI prints the kill result with `Display.Error` and exits 51,
MCP returns an error naming the killed pid and its kill result.

`INPUT_TARGET_REQUEST` `0x0066` / response `0x8066`: window title substring
string (empty: current focus), then the ordinary INPUT action payload.
The guest validates the entire batch before changing focus, matches titles
literally/case-insensitively, rejects zero/multiple matches, foregrounds the
one target and verifies it. It checks targeted focus between actions and
typed characters; focus loss aborts remaining input and releases keys/buttons
this batch pressed. Input batches are serialized, including legacy input.
This does not make Windows input delivery atomic against user/OS focus
changes. Response is the old 12-byte input result followed by three window
snapshots: foreground before input, foreground at the last key press/typed character,
and foreground after input. Each snapshot is HWND u32, PID u32, title string.
The keyboard snapshot is all zero/empty when no keyboard action occurred.
Snapshots preserve the title before a command closes its own window.

`PROCESS_WAIT_REQUEST` `0x0082` / response `0x8082`: PID u32 (nonzero), timeout
milliseconds u32 (0-60000). It opens a SYNCHRONIZE handle and waits on that
process, not a series of relay process-list requests. Response is flags u32
(bit 0 was running, bit 1 exited), elapsed ms u32, image-name string. An
already absent PID returns exited with was-running clear. Access or wait
errors are errors, not a successful exit. A timeout leaves exited clear.
Hosts repeat bounded chunks for the remaining overall wait budget; CLI
reconnects after transport loss using that remaining budget. Exact-name
selection resolves a unique PID first; wildcard/multiple-name selection
retains PROCESS_LIST polling. Process exit alone is not fault detection.

`PROCESS_EXIT_REQUEST` `0x0083` / response `0x8083` (agent 0.21.0+): PID u32
(nonzero). Response is state u32 (0 unknown, 1 running, 2 exited) and exit
code u32 (valid for state 2). It covers programs an EXEC request with the
detach option started, whose `EXEC_COMPLETE` can only carry a nominal 0. The
agent remembers the last 32 until it restarts, and forgets one when Windows
reuses its PID. A program still running is given up to a second to end.

The capability word is full, so `FILE_FIND`, `FILE_RENAME` and `PROCESS_EXIT`
have no bit: hosts send them and treat `UNSUPPORTED_OPERATION` (the DOS agent
answers it too) as "not available", or skip the attempt when `BuildId` is a
release (`v<version>`) older than 0.21.0.

## Screenshot stream (agents after 0.21.0)

Detected the same way: hosts send it and fall back to `SCREENSHOT_REQUEST` on
`UNSUPPORTED_OPERATION`, and do not send it to a release up to 0.21.0. The
picture comes back as it is read, with no file in the guest.

- `SCREENSHOT_STREAM_REQUEST` (`0x0051`): the 24-byte screenshot options block.
- `SCREENSHOT_STRIP` (`0x9051`), one or more, top strip first: u32 first row,
  u32 rows, then a complete BMP of those rows.
- `SCREENSHOT_COMPLETE` (`0x8051`): u32 width, height, screen bits per pixel,
  strip count, total strip payload bytes and their CRC32.

A failure is an `ERROR_RESPONSE`, which may follow some strips. The agent
allows 15 s per strip rather than a limit on the whole capture. Moving things
can differ between strips.

## Discovery (mDNS / DNS-SD)

Separate from the TCP protocol. With `AGENT.INI [agent] discovery=1` the Win9x
agent (0.8.0+) runs a responder on UDP 5353, joined to 224.0.0.251 through
Winsock 1.1, that follows RFC 6762 and RFC 6763. It advertises one instance:

| Name | Type | Data | TTL |
|---|---|---|---|
| `_v9xremote._tcp.local` | PTR | `<COMPUTERNAME>-<id8>._v9xremote._tcp.local` | 4500 |
| `_services._dns-sd._udp.local` | PTR | `_v9xremote._tcp.local` | 4500 |
| `<COMPUTERNAME>-<id8>._v9xremote._tcp.local` | SRV | 0 0 `<port>` `v9x-<id8>.local` | 120 |
| same | TXT | `id=<install id>`, `ver=`, `build=`, `dos=0/1`, `os=<major.minor>`, `name=<computer name>` | 4500 |
| `v9x-<id8>.local` | A | primary IPv4 (the bind address, or the first address the host name resolves to) | 120 |

`<id8>` is the first 8 characters of the install ID. It makes both names
unique to the install, which is why the agent skips RFC 6762 probing (see
[decisions/2026-10-01-mdns-discovery-and-install-id.md](decisions/2026-10-01-mdns-discovery-and-install-id.md)).
SRV, TXT and A are unique records (cache-flush bit set); the PTRs are shared.

- A query about any of these names gets them as answers, with the rest of the
  instance (SRV, TXT, A) as additionals.
- A query from a port other than 5353 is a one-shot legacy query (RFC 6762
  6.7): the reply goes unicast to the sender, echoes its ID, clears the
  cache-flush bit and caps TTLs at 10 s. That is how `v9xctl discover` and the
  MCP server ask, so they never need port 5353 on the host.
- A query with the QU bit set is also answered unicast; everything else is
  answered to the group.
- The agent announces twice, a second apart, when the responder starts and
  whenever its address changes, and sends a goodbye (every TTL 0) before a hot
  update or reboot.
- Responses are written without name compression; queries are parsed with it.

The C codec is `src/common/mdns.c`, with host decoders
`ConvertFrom-V9xMdnsPacket` in `scripts/V9xProtocol.ps1` and
`parse_mdns_packet` in `mcp/v9x_mcp.py`. `tests/host/mdns-announce.hex` is
the C encoder's output for the test fixture; the host build checks that it
still matches, and both host test suites decode it.

The DOS agent has no responder; see [dos-agent.md](dos-agent.md).

## Concurrency

The agent accepts up to four concurrent client connections, each served on its
own thread with its own send lock; additional connections are rejected (accepted
then immediately closed). **Request IDs are unique only per connection**, so host
tooling must not assume a globally unique ID space and must match responses (and
cancellations) within the connection that issued the request.

Execution runs in a pool of up to four concurrent jobs (see below), so
`V9X_STATUS_BUSY` on `EXEC_REQUEST` means every slot is in use rather than a
single global lock. Reboot, shutdown, screenshot, and hot-update are machine-wide
operations: they are refused with `BUSY` while any execution slot is active on
any connection, and screenshots are serialized machine-wide because they share a
single helper and temp files.

## Execution

`EXEC_REQUEST` (`0x0010`) contains:

| Size | Field |
|---:|---|
| 1 | mode: 0 direct, 1 shell: `COMMAND.COM /C` on Win9x, `CMD.EXE /C` on NT (0.9.0+) |
| 1 | show-window flag; ignored for direct-mode GUI-subsystem targets |
| 2 | option flags: bit `0x0001` detach; other bits must be zero |
| 4 | timeout milliseconds, maximum 3,600,000 |
| 4 | stdout limit, maximum 1,048,576 |
| 4 | stderr limit, maximum 1,048,576 |
| variable | application string; required for direct mode |
| variable | arguments or shell-command string |
| variable | working-directory string; empty inherits current directory |

The agent replies with `EXEC_ACCEPTED` (`0x8010`), streams raw captured bytes
in `EXEC_STDOUT` (`0x9010`) and `EXEC_STDERR` (`0x9011`), then sends exactly one
`EXEC_COMPLETE` (`0x8011`). Its 28-byte payload contains result category, child
exit code, native error, elapsed milliseconds, total stdout bytes, total stderr
bytes, and flags. Counts describe all captured bytes even when stream output is
truncated to its requested limit.

Result categories are success, creation failure, timeout, cancellation, and
internal failure. Flags separately record stdout/stderr truncation, timeout,
cancellation, anonymous-pipe capture, GUI-window launch (`0x20`), detached
launch (`0x40`), and orphaned-descendant completion (`0x80`).

The detach option (request option bit `0x0001`, advertised by capability
`0x800`) launches the child with all standard handles redirected to `NUL` and
completes immediately: no output is captured, no wait occurs, and the reported
exit code is a nominal 0. Use it for installers and `START`-style launches
whose target outlives the request; the pipe-capture flag is not set and flag
`0x40` is set instead.

The pid option (request option bit `0x0002`, advertised by capability
`0x00400000`, agent 0.14.0+) makes `EXEC_COMPLETE` 32 bytes: the 28 above,
then the child's u32 process id (0 if it never started). It is the id
`PROCESS_LIST` and `PROCESS_KILL` use, so a host can wait for a detached
child to exit or end it. Older agents reject the bit as an invalid payload,
so hosts set it only when the capability is advertised; the DOS agent never
advertises it.

Capture pipes are created non-inheritable and the child receives inheritable
duplicates of only the write ends, so agent-side handles cannot leak into the
child's descendants. In shell mode, if every write handle on both pipes closes
while the child's process handle remains unsignaled, the agent waits a 2,000 ms
grace and then completes the request successfully with flag `0x80`, discarding
the lingering `COMMAND.COM` wrapper: on Windows 9x there are no job objects,
and a detached or Win16 descendant can otherwise hold the wrapper (and the
execution slot) open until the timeout.

The show-window flag hides (0) or shows (1) the child's window and applies to
shell mode and console-subsystem targets. When direct mode targets an
executable whose PE subsystem is Windows GUI, the agent does not apply the
flag at all: a hidden GUI window never receives `WM_PAINT` on Windows 9x, so
the child's initial window state is left to the application, matching
`START`. `EXEC_COMPLETE` sets flag `0x20` when this rule was used. If the
application file cannot be opened or parsed before launch, the agent falls
back to applying the show-window flag as requested.

Up to four `EXEC_REQUEST`s run concurrently, one per pool slot; each streams its
own `EXEC_STDOUT`/`EXEC_STDERR`/`EXEC_COMPLETE` keyed by request ID, so a host
must demultiplex by request ID. `V9X_STATUS_BUSY` is returned only when all four
slots are occupied.

`CANCEL_REQUEST` (`0x0011`) carries the target execution request ID as a u32.
Cancellation is scoped to the connection that owns the job (a request ID is only
matched against jobs started on the same connection). `CANCEL_RESPONSE`
(`0x8012`) echoes that ID and a u32 accepted flag. `PING` and `CANCEL` remain
responsive while execution workers are active.

## Files

Protocol v1 file paths are non-empty length-prefixed ASCII strings. Individual
files are limited to 2,147,483,647 bytes (2 GiB - 1; 256 MiB before agent
0.11.0, 64 MiB before 0.6.4) and data chunks to 32,768 bytes. A guest
`DOWNLOAD` has the same 2 GiB limit (agent 0.8.1+). The ceiling keeps every
size inside a signed 32-bit file length.

- `FILE_STAT_REQUEST` (`0x0020`) carries a path. Its 16-byte response contains
  existence and directory bytes, reserved u16, size, attributes, and native
  error. A missing path is a successful response with `exists = 0`.
- `FILE_LIST_REQUEST` (`0x0021`) carries a directory path. Its response begins
  with a u32 count followed by entries containing attributes, size, and name.
  The complete listing must fit the agent's bounded 16 KiB listing buffer
  and hold only ASCII names; `FILE_FIND` (0.21.0+, below) has neither limit.
- `FILE_MKDIR_REQUEST` (`0x0022`) is idempotent for an existing directory. Its
  response u32 is 1 when created and 0 when already present.

An upload begins with `FILE_OPEN_WRITE` (`0x0023`): expected size, expected
CRC32, and final path. `FILE_WRITE_READY` (`0x8023`) echoes size and CRC32.
Each `FILE_WRITE_CHUNK` (`0x0024`) contains sequential offset plus bytes and is
acknowledged by `FILE_WRITE_ACK` (`0x8024`) with the new offset. A zero-payload
`FILE_COMMIT` (`0x0025`) validates total size and CRC32 before replacing the
destination; `FILE_WRITE_COMPLETE` (`0x8025`) echoes committed size and CRC32.

The guest writes a request-specific `.PART` file. Existing destinations are
renamed to `.V9X.BAK` only after validation; failed final rename attempts roll
the backup into place. Disconnect removes an active part, while a hard crash
may intentionally leave part/backup evidence for recovery.

`FILE_OPEN_READ` (`0x0026`) carries a path. The guest sends zero or more
`FILE_READ_CHUNK` (`0x9026`) frames containing offset plus bytes, followed by
`FILE_READ_COMPLETE` (`0x8026`) with total size and CRC32. The host must verify
both before publishing its local temporary file.

## File tools, processes and registry (agent 0.13.0+)

Each is one request and one response; failures are `ERROR_RESPONSE` with a
status and the Win32 error. Hosts check the capability first: older agents
answer `UNSUPPORTED_OPERATION`.

Capability `V9X_CAP_FILE_TOOLS` (`0x00040000`):

- `FILE_DELETE_REQUEST` (`0x0028`): u32 flags (`0x1` recursive, `0x2` force:
  clear read-only/hidden/system first), path. `FILE_DELETE_RESPONSE`
  (`0x8028`): u32 files deleted, u32 directories deleted. A directory without
  the recursive flag is removed only when empty. The guest resolves the full
  path and refuses (`ACCESS_DENIED`) a drive or UNC root, the Windows and
  system directories, `C:\V9XREMOTE`, and any directory containing one of
  them; single files inside them may be deleted. A recursive delete is not
  transactional: on failure the error detail says whether entries were
  already removed.
- `FILE_FIND_REQUEST` (`0x002B`, agent 0.21.0+): u32 skip, directory path,
  name pattern (Windows wildcards, no path; empty = all).
  `FILE_FIND_RESPONSE` (`0x802B`): u32 count, u32 flags (`0x1` more entries
  follow), then per entry u32 attributes, u32 size (`0xFFFFFFFF` at 4 GiB or
  more), name, 8.3 name (empty when Windows keeps none). Names are in the
  ANSI code page. A page is up to one 64 KiB frame; for the next one, repeat
  the request with skip = the entries received so far. The guest keeps no
  state between pages, so a directory that changes meanwhile can repeat or
  miss an entry. No match is an empty answer; a missing directory an error.
- `FILE_RENAME_REQUEST` (`0x002C`, agent 0.21.0+): u32 flags (`0x1` replace
  an existing file), old path, new path. `FILE_RENAME_RESPONSE` (`0x802C`):
  u32 1 when a file was replaced. Both paths are resolved and refused by
  `FILE_DELETE`'s rules. An existing destination is `ACCESS_DENIED` (Win32
  183) without the flag; a directory, or a read-only file, is never replaced.
  The replaced file waits as `.V9X.BAK` and is put back if the move fails.
- `FILE_HASH_REQUEST` (`0x0029`): path. `FILE_HASH_RESPONSE` (`0x8029`): u32
  size, u32 CRC32, 32-byte SHA-256.
- `FILE_READ_TEXT_REQUEST` (`0x002A`): u32 tail (0 = all lines), u32 maximum
  text bytes (0 or more than 65512 = 65512), match string (may be empty; an
  ASCII substring, case-insensitive, at most 128 bytes), path.
  `FILE_READ_TEXT_RESPONSE` (`0x802A`): u32 file size, u32 lines, u32 matching
  lines, u32 lines returned, u32 flags (`0x1` output full, later lines left
  out; `0x2` a line longer than 1024 bytes was cut), u32 text length, then
  the text: the matching lines (all, or the last `tail`), each ending in LF,
  CRs before LF removed, bytes as stored (ANSI). The guest reads the file
  twice when a tail is asked for. `src\common\textscan.c` holds the filter.

`FILE_STAT`, `FILE_OPEN_READ` and the two reads above first call
`WritePrivateProfileStringA(NULL, NULL, NULL, path)` on Windows 9x. Windows
9x keeps the last INI written through the profile API in memory and writes it
to disk lazily, so a raw read could return stale or uninitialised bytes (a
17-byte garbage file for a five-key INI, measured on 98 SE) until something,
such as starting a DOS VM, flushed it. The call flushes only that file and is
harmless for anything else.

Capability `V9X_CAP_PROCESS` (`0x00080000`; withheld where toolhelp is
missing, i.e. NT 4):

- `PROCESS_LIST_REQUEST` (`0x0080`, empty). `PROCESS_LIST_RESPONSE`
  (`0x8080`): u32 count, then per process u32 pid, u32 parent pid, u32
  threads, u32 flags (`0x1` started by an EXEC request, `0x2` the agent), u32
  EXEC request id (0 if none), image string (full path on 9x, name on NT;
  ANSI). Windows 9x pids are large obfuscated values; treat them as opaque.
- `PROCESS_KILL_REQUEST` (`0x0081`): u32 pid, u32 exit code.
  `PROCESS_KILL_RESPONSE` (`0x8081`): u32 pid, u32 EXEC request id (0 if the
  process was not an agent job). Refused: the agent itself and processes
  Windows cannot run without (`KERNEL32.DLL`, `MSGSRV32.EXE`, `MPREXE.EXE`,
  `MMTASK.TSK`; on NT `System`, `SMSS`, `CSRSS`, `WINLOGON`, `SERVICES`,
  `LSASS`). Killing an exec job's process makes that job complete as usual.

Capability `V9X_CAP_REGISTRY` (`0x00100000`):

- `REG_QUERY_REQUEST` (`0x0090`): u32 hive (`0x80000000` HKCR, `...01` HKCU,
  `...02` HKLM, `...03` HKU, `...05` HKCC, `...06` HKDD), subkey string (empty
  for the hive itself). `REG_QUERY_RESPONSE` (`0x8090`): u32 subkey count, u32
  value count, u32 flags (`0x1` truncated: the 16 KiB answer filled), the
  subkey names, then per value: name string (empty = default value), u32
  type, u32 data length, data. Read-only; there is no registry write.

Capability `V9X_CAP_WINDOWS` (`0x00200000`):

- `WINDOW_LIST_REQUEST` (`0x0062`, empty). `WINDOW_LIST_RESPONSE` (`0x8062`):
  u32 count, u32 truncated (the 16 KiB answer filled), then per visible
  top-level window: u32 handle, u32 owning pid, u32 flags (`0x1` foreground,
  `0x2` minimized), i32 left, top, right, bottom (screen pixels), class
  string, title string (ANSI; up to 159 bytes). Titles are read with
  `WM_GETTEXT` through `SendMessageTimeout` (500 ms, abort if hung), so a hung
  program yields an empty title instead of hanging the agent. Hosts poll it
  for `wait-window`, `exec -WaitForWindow` and `screenshot -Window`.

Capability `V9X_CAP_WINDOW_TOOLS` (`0x01000000`, agent 0.16.0+):

- `WINDOW_TEXT_REQUEST` (`0x0063`): u32 window handle (from
  `WINDOW_LIST`). `WINDOW_TEXT_RESPONSE` (`0x8063`): u32 handle, u32 owning
  pid, u32 child count, u32 truncated (the 16 KiB answer filled), class
  string, title string, then per child window (every descendant, in
  `EnumChildWindows` order): u32 handle, u32 control id, u32 flags (`0x1`
  visible), class string, text string (ANSI; up to 4095 bytes). Text is
  read with `WM_GETTEXT` through `SendMessageTimeout` (500 ms, abort if
  hung). A Windows 9x fault dialog's Details edit control holds the
  register dump even while collapsed. Error `NOT_FOUND` when the handle is
  not a window. Hosts poll it with `PROCESS_LIST` and `WINDOW_LIST` for
  `wait-fault` and read each dialog once.
- `WINDOW_CLOSE_REQUEST` (`0x0064`): u32 handle of a top-level window.
  `WINDOW_CLOSE_RESPONSE` (`0x8064`): the same u32 handle. `WM_CLOSE` is
  posted, not sent, so the answer means delivered; hosts confirm with
  `WINDOW_LIST`. Refused (`ACCESS_DENIED`): the desktop window, `Progman`
  (it would raise the Shut Down dialog), `Shell_TrayWnd` and the agent's own
  windows. `NOT_FOUND` for a child window or a stale handle.

## Activity log (agent 0.15.0+)

Capability `V9X_CAP_EVENT_LOG` (`0x00800000`):

- `EVENT_NOTE_REQUEST` (`0x00A0`): one string, 1-200 bytes of printable
  ASCII. `EVENT_NOTE_RESPONSE` (`0x80A0`): empty. The agent appends
  `<local date time> Developer: <text>` to `C:\V9XREMOTE\EVENTS.LOG`, the
  plain-English log a person at the machine opens from the tray, and
  `event-note <text>` to `AGENT.LOG`. Hosts clean the text before sending
  (control characters to spaces, other non-ASCII to `?`) so a pasted
  dash does not fail the call.

With the same capability the agent writes its own lines to `EVENTS.LOG`
(started, developer connected, idle for 2 minutes, reboot / shutdown /
reset / update requested, remote-help state changes) and keeps the
remote-help chat in `C:\V9XREMOTE\CHAT.LOG`, reloaded at start. Both
rotate to `.OLD` at 64 KiB. Read either with `FILE_READ_TEXT`.

## DOS agent probes (0.20.0+)

DOS build only; Windows agents answer `UNSUPPORTED_OPERATION`. Message types
`0x00B0`-`0x00BF` are reserved for them. They take the last two capability
bits, so a further capability needs a second capability word:

- `V9X_CAP_DOS_HW_ACCESS` (`0x40000000`): memory and port read/write.
- `V9X_CAP_DOS_CONSOLE` (`0x80000000`): screen, keys, reboot.

Addresses are linear: the first megabyte plus the HMA (`0x100000`-`0x10FFEF`).
A range may not cross `0x100000`. Errors are `INVALID_PAYLOAD`.

| Request | Payload | Response |
|---------|---------|----------|
| `MEM_READ` `0x00B0` | address u32, count u32 (1-32768) | `0x80B0`: the bytes |
| `MEM_WRITE` `0x00B1` | address u32, then the bytes (1 or more) | `0x80B1`: count written u32 |
| `IO_IN` `0x00B2` | port u16, width u8 (1 or 2), count u16 (1-4096) | `0x80B2`: count values of width bytes, one port read count times |
| `IO_OUT` `0x00B3` | port u16, width u8, count u16, then count values | `0x80B3`: count written u32 |
| `SCREEN` `0x00B4` | empty | `0x80B4`: mode u8, columns u8, rows u8, cursor column u8, cursor row u8, page u8, then columns x rows character/attribute pairs from the active text page |
| `KEYS` `0x00B5` | u16 words (scan code high, character low), 1 or more | `0x80B5`: count added u32; stops when the BIOS buffer fills |
| `REBOOT_DOS` `0x00B6` | u8: 0 cold, 1 warm | `0x80B6`: empty, sent before the restart; `INTERNAL_ERROR` if the restart program cannot be written |

After a `REBOOT_DOS` response the agent closes the connection and restarts the
machine. The screen reply assumes 25 rows when the BIOS does not keep the row
count (the XT BIOS) and reads text memory even in a graphics mode.

Detached exec on DOS (`EXEC_DETACH`, advertised only when `V9XLOOP.BAT`
started the agent) is a handoff: the agent replies with `DETACHED`, closes
the connection and exits so the job runs alone; it is back once the job
ends. See [dos-agent.md](dos-agent.md).

## HTTP download

`DOWNLOAD_REQUEST` (`0x0027`, capability `V9X_CAP_HTTP_DOWNLOAD` `0x1000`) carries
a length-prefixed URL string then a length-prefixed guest destination path. The
guest fetches the URL itself over a hand-rolled HTTP/1.0 client (its only
outbound network path). **Only `http://` is supported**; an `https://` URL is
rejected with `V9X_STATUS_UNSUPPORTED_OPERATION`. The body streams to a `.PART`
file and is committed through the same backup/rename path as an upload, capped at
67,108,864 bytes. During transfer the guest may send `DOWNLOAD_PROGRESS`
(`0x9027`) frames carrying a u32 byte count. On success `DOWNLOAD_COMPLETE`
(`0x8027`) contains the u32 HTTP status (200), total size, and CRC32. A non-200
status or transport failure returns `ERROR_RESPONSE` with the HTTP status in the
native-error field and leaves any existing destination untouched.

## Boot lifecycle and power

`REBOOT_REQUEST` (`0x0040`) and `SHUTDOWN_REQUEST` (`0x0041`) carry a non-empty
ASCII resume token of at most 63 bytes. Before acknowledging, the guest flushes
the token to `C:\V9XREMOTE\PENDING.DAT`. The corresponding accepted response
(`0x8040` or `0x8041`) contains the current boot counter and echoed token.

`RESET_REQUEST` (`0x0043`, capability `V9X_CAP_HARD_RESET` `0x00010000`, agent
0.10.0+) takes the same token and answers `RESET_ACCEPTED` (`0x8043`) with the
same payload, then resets the machine without Windows' restart: it sends
`WM_ENDSESSION` to other processes' top-level windows, flushes the registry,
takes a level-1 volume lock on each fixed drive (which commits the disk cache
and leaves the FAT clean), stops writing `AGENT.LOG`, waits 3 s for the
drive's write cache, and starts a full reset by writing `0Ah`, then `0Eh` to
port `CF9h`. If the machine is still running 8 s later the guest releases
the locks, logs `reset-failed` and carries on. Windows 9x only: NT agents clear the capability bit and answer
`UNSUPPORTED_OPERATION`. The host proves the reset exactly as a reboot.

The boot counter advances whenever the agent starts and is not reboot proof by
itself. For reboot, the host requires disconnect/reconnect to a fresh HELLO
with a different counter and the exact persisted token, followed by desktop
readiness. Agent availability alone is not proof. Power control is refused while an
execution slot is active on any connection, and the calling connection's active
file transaction is cleaned before the Windows power request.

`UPDATE_REQUEST` (`0x0042`, capability `V9X_CAP_DRIVER_UPDATE` `0x0200`) applies a
new agent without a reboot. The request exists from agent 0.6.0, but the
capability bit is older: 0.5.x advertises `0x0200` too and answers
`UPDATE_REQUEST` with `UNSUPPORTED_OPERATION`, so a host must check the INFO
`AgentVersion` (as `v9xctl update` does from 0.9.1) rather than the bit alone. The host first uploads the new `V9XAGNT.EXE` and
`V9XSHOT.EXE` as `C:\V9XREMOTE\V9XNEW.EXE` and `V9XSNEW.EXE` (normal upload path,
CRC-verified on arrival), then sends a 16-byte payload: staged agent size and
CRC32, then staged helper size and CRC32. The guest re-verifies each staged file
(size, CRC32, and MZ header), launches the staged binary itself as
`V9XNEW.EXE -hotswap` (a Win32 process; agents before 0.6.4 wrote and ran a
`HOTSWAP.BAT` through COMMAND.COM instead), replies `UPDATE_ACCEPTED`
(`0x8042`, current boot counter and staged agent size), and exits. The swapper
waits for the executable lock to clear, swaps the binaries, re-asserts the
RunServices entry, relaunches the agent, and records each step in
`HOTSWAP.LOG`; the agent comes back with an incremented boot counter. The host
confirms the upgrade by reconnecting and observing the new boot counter (and
`INFO` agent version). The RunServices entry is never repointed, so an
interrupted swap still recovers on the next reboot. Refused with `BUSY` while any
execution slot is active or an upload is in flight on the connection.

## Screenshot

`SCREENSHOT_REQUEST` (`0x0050`) carries a destination path in the guest. A
disposable helper captures the display into a bottom-up, 24-bit BI_RGB BMP, flushes
it to disk, and returns `SCREENSHOT_RESPONSE` (`0x8050`) with width, height,
source bits-per-pixel, file size, CRC32, and guest path. The host then downloads
that BMP through the normal file-read protocol and verifies both metadata sets.
Capture is bounded to 4096 by 4096 pixels and 16 MiB of pixel storage.

From agent 0.13.0 (capability `V9X_CAP_SCREENSHOT_OPTIONS` `0x00020000`) the
path may be followed by a 24-byte options block, six u32s: flags, region x,
y, width, height, scale percent. Flags: `0x1` compact (if the shaped image
has at most 256 distinct colours, store it as 8-bit with an exact palette;
lossless), `0x2` gray (8-bit greyscale, luma `(77R + 150G + 29B + 128) >> 8`;
lossy). Any 8-bit result is `BI_RLE8` when that is smaller than the raw rows.
A region with width or height 0 means the whole screen; otherwise it is
clipped to the screen, and one that starts off screen is refused with
`INVALID_PAYLOAD`, as are unknown flags and a scale over 100. Scale 0 means
100; each output pixel is the rounded mean of the source box it covers, and
the output is `ceil(region * scale / 100)` (at least 1) in each direction.
The response is unchanged in layout but describes the shaped file: width and
height are the output's, file size and CRC are of the file written. Source
bits-per-pixel is still the screen's. Hosts send the block only when the
capability is present (older agents reject trailing bytes), and agents
shape only when it is present, so every combination works. The transform is
`src\common\shotxf.c`; `tests\host\test_shotxf.c` dumps fixtures that the
PowerShell (System.Drawing) and Python readers are tested against.

## Input injection

`INPUT_REQUEST` (`0x0060`) carries an ordered batch of synthetic input actions,
applied to the guest in order so a whole gesture (a drag, a hotkey, a typed
string) is one atomic request. The payload is a u16 action count followed by
that many actions, each a u8 opcode and opcode-specific little-endian fields:

| Opcode | Name | Fields |
|---:|---|---|
| 1 | mouse move | s32 x, s32 y (absolute screen pixels, via `SetCursorPos`) |
| 2 | mouse button | u8 button (0 left, 1 right, 2 middle), u8 down (1 down, 0 up) |
| 3 | mouse wheel | s16 notches (positive scrolls away from the user) |
| 4 | key | u8 virtual-key code, u8 down |
| 5 | type | u16 length, ASCII bytes (guest maps each via `VkKeyScan`, holding shift/ctrl/alt as needed) |
| 6 | delay | u16 milliseconds (at most 10,000) |
| 7 | relative mouse move | s32 dx, s32 dy (pixels, as `mouse_event(MOUSEEVENTF_MOVE)` motion in steps of at most 4 so acceleration does not scale it; agent 0.8.1+, advertised as `V9X_CAP_INPUT_RELATIVE` `0x8000`) |

At most 256 actions per request. The guest validates the whole batch before
applying any of it, then replies with `INPUT_RESPONSE` (`0x8060`): u32 actions
performed, then the s32 cursor x and y after the batch. Buttons and keys carry
explicit down/up so the host composes clicks, drags, and modified hotkeys
(for example CTRL down, ESC down, ESC up, CTRL up to open the Start menu).
Input needs a ready desktop; call the desktop-ready path after a reboot first.
