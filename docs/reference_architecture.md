# Kernel-Level Root Manager: Comparative Architecture Analysis

> Projects: KernelSU · APatch · SukiSU-Ultra

---

## 1. Hook Technology Generation Gap

| | KernelSU | APatch (via KernelPatch) | SukiSU-Ultra |
|---|---|---|---|
| **Primary Hook** | Syscall table patching + LSM hook patching | Inline kernel hook via KernelPatch | Syscall tracepoint marking |
| **Method** | Directly patches `sys_call_table` in memory via `ksu_patch_text()` | Patches arbitrary kernel functions at runtime (inline hook, no source needed) | Sets `TIF_SYSCALL_TRACEPOINT` flag on target processes |
| **LSM Support** | Yes — patches `security_hook_heads` at runtime, with Linux 6.12+ `static_calls_table` support | Delegated to KernelPatch | Not explicitly implemented |
| **Kernel Requirement** | Must be built into/alongside kernel source | **No kernel source needed** — patches running kernel binary | Must be built-in, but uses more selective process targeting |

### Generation Summary

- **1st Gen — KernelSU**: Requires kernel source integration. Patches `sys_call_table` at compile/load time.
- **2nd Gen — APatch**: KernelPatch uses inline hooks on compiled kernel binaries (no source required), similar to how rootkits operate at the binary level.
- **Between — SukiSU-Ultra**: Inherits KernelSU's LKM approach but replaces broad table patching with surgical `TIF_SYSCALL_TRACEPOINT` targeting per process.

### Key Source Files

| Project | File | Role |
|---------|------|------|
| KernelSU | `kernel/hook/arm64/syscall_hook.c` | Raw syscall table patching |
| KernelSU | `kernel/hook/lsm_hook.c` | Runtime LSM hook patching |
| KernelSU | `kernel/hook/syscall_hook_manager.c` | Tracepoint + hook orchestration |
| APatch | `app/src/main/cpp/uapi/scdefs.h` | Supercall UAPI (all commands) |
| APatch | `apd/src/supercall.rs` | Userspace supercall client |
| SukiSU-Ultra | `kernel/syscall_hook_manager.c` | Selective tracepoint marking |

---

## 2. Privilege Escalation Differences

All three ultimately call `prepare_creds()` → modify → `commit_creds()`, but the **path** and **authentication model** differ significantly.

### KernelSU — IOCTL + UID Identity

**Auth model**: Manager identified by `uid % PER_USER_RANGE`

```
Manager app
  → IOCTL: KSU_IOCTL_GRANT_ROOT
    → escape_with_root_profile()
        → prepare_creds()
        → set uid/gid/capabilities
        → commit_creds()
        → disable_seccomp()        // thread flag clear
        → setup_mount_ns()
```

**Key file**: `kernel/policy/app_profile.c`

---

### APatch — Syscall 45 + Secret Key

**Auth model**: Caller must supply a secret key as syscall argument

```
Manager app
  → syscall(45, key, SUPERCALL_SU, su_profile)
    → KernelPatch kernel component
        → validate key
        → escalate uid/gid/capabilities
        → switch SELinux context (scontext field)
```

**Key file**: `apd/src/supercall.rs`, `app/src/main/cpp/uapi/scdefs.h`

`su_profile` struct:
```c
struct su_profile {
    uid_t uid;
    uid_t to_uid;
    char scontext[SUPERCALL_SCONTEXT_LEN];  // first-class SELinux support
};
```

---

### SukiSU-Ultra — IOCTL + Enhanced Seccomp Handling

**Auth model**: Same UID-based identity as KernelSU, but seccomp teardown is more robust

```
Manager app
  → IOCTL (same interface as KernelSU)
    → escape_with_root_profile()
        → prepare_creds()
        → set uid/gid/capabilities
        → force CAP_DAC_READ_SEARCH on
        → commit_creds()
        → disable_seccomp()        // with spinlock on sighand
        → su_mount_ns()
```

**Key file**: `kernel/app_profile.c` lines 107–150

`disable_seccomp()` improvement:
```c
static void disable_seccomp(void) {
    spin_lock_irq(&current->sighand->siglock);   // race-safe
    clear_syscall_work(SECCOMP);
    current->seccomp.mode = 0;
    current->seccomp.filter = NULL;
    spin_unlock_irq(&current->sighand->siglock);
}
```

---

### Escalation Comparison Table

| | KernelSU | APatch | SukiSU-Ultra |
|---|---|---|---|
| **Auth mechanism** | UID % PER_USER_RANGE | Secret key in syscall arg | UID % PER_USER_RANGE |
| **Communication** | Anonymous inode IOCTL | Syscall 45 directly | Anonymous inode IOCTL |
| **SELinux** | Secondary / manual | First-class (`scontext` field) | Secondary / manual |
| **Seccomp teardown** | Thread flag clear | Delegated to KernelPatch | Spinlock-protected |
| **CAP handling** | From profile | From profile via KP | Profile + forced `CAP_DAC_READ_SEARCH` |
| **Mount NS** | `setup_mount_ns()` | Delegated | `su_mount_ns()` |

---

## 3. Research Entry Point Suggestions

Recommended learning path from shallow to deep:

### Stage 1 — Understand the Communication Contract *(Start Here)*

These files define the full API surface without requiring kernel internals knowledge.

- `APatch/app/src/main/cpp/uapi/scdefs.h`
  — All supercall command codes and data structures in one clean header
- `KernelSU/kernel/include/uapi/supercall.h`
  — IOCTL command definitions; compare design philosophy vs APatch's syscall approach

**Goal**: Understand what operations are exposed to userspace and how authentication is modeled.

---

### Stage 2 — Privilege Escalation Core *(Most Transferable)*

- `SukiSU-Ultra/kernel/app_profile.c` lines 107–150
  — Cleaner implementation than KernelSU; good reference for `prepare_creds()` flow
- `KernelSU/kernel/policy/app_profile.c`
  — Cross-reference to see design evolution

**Goal**: Understand the `prepare_creds()` → modify → `commit_creds()` pattern, why seccomp must be cleared, and how mount namespaces are escaped.

---

### Stage 3 — Hook Mechanisms *(Most Complex)*

Read in this order:

1. `SukiSU-Ultra/kernel/syscall_hook_manager.c`
   — Tracepoint-based approach; easier to reason about than table patching
2. `KernelSU/kernel/hook/arm64/syscall_hook.c`
   — Raw `sys_call_table` patching via `ksu_patch_text()`
3. `KernelSU/kernel/hook/lsm_hook.c`
   — Runtime LSM hook list patching, including Linux 6.12+ static calls handling
4. **KernelPatch** repo *(not included, download separately)*
   — APatch's actual hook layer; study inline hooks on binary kernel

**Goal**: Understand the tradeoffs between source-based patching, table patching, and binary inline hooking.

---

### Stage 4 — KPM Dynamic Module System *(Most Advanced)*

Unique to SukiSU-Ultra:

- `SukiSU-Ultra/kernel/kpm/kpm.h`
  — Module lifecycle: load / unload / control / list
- `SukiSU-Ultra/kernel/kpm/super_access.c`
  — Runtime struct member offset introspection via `DYNAMIC_STRUCT_BEGIN` macros; handles kernel version differences automatically

**Goal**: Understand how to build kernel extensions that work across kernel versions without recompilation.

---

## Overall Recommendation

If designing something new:

| Goal | Best Reference |
|------|---------------|
| No kernel source requirement | APatch / KernelPatch (inline hook approach) |
| Clean auth model | APatch (key-based vs UID-based) |
| SELinux-aware escalation | APatch (`su_profile.scontext`) |
| Dynamic kernel extensibility | SukiSU-Ultra KPM system |
| Broadest kernel version support | SukiSU-Ultra (dynamic struct introspection) |
