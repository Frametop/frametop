#define _GNU_SOURCE

#include "privs.h"

#include <errno.h>
#include <grp.h>
#include <linux/capability.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <unistd.h>

#ifndef CAP_PERFMON
#define CAP_PERFMON 38
#endif

static bool have_caps(void)
{
    struct __user_cap_header_struct h = { _LINUX_CAPABILITY_VERSION_3, 0 };
    struct __user_cap_data_struct d[2];

    if (syscall(SYS_capget, &h, d) < 0)
        return false;

    uint64_t eff = d[0].effective | (uint64_t)d[1].effective << 32;
    uint64_t need = 1ull << CAP_SYS_PTRACE | 1ull << CAP_PERFMON | 1ull << CAP_DAC_READ_SEARCH;

    return (eff & need) == need;
}

bool privs_ready(char *why, size_t n)
{
    if (geteuid() != 0) {
        if (have_caps())
            return true;
        snprintf(why, n, "no privileges to borrow SteamVR's camera buffers: run camrec/install.sh "
                         "(it sets ft-camgrab's capabilities; a rebuild clears them)");
        return false;
    }

    const char *uid = getenv("SUDO_UID"), *gid = getenv("SUDO_GID");

    if (!uid || !gid || atoi(uid) == 0) {
        snprintf(why, n, "started as root without sudo from a user's account: ft-camgrab drops to "
                         "the user who ran sudo once it's set up");
        return false;
    }

    return true;
}

static bool drop_root(char *why, size_t n)
{
    uid_t uid = (uid_t)atoi(getenv("SUDO_UID"));
    gid_t gid = (gid_t)atoi(getenv("SUDO_GID"));

    if (setgroups(0, NULL) < 0 || setresgid(gid, gid, gid) < 0 || setresuid(uid, uid, uid) < 0) {
        snprintf(why, n, "dropping root: %s", strerror(errno));
        return false;
    }

    if (setuid(0) == 0 || geteuid() == 0) {
        snprintf(why, n, "dropping root failed");
        return false;
    }

    return true;
}

static bool drop_caps(char *why, size_t n)
{
    struct __user_cap_header_struct h = { _LINUX_CAPABILITY_VERSION_3, 0 };
    struct __user_cap_data_struct d[2];

    memset(d, 0, sizeof(d));

    if (syscall(SYS_capset, &h, d) < 0) {
        snprintf(why, n, "dropping capabilities: %s", strerror(errno));
        return false;
    }

    prctl(PR_CAP_AMBIENT, PR_CAP_AMBIENT_CLEAR_ALL, 0, 0, 0);

    if (have_caps()) {
        snprintf(why, n, "dropping capabilities failed");
        return false;
    }

    return true;
}

bool privs_drop(char *why, size_t n)
{
    if (!(geteuid() == 0 ? drop_root(why, n) : drop_caps(why, n)))
        return false;

    prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0);
    return true;
}
