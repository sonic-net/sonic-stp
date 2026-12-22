/*
 * Copyright 2026 Nexthop Systems Inc. All rights reserved.
 * SPDX-License-Identifier: Apache-2.0
 *
 * -Wl,--wrap stubs for the two things the daemon does to the kernel.
 * Neither is on the config path under test.
 */

#include "stp_inc.h"

/* Opens a PF_PACKET tap per port: needs CAP_NET_RAW and a real ifindex,
 * and sys_assert()s on failure. */
int __wrap_stp_pkt_sock_create(INTERFACE_NODE *intf_node)
{
    intf_node->sock = -1;
    intf_node->ev = NULL;
    return 0;
}

/* The daemon drives linux bridge VLAN membership by shelling out to
 * /sbin/bridge. There is no bridge here, and the CIST teardown would fork
 * a shell per (vlan, port). The commands are kept, newest last, so a test
 * can check what the kernel would have been told. */
#define STPTEST_KERNEL_CMD_SLOTS 256
#define STPTEST_KERNEL_CMD_LEN 128

static char g_kernel_cmds[STPTEST_KERNEL_CMD_SLOTS][STPTEST_KERNEL_CMD_LEN];
static unsigned int g_kernel_cmd_count;

int __wrap_system(const char *command)
{
    unsigned int slot = g_kernel_cmd_count % STPTEST_KERNEL_CMD_SLOTS;

    snprintf(g_kernel_cmds[slot], STPTEST_KERNEL_CMD_LEN, "%s", command ? command : "");
    g_kernel_cmd_count++;
    return 0;
}

void stptest_reset_kernel_commands(void)
{
    g_kernel_cmd_count = 0;
}

const char *stptest_last_kernel_command_containing(const char *needle)
{
    unsigned int n = g_kernel_cmd_count < STPTEST_KERNEL_CMD_SLOTS ? g_kernel_cmd_count
                                                                   : STPTEST_KERNEL_CMD_SLOTS;
    unsigned int i;

    for (i = 0; i < n; i++)
    {
        unsigned int slot = (g_kernel_cmd_count - 1 - i) % STPTEST_KERNEL_CMD_SLOTS;
        if (strstr(g_kernel_cmds[slot], needle))
            return g_kernel_cmds[slot];
    }
    return "";
}

/* Error-level log lines the daemon wrote, newest last, so a test can check
 * that a scenario logs no error. Nothing is passed on to syslog. */
#define STPTEST_ERR_LOG_SLOTS 64
#define STPTEST_ERR_LOG_LEN 160

static char g_err_logs[STPTEST_ERR_LOG_SLOTS][STPTEST_ERR_LOG_LEN];
static unsigned int g_err_log_count;

int __wrap_applog_write(int level, const char *fmt, ...)
{
    va_list ap;

    if (level != APP_LOG_LEVEL_ERR)
        return 0;

    va_start(ap, fmt);
    vsnprintf(g_err_logs[g_err_log_count % STPTEST_ERR_LOG_SLOTS], STPTEST_ERR_LOG_LEN, fmt, ap);
    va_end(ap);
    g_err_log_count++;
    return 0;
}

unsigned int stptest_error_log_count(const char *needle)
{
    unsigned int kept = g_err_log_count < STPTEST_ERR_LOG_SLOTS ? g_err_log_count : STPTEST_ERR_LOG_SLOTS;
    unsigned int i, hits = 0;

    for (i = 0; i < kept; i++)
    {
        if (strstr(g_err_logs[i], needle))
            hits++;
    }
    return hits;
}

void stptest_reset_error_log(void)
{
    g_err_log_count = 0;
    memset(g_err_logs, 0, sizeof(g_err_logs));
}
