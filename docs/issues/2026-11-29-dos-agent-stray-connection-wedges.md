# DOS agent: a stray connection after a short-lived call can hold the only client slot

Status: fixed by building against upstream Watt-32 (commit 9dab1c2, scripts\build-watt32.ps1), which releases do from 0.20.1; the stray connection itself still occurs under SLiRP and is now closed at once
Date: 2026-11-29

## Resolution (2026-11-29)

Built against upstream Watt-32 at `9dab1c2` instead of the older local tree,
the same 0.20.0 source answered 7 and then 12 back-to-back one-call `v9xctl`
runs with no failure. The stray connection still arrived (13 connects for 12
calls), but the agent logged its connect and disconnect in the same
millisecond and carried on. The hang was in the older Watt-32's send path.
Releases from 0.20.1 build Watt-32 from that commit (`make-release.ps1` and
the release workflow run `scripts\build-watt32.ps1`). A dev tree that points
`WATT_ROOT` at an older Watt-32 still has the hang; build `build\watt32`
instead.

## Symptom

Testing 0.20.0 in the `FreeDOS-Agent` 86Box VM (FreeDOS 1.3, ISA NE2000,
SLiRP forwarding host 9889 to guest 9869) with `v9xctl`, one call per
connection. Some seconds (3 to 11) after a call finishes, `AGENT.LOG` shows
a further `client-connected` that no host process made. Step logging showed
that connection delivering a HELLO, and the agent then never returning from
`send()` for the HELLO reply. With the slot held, the next real call is reset
or times out (`v9xctl` exit 20), and so is every call after it.

The 0.19.0 DOS agent, built from `b51c8bd` against the same Watt-32, shows the
same trailing connection. PR 2 did not introduce it. The contributor drove the
agent with their own client and did not hit it.

Not seen when the host keeps one connection open: the 0.20.0 live test (19
checks: exec, put/get, every probe, keys, the detached handoff and reconnect,
warm reboot and reconnect) passed that way, using `mcp\v9x_mcp.py`'s
`V9xClient`.

## What is known

- Nothing on the host connects to the port on its own: 90 s of `netstat`
  with the VM idle showed no new connection. The stray follows a real call.
- A replayed connection from SLiRP is the likeliest source (the HELLO matches
  `v9xctl`'s 12-byte HELLO); not proven.
- Watt-32's blocking `sock_write()` loops for as long as `tcp_write()` takes
  nothing and `tcp_tick()` keeps the socket. `tcp_write()` takes nothing
  outside ESTABLISHED, while `send()` lets CLOSE_WAIT through, so a peer
  that sends and then closes can spin it forever. A local patch for that
  (return when `tcp_write()` takes nothing outside ESTABLISHED), plus making
  the client socket non-blocking with a 30 s send deadline, did not cure the
  stray: the agent still stopped inside `send()`. Both were reverted.
- The agent's 120 s idle drop and 30 s stall drop do not help while it is
  stuck inside `send()`.

## What would help

1. Watt-32 debug build (`USE_DEBUG`, `SOCK_DEBUGF`) to see the stray
   socket's TCP state and where `send()` loops.
2. Reproduce with a real NIC (no SLiRP), or 86Box with a bridged/pcap
   network, to tell an emulator artefact from an agent problem.
3. If SLiRP, check whether a slower SYN-ACK from the agent (it polls the
   stack in 250 ms slices) triggers a SYN retransmit that Watt-32 accepts as
   a second connection after the first has closed.

## Related

- [docs/dos-agent.md](../dos-agent.md)
- GitHub PR 2 (DOS handoff and probes), in 0.20.0
