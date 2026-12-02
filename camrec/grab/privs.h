/*
 * privs - the privileges ft-camgrab holds while it sets up, and giving them up.
 *
 * Borrowing SteamVR's camera buffers takes CAP_SYS_PTRACE (ptrace_scope=1 keeps pidfd_getfd
 * from other processes of the same user), and the v4l2_dqbuf tracepoint takes CAP_PERFMON and
 * CAP_DAC_READ_SEARCH (its format file is root-only). They come from file capabilities
 * (camrec/install.sh sets them), or from sudo, which then drops to the user who ran it.
 * The same scheme as ft-camd (hands/camd/camd.c).
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Whether the process can set up: root through sudo, or the three capabilities. `why` says what's missing. */
bool privs_ready(char *why, size_t n);
/* Give them up for good. False if any are left: the caller must not go on. */
bool privs_drop(char *why, size_t n);

#ifdef __cplusplus
}
#endif
