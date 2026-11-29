/* Entry point and accept loop for the DOS agent.

   DOS is single-tasking, so this is deliberately simple: bring up the Watt-32
   stack, open one listening socket, and serve exactly one client at a time to
   completion before accepting the next. There are no threads, no connection
   pool, and no singleton mutex - the boot counter file is the only persistent
   state carried across restarts. The agent is launched from AUTOEXEC.BAT after
   the packet driver; see docs\dos-agent.md and packaging\dos\. */

#include <conio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dosagent.h"

/* One large static state block (~85 KiB of buffers). Fine under DOS/4GW's flat
   32-bit model; this is exactly why the protected-mode target was chosen over a
   real-mode one with 64 KiB segment limits. */
static V9xDos g_dos;

unsigned long v9x_dos_capabilities(const V9xDos *dos)
{
    return V9X_DOS_CAPABILITIES | (dos->looped ? V9X_CAP_EXEC_DETACH : 0ul);
}

/* A key typed at the console is read and dropped; Esc ends the agent. Keys
   the KEYS probe put in the BIOS buffer are for the next program, so the
   buffer is left alone until it is empty again (BIOS head 40:1Ah equals
   tail 40:1Ch). */
int v9x_console_esc(V9xDos *dos)
{
    if (dos->keys_pending) {
        if (*(volatile unsigned short *)0x41Aul !=
            *(volatile unsigned short *)0x41Cul) return 0;
        dos->keys_pending = 0;
    }
    return kbhit() && getch() == 27;
}

int main(void)
{
    int listener;
    int client;
    int waiting;
    unsigned long peer_ip;
    unsigned long ip;
    unsigned long allowed_ip = 0ul;
    int restrict_client;

    memset(&g_dos, 0, sizeof(g_dos));
    g_dos.socket = -1;
    g_dos.write_state.handle = -1;

    g_dos.boot_counter = v9x_dos_increment_boot_counter();
    v9x_log_set_boot(g_dos.boot_counter);
    g_dos.start_ms = v9x_dos_now_ms();
    v9x_dos_load_config(&g_dos);
    g_dos.looped = getenv(V9X_DOS_LOOP_ENV) != 0;
    v9x_log_line("agent-start");
    if (g_dos.looped) v9x_log_line("v9xloop");
    v9x_dos_ensure_install_id(&g_dos);

    if (!v9x_net_init()) {
        v9x_log_line("net-init-failed");
        return 1;
    }

    restrict_client = g_dos.allowed_client[0] != '\0';
    if (restrict_client) {
        allowed_ip = v9x_net_inet_addr(g_dos.allowed_client);
        if (allowed_ip == 0xfffffffful) {
            v9x_log_line("allowed-client-invalid");
            restrict_client = 0;
        }
    }

    for (;;) {
        listener = v9x_net_listen(g_dos.listen_port);
        if (listener < 0) {
            v9x_log_line("listen-failed");
            return 1;
        }
        v9x_log_line("listening");
        ip = v9x_net_local_ip();
        printf("V9x DOS agent on %lu.%lu.%lu.%lu:%u - Esc for a DOS prompt\n",
               (ip >> 24) & 0xfful, (ip >> 16) & 0xfful, (ip >> 8) & 0xfful,
               ip & 0xfful, (unsigned)g_dos.listen_port);
        for (;;) {
            /* Wait in slices so a person at the machine can take it back:
               Esc ends the agent and V9XLOOP.BAT drops to a prompt. */
            waiting = v9x_net_wait(listener, 250ul);
            if (waiting < 0) break;
            if (waiting == 0) {
                if (v9x_console_esc(&g_dos)) {
                    v9x_net_close(listener);
                    v9x_log_line("console-quit");
                    return V9X_DOS_EXIT_CONSOLE;
                }
                continue;
            }
            peer_ip = 0ul;
            client = v9x_net_accept(listener, &peer_ip);
            if (client < 0) break;
            if (restrict_client && peer_ip != allowed_ip) {
                v9x_log_line("client-rejected");
                v9x_net_close(client);
                continue;
            }
            v9x_log_line("client-connected");
            g_dos.socket = client;
            v9x_serve_client(&g_dos);
            v9x_files_disconnect(&g_dos);
            v9x_net_close(client);
            g_dos.socket = -1;
            v9x_log_line("client-disconnected");
            if (g_dos.console_quit) {
                v9x_net_close(listener);
                v9x_log_line("console-quit");
                return V9X_DOS_EXIT_CONSOLE;
            }
            if (g_dos.reboot) {
                v9x_net_close(listener);
                v9x_net_drain(1000ul);
                v9x_log_line("reboot");
                v9x_dos_reboot();
                /* Still here: the spawn failed. Listen again. */
                v9x_log_line("reboot-failed");
                g_dos.reboot = 0;
                listener = -1;
                break;
            }
            if (g_dos.handoff) {
                v9x_net_close(listener);
                v9x_net_drain(1000ul);
                v9x_log_line("handoff");
                return V9X_DOS_EXIT_HANDOFF;
            }
        }
        v9x_net_close(listener);
    }
}
