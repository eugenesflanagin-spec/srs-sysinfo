/* runenv.h - where SRS is running: on the real PC, in a virtual machine, and / or inside a
 * Flatpak or Snap sandbox. Read-only and cheap (a few small files, one CPUID leaf); the answer
 * is worked out once and kept.
 *
 * Why it matters: in a virtual machine many readings show the virtual hardware or nothing
 * (sensors, SMART, memory modules), and a sandbox hides parts of the PC from SRS (the other
 * programs, the administrator prompt). SRS says so in plain words instead of showing empty
 * pages without a reason: the Overview banner, the classic main window's first line, the
 * Hypervisor item and the first lines of a saved report. SRS Burner (GPU Tuning) changes nothing inside a sandbox
 * (gtune_can_write in gpu_tune.c says why).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
 */
#ifndef RUNENV_H
#define RUNENV_H

enum { SRS_SB_NONE = 0, SRS_SB_FLATPAK, SRS_SB_SNAP };

typedef struct {
    int  vm;                /* 1 = in a virtual machine */
    char vm_name[80];       /* "QEMU / KVM", "VMware", "VirtualBox", ... ; "" when not a VM */
    char vm_cpuid[16];      /* x86: the hypervisor's CPUID signature, e.g. "KVMKVMKVM"; "" none */
    char vm_dmi[160];       /* "<sys_vendor> <product_name>" when it names a VM; "" otherwise */
    int  vm_flag;           /* /proc/cpuinfo has the "hypervisor" flag */
    int  xen_dom0;          /* the Xen control domain: runs on a hypervisor but is the host with the real hardware; vm = 0 */
    int  sandbox;           /* SRS_SB_* */
    char sb_name[32];       /* "Flatpak", "Snap"; "" none */
    char sb_app[128];       /* Flatpak app id / snap name; "" unknown */
    int  snap_classic;      /* a snap with classic confinement: packaged as a snap, not sandboxed */
} srs_runenv;

const srs_runenv *srs_runenv_get(void);

/* The notice lines, in plain words. which: 0 = virtual machine, 1 = sandbox. NULL when that
   does not apply. They end with "see what is limited" (the Hypervisor item has the list). */
const char *srs_runenv_notice(int which);

/* What is limited: NULL-terminated lists of short lines. vm: for a virtual machine;
   sandbox: for the sandbox SRS runs in (NULL when it runs in none). */
const char *const *srs_runenv_vm_limits(void);
const char *const *srs_runenv_sandbox_limits(void);

/* 1 when the administrator prompt (pkexec) cannot work: a Flatpak or strict Snap sandbox */
int srs_runenv_no_root(void);

/* 4.3 final review X4 / M2: a program of this same install, by its place and not by PATH: the file NAME in the folder of
   this program's own file (/proc/self/exe); NAME NULL = this program itself. When the running file was replaced (a package
   upgrade while SRS runs) the kernel adds " (deleted)" to the link: that is cut off, so the answer is the new file at the
   same path. 1 = out holds the absolute path of a regular file that may be run; 0 = there is none (out ""): the caller
   falls back to the program's name on PATH, or says so. Used by the autostart entries (tray, Boot Check) and by Boot
   Check's hand-over to srs-gui (the login step, the notification's "Open Boot Check") */
int srs_exe_beside(const char *name, char *out, size_t n);

#endif
