# Linux Kernel Rootkit: controlled enumeration study

CS2006 Operating Systems · Fall 2026

## Abstract

This project studies the trust boundary between kernel-supplied enumeration
and user-space monitoring. A loadable module filters selected directory
records from the x86-64 `getdents64` view of `/proc` and a dedicated lab
directory. A local administrator controller selects only course workloads and
test files, and a C workload supplies a heartbeat and known-path references.
The module does not remove the underlying objects. The evaluation records
before, during, and after observations, invalid requests, concurrent activity,
load/unload behavior, and enumeration latency.

## Environment and architecture

The VM is Pop!_OS 22.04 on x86-64, booted with the prebuilt
`7.2.11-zabbly+` kernel and matching headers. The pinned details are in
`manifest.md`.

| Component | Responsibility |
|---|---|
| `osrk.ko` | Registers the ftrace callback, owns target registries, filters the two documented `getdents64` views, and exposes `/proc/osrk_ctl`. |
| `osrkctl` | Validates command shape, sends privileged local requests, compares observations, and writes timestamped experiment records. |
| `osrk_workload` | Creates only laboratory objects and updates a one-second heartbeat. |
| `osrk_bench`, `osrk_throughput`, and `osrk_report` | Preserve latency and CPU throughput samples, compute median and 95th percentile, and render a comparison graph. |

The control file is mode `0600` and checks `CAP_SYS_ADMIN`. The module accepts
only a PID whose task name is `osrk_workload`, or a regular file immediately
under the configured lab directory. It stores a reference to the PID object
and file path. Matching both name/number and object identity prevents a
recreated file or reused numeric PID from becoming selected accidentally.
Registries are mutex-protected. Intercepted calls hold a module reference,
which prevents unload while filtering is in progress. Unload first stops new
redirections, unregisters ftrace, removes the control file, and frees all
target and path references.

## Demonstration observations

The initial active scenario selected one `osrk_workload` PID and
`target.txt`. Both disappeared from directory enumeration, while
`control.txt` stayed visible. Known paths to the selected objects remained
accessible, and the workload heartbeat advanced. Disabling restored both
listings. Duplicate, missing, malformed, and out-of-scope requests returned
errors. A normal user could neither read nor write the administrator-only
control file. Fifty consecutive load/unload cycles completed without an
observed failure. A 900-second concurrent run kept two directory readers, a
workload heartbeat, and repeated enable/disable requests active; it completed
without a reported reader error and unloaded cleanly. The current boot log
contained no kernel oops, panic, or general-protection-fault messages at the
end of that run.

The scripted multiple-target scenario selected two controlled PIDs and two
test files. Both files were omitted from enumeration while direct paths stayed
accessible. A short workload exited while its original PID object remained
registered, and the longer workload remained selected. Ten rapid disable and
enable cycles completed before final restoration.

Further validation rejected an unrelated PID, a path outside the lab
directory, an oversized request, and a duplicate enable request. After a
selected file was renamed and a new file took its name, the new object was
visible. Moving the original inode back under its selected name hid it again.
After the selected process exited, registration of the stale PID failed. The
module was unloaded after each scenario.

## Performance method

For each state (module absent, loaded but inactive, active), the C benchmark
opens and fully reads `/proc` and the lab directory 30 times. It records
nanoseconds and entry counts. `osrk_report` calculates the sample median,
nearest-rank 95th percentile, and median overhead relative to absent state.
Raw data, summary, and graph belong in `../results/`.

The first pilot run wrote its output into the lab directory, changing the
number of entries between states. Those pilot measurements are excluded from
the final comparison. The final run writes outputs elsewhere and checks entry
counts in each state.

The final run used a two-vCPU, approximately 4-GB VMware guest, one controlled
CPU workload, and two background directory readers at a 50-ms interval. Each
state used 30 complete enumeration samples for each directory and one 30-second
throughput sample. The raw files and graph are in
[the final run directory](../results/run-20261101-141454/).

| View | Absent median / p95 | Inactive median / p95 | Active median / p95 | Active median overhead |
|---|---:|---:|---:|---:|
| `/proc` | 304.0 / 3310.4 μs | 293.7 / 1971.2 μs | 426.6 / 1998.5 μs | 40.3% |
| Lab directory | 15.3 / 31.7 μs | 16.9 / 65.8 μs | 25.9 / 50.6 μs | 69.2% |

The lab directory held seven entries in the absent and inactive states, and
six in the active state because `target.txt` was omitted. `/proc` held roughly
377–380 entries across the run. The CPU workload completed 364.9, 367.5, and
364.5 million arithmetic operations per second in the absent, inactive, and
active states respectively. These small throughput differences and the large
p95 fluctuations cannot be attributed confidently to the module from this
single VM run; scheduling noise is one plausible contributor. No throughput
improvement or precise tail-latency effect is claimed. The active median
overheads reflect extra allocation, copying, registry checks, and filtering.

![Measured enumeration latency](../results/run-20261101-141454/latency.svg)

## Limits and interpretation

Only the documented `getdents64` views are filtered. Direct access by known
path, other enumeration APIs, other mount namespaces, and concurrent access
to a shared userspace buffer may reveal the underlying objects. This is a
reversible teaching prototype, not a complete stealth mechanism or a general
rootkit detector. Timing overhead measures cost; it cannot by itself establish
the presence or absence of a rootkit. The Zabbly module build is specific to
this kernel configuration and release suffix. The proposed student-ID marker
is recorded in the manifest rather than in the prebuilt kernel release string.

## References

1. CS2006 Operating Systems, *Fall 2026 Project Ideas and Requirements*.
2. Linux kernel documentation, [Building External Modules](https://docs.kernel.org/kbuild/modules.html).
3. Linux kernel documentation, [The /proc Filesystem](https://docs.kernel.org/filesystems/proc.html).
4. Linux kernel documentation, [Unreliable Guide to Locking](https://docs.kernel.org/kernel-hacking/locking.html).
5. Zabbly, [Linux stable kernel builds](https://github.com/zabbly/linux).
