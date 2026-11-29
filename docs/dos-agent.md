# DOS agent

A cut-down build of the guest agent for real-mode DOS boxes (MS-DOS, PC-DOS,
FreeDOS), compiled for 32-bit protected mode with the DOS/4GW extender and using
[Watt-32](https://www.watt-32.net/) for TCP/IP. It speaks the **identical wire
protocol** as the Windows 9x agent, so the existing host tooling
(`scripts\v9xctl.ps1` and the MCP server) drives a DOS box unchanged.

Source lives in `src\guest-dos\`; it reuses the shared protocol headers
(`include\v9xremote\`) and portable code (`src\common\`) with the Win9x agent, so
the protocol has a single source of truth.

## Supported operations

| Area | Messages | Notes |
|------|----------|-------|
| Handshake / health | HELLO, PING, INFO | INFO reports the DOS version and the reduced capability mask. |
| Execution | EXEC (direct + shell) | Runs to completion, then returns stdout. |
| Detached execution (0.20.0+) | EXEC with the detach option | A handoff to `V9XLOOP.BAT`; see below. Only when `V9XLOOP.BAT` started the agent. |
| File transfer | STAT, LIST, MKDIR, upload, download-read | CRC32-verified, transactional upload. |
| Probes (0.20.0+) | MEM_READ/WRITE, IO_IN/OUT, SCREEN, KEYS, REBOOT_DOS | DOS-only; wire formats in [protocol.md](protocol.md#dos-agent-probes-0200). |

Dropped versus the Win9x agent (DOS has no equivalent, capability bits cleared):
live exec streaming, cancel, timeout, stderr capture; screenshot, input
injection, power control, hot-update, HTTP download, inventory; concurrent
connections.

### Detached execution: the handoff (0.20.0+)

DOS runs one program at a time, so a detached job cannot run beside the agent.
The agent writes it to `C:\V9XREMOT\RUNJOB.BAT` (changing to the job's drive
and directory first, with every `%` doubled so the command reaches the program
as sent), replies with the `DETACHED` flag, and exits with errorlevel 3.
`V9XLOOP.BAT` runs the job with the agent unloaded, which leaves the program
the memory the agent and DOS/4GW held (about 100 KB on an IBM 5160 with an
Inboard 386), and then starts the agent again. Nothing is redirected: a game or
benchmark keeps the screen, and a caller wanting output adds `> file`.

`V9XLOOP.BAT` sets `V9XLOOP=1`, and the agent advertises `EXEC_DETACH` only
when it sees that variable. An agent started straight from `AUTOEXEC.BAT` (the
pre-0.20.0 setup) refuses a detached exec with `UNSUPPORTED_OPERATION`, since
nothing would start it again.

Taking the machine back: the agent prints its address and waits in 250 ms
slices, so Esc at its screen ends it with errorlevel 4 and `V9XLOOP.BAT` stops
at a DOS prompt. A file `C:\V9XREMOT\OFF` keeps it off until deleted.
`V9XLOOP.BAT` runs the agent from `C:\V9XREMOT`, because the DOS/4GW stub
looks for `DOS4GW.EXE` in the current directory and on `PATH` ("Can't run
DOS/4G(W)" otherwise). It asks nothing at start: `CHOICE` is missing on some
DOS installs (FreeDOS lite), and Esc at the agent's screen does the job.

A client silent for 120 s between requests, or for 30 s partway through a
frame, is dropped, so a host that vanished without closing cannot hold the
only client slot. Host tools connect per call, so this does not cut a live
session.

### Probes (0.20.0+)

Memory and I/O port read/write, the text screen with cursor, keys into the
BIOS keyboard buffer, and warm or cold reboot, between programs while the
agent is in the foreground. The command set and the reboot steps follow Kevin
Moonlight's [COMrade](https://github.com/yyzkevin/COMrade) (MIT), which does
the same over serial; no code is copied. Contributed by Mike Lycett for an IBM
5160 with an Intel Inboard 386/PC.

- Memory covers the first megabyte (used directly: DOS/4GW maps it one to
  one) and the HMA (reached through a DPMI physical mapping, so it also works
  under EMM386). A range may not cross the 1 MB line.
- Keys are for the next program: the agent stops reading the keyboard for Esc
  until the BIOS buffer is empty again, so it neither eats them nor quits on
  a sent Esc.
- Reboot writes `C:\V9XREMOT\TEMP\REBOOT.COM` before replying (a write
  failure is an error reply), then runs it after the connection closes: warm
  flag at 40:72h, `FEh` to port 64h on an AT, far jump to `FFFF:0000`.
  If the spawn fails the agent logs `reboot-failed` and listens again.

There is no `v9xctl` verb or MCP tool for the probes yet.

Watt-32 note: with the fast packet receiver under DOS/4GW, `_eth_init()`
clears the Tx buffer with `sizeof(link_Packet)` (1,570 bytes) where 1,524 are
allocated, overwriting the next DOS memory block, after which `system()` fails
with `ENOMEM`. Upstream fixed it (gvanem/Watt-32#133, commit `9dab1c2`), and
`scripts\build-watt32.ps1` builds that commit. Older Watt-32 trees also hang the
agent inside `send()` when a stray SLiRP connection arrives (see
[the issue](issues/2026-11-29-dos-agent-stray-connection-wedges.md)); the pinned
upstream build does not.

Install ID (0.8.0+): on first start the agent generates an `install_id`
and appends it to `C:\V9XREMOT\AGENT.INI` (logged as `install-id-created`).
It advertises `INSTALL_ID` and returns the ID in the extended INFO reply, so
`v9xctl info` shows `InstallId` like it does for the Win9x agent.

LAN discovery (mDNS) is Win9x-only. The DOS agent is single-threaded and
blocks while it serves a client or runs a command, so a responder could only
answer between clients. On top of that, receiving multicast needs the packet
driver in receive mode 4 or 5 (`pkt.rxmode` in `WATTCP.CFG`), which many
NE2000-class drivers do not support.

### Execution differences

DOS is single-tasking with no `CreateProcess`/pipes/threads, so a command runs
synchronously with stdout redirected to `C:\V9XREMOT\TEMP\OUT.TMP`, and the agent
streams that file back as `EXEC_STDOUT` frames only after the command exits. The
exit code is the DOS ERRORLEVEL that `system()` returns. Consequences:

- Output arrives in one batch at the end, not live.
- No timeout and no cancel - the agent is blocked while the child runs.
- stderr is not captured: COMMAND.COM redirects handle 1 (stdout) only.
- "Bad command or file name" is printed by COMMAND.COM to stdout and may leave
  the exit code at 0, since DOS does not report a spawn failure the way Win32
  does.

### Paths and filenames

All state is under `C:\V9XREMOT` (the Win9x `C:\V9XREMOTE` is 9 characters and
illegal on FAT 8.3). Uploads stage as `V9XUP.TMP` and back up as `V9XUP.BAK` in
the destination's own directory (the Win9x `.PART` / `.V9X.BAK` suffixes are not
8.3-legal), so the final rename stays on one volume.

## Build

Requires Open Watcom (`WATCOM` env or `C:\WATCOM`) and Watt-32 (`WATT_ROOT` or
`WATT32` env, vendored at `third_party\watt32`, or built into `build\watt32`).
Watt-32 must be built with its BSD-socket API and provide a 32-bit flat Watcom
import library (`lib\wattcpwf.lib`).

`scripts\build-watt32.ps1` fetches Watt-32 at the upstream commit it pins and
builds that library into `build\watt32` (skipped when it is already there for
that commit). It needs git and NASM (`choco install nasm` or
`winget install NASM.NASM`), which Watt-32 uses for its packet-driver stub.

```powershell
.\scripts\build-watt32.ps1                      # once; prints build\watt32
$env:WATT_ROOT = "$PWD\build\watt32"
.\scripts\build-guest-dos.ps1 -BuildId dev-dos-001
```

Releases (0.20.1+): `make-release.ps1` builds the DOS agent too and adds
`v9xremote-dos-<version>.zip` (the `build\dos-install` files, ready for a floppy
or shared folder) to `build\release` and `SHA256SUMS`. With no `WATT_ROOT`,
`WATT32` or `third_party\watt32` it runs `build-watt32.ps1` first, which is what
the release workflow does. `-SkipDos` leaves it out.

This compiles `src\common\*` + `src\guest-dos\*` with `wcc386 -bt=dos -mf`, links
with `wlink system dos4g` against Watt-32, and assembles `build\dos-install\`
with `V9XAGNT.EXE`, `DOS4GW.EXE`, `AGENT.INI`, `WATTCP.CFG`, `INSTALL.BAT`,
`V9XLOOP.BAT`, `README.TXT` and `SHA256.TXT`. There is no PE import audit (that check in
`build-guest.ps1` is Win32-specific).

## Deploy

1. Copy `build\dos-install\` into the DOS box (floppy image, shared folder, or an
   ISO you build from it) and run `INSTALL.BAT`.
2. Edit `C:\V9XREMOT\WATTCP.CFG` for the machine's IP (static or `my_ip = dhcp`).
3. Ensure a packet driver for the NIC loads in `AUTOEXEC.BAT` (e.g.
   `NE2000.COM 0x60 0x0A 0x300` for an 86Box NE2000), then add:

   ```
   SET WATTCP.CFG=C:\V9XREMOT
   C:\V9XREMOT\V9XLOOP.BAT
   ```

   `V9XLOOP.BAT` is the last line of `AUTOEXEC.BAT`: it runs the agent in the
   foreground and restarts it after a detached job. When upgrading from an
   older install, replace a `C:\V9XREMOT\V9XAGNT.EXE` line with it; left as it
   is, everything but detached exec still works.

## Ready-made 86Box test VM

A pre-built 86Box VM lives in the local 86Box VMs folder as `FreeDOS-Agent` (its own
`README.txt` has the full details). It is FreeDOS 1.3 pre-installed on a
`ym430tx` Pentium-MMX 200 with an `ne2kpnp` (Realtek RTL8019AS) NIC on SLiRP,
forwarding host TCP 9869 into the guest. The agent, `NE2000.COM`, `RSET8019.EXE`,
and mTCP diagnostics ride on `AGENT.ISO` (mounted as the guest's D: drive).

Launch it from 86Box Manager (it shows up as "FreeDOS-Agent"). First boot has two
one-time prompts that need a real keypress/decision at the window: a "CMOS
checksum error - press F1" (normal for a new VM) and a Windows Firewall prompt
(decline is fine - loopback is never firewalled, so `127.0.0.1:9869` works
regardless; only allow it to reach the guest from other LAN machines). Then at
the FreeDOS `C:\>` prompt run `D:` then `GO`, which installs the agent to
`C:\V9XREMOT`, loads the packet driver, and starts it on TCP 9869.

To rebuild the agent CD (`AGENT.ISO`), stage the `build\dos-install` package plus
`NE2000.COM`/`RSET8019.EXE`/mTCP tools and a `GO.BAT`, then generate the ISO with
Windows' built-in IMAPI2 (no external tools needed).

## Security

Protocol v1 is unauthenticated - anyone who can reach the port controls the box.
Keep the NIC on an isolated network (an 86Box SLiRP/NAT is ideal); never bridge
it onto an untrusted LAN or the internet. `allowed_client` in `AGENT.INI`
optionally restricts access to one source IP.

## Verify

The wire protocol is unchanged, so the fixture host tests
(`tests\host\Test-Protocol.ps1`) still cover the shared framing. End-to-end
against a live DOS VM (86Box with an NE2000 + packet driver, SLiRP/NAT):

```powershell
.\scripts\v9xctl.ps1 ping   -Host <ip>
.\scripts\v9xctl.ps1 info   -Host <ip>
.\scripts\v9xctl.ps1 exec   -Host <ip> --shell "dir C:\"
.\scripts\v9xctl.ps1 put    -Host <ip> local.bin C:\V9XREMOT\TEMP\up.bin
.\scripts\v9xctl.ps1 get    -Host <ip> C:\V9XREMOT\TEMP\up.bin back.bin
.\scripts\v9xctl.ps1 ls     -Host <ip> C:\
.\scripts\v9xctl.ps1 mkdir  -Host <ip> C:\V9XREMOT\TEMP\sub
```

(Check `scripts\v9xctl.ps1` / `AGENTS.md` for the exact verb and flag spellings.)
Confirm the put/get round-trip reports a matching CRC and leaves no stray
`V9XUP.TMP` / `V9XUP.BAK`.
