# Build manifest

| Item | Pinned value |
|---|---|
| Guest | Pop!_OS 22.04 LTS, VMware, x86-64 |
| Kernel | `7.2.11-zabbly+` |
| Kernel package | `7.2.11-amd64-202610151432-ubuntu22.04` |
| Kernel configuration SHA-256 | `749c5e767d2f179548938af9fb8bf60298a0aaf129836427d54d3abf265db400` |
| Compiler | GCC 11.4.0 (`Ubuntu 11.4.0-1ubuntu1~22.04`) |
| Build system | Kbuild through `/lib/modules/7.2.11-zabbly+/build` |
| Module signing | `CONFIG_MODULE_SIG=y`, `CONFIG_MODULE_SIG_FORCE` disabled |
| Feature dependencies | procfs, kprobes, dynamic ftrace with registers |
| BTF | Not embedded in the external module because `vmlinux` was unavailable to Kbuild |

Group IDs from the proposal: 24K-2034, 24K-2000, 24K-2039. The release
string cannot include these markers without rebuilding or repackaging the
prebuilt kernel. The module source and this manifest identify the project.
