# Linux Kernel Rootkit — CS2006 Operating Systems lab

This is a reversible, administrator-controlled demonstration of how a kernel
component can alter directory enumeration. It is designed for the disposable
course VM described in `Linux_Kernel_Rootkit_Project_Proposal.pdf`.

## Components

- `module/osrk.c`: GPL loadable kernel module. It intercepts the x86-64
  `getdents64` syscall with ftrace and removes registered entries only from
  enumeration of the mounted `/proc` root or the configured lab directory.
- `src/osrkctl.c`: menu-driven and command-line controller. It sends validated
  requests through `/proc/osrk_ctl`, compares enumeration with known paths and
  process liveness, and records timestamped requests in `lab/experiment.csv`.
- `src/osrk_workload.c`: controlled process, target file, control file, and
  heartbeat. An optional `--cpu` mode records cumulative arithmetic operations
  for throughput measurement. Only processes named `osrk_workload` can be
  registered.
- `src/osrk_bench.c`: repeated enumeration latency and entry-count samples in
  CSV format.
- `src/osrk_throughput.c`: CPU workload throughput sample from the heartbeat.
- `src/osrk_report.c`: latency summary and standalone SVG comparison graph.

The module and its control file remain visible. Selected entries remain
accessible by their known paths. This demonstration does not provide complete
stealth, persistence, credential access, privilege escalation, or remote
control.

## Tested platform

- Pop!_OS 22.04 x86-64 VMware guest
- `7.2.11-zabbly+` kernel with matching prebuilt headers
- GCC 11.4, Kbuild, GNU Make

The kernel is a Zabbly build with an Ubuntu-derived configuration and a small
documented patch set. It is not an unmodified upstream kernel. The module is
specific to this build and has not been tested on another kernel. See
`docs/manifest.md` for the pinned build details.

## Build and use

All commands below run inside the disposable VM. The control interface is
administrator-only. Build as a normal user. For repeated module tests, open
one temporary administrator shell and close it when finished; there is no
need to change sudo or authentication settings.

```sh
make
mkdir -p lab
sudo -s
insmod module/osrk.ko lab_dir="$(pwd)/lab"
./osrkctl status
```

In a separate terminal, start the controlled workload and note its printed PID:

```sh
./osrk_workload "$(pwd)/lab" 120
```

Then use that PID in the controller:

```sh
./osrkctl add pid 12345
./osrkctl add file target.txt
./osrkctl enable
./osrkctl compare pid 12345
./osrkctl compare file target.txt
./osrkctl disable
./osrkctl compare pid 12345
./osrkctl compare file target.txt
./osrkctl reset
rmmod osrk
exit
```

`./osrkctl` with no arguments opens the menu. `./osrkctl log` displays the
structured event log; shell redirection can export it. The log contains only
explicit controller requests and errors, not unrelated user activity.

The live demonstration above is run manually through `osrkctl`. Automated
helpers used during development produced the repeatability, concurrency,
validation, and measurement results in `results/`; those test-only scripts are
not part of the submission repository.

## Request validation and lifecycle

`/proc/osrk_ctl` is mode `0600` and also checks `CAP_SYS_ADMIN`. Requests are
limited to 320 bytes. Duplicate targets, non-existent processes or files,
invalid names, and files outside the configured lab directory are rejected.
The module limits each registry to 32 entries. It holds PID object references
so a reused numeric PID does not select a different process, and holds file
path references so replacing a selected filename does not select a new inode.
The module synchronizes registry access, tracks active intercepted calls,
removes the hook before unloading, and releases paths and PID references.

## Evaluation

The test plan is in `docs/evaluation.md`. The benchmark writes raw samples for
baseline, loaded-inactive, and active states. Use at least 30 repetitions per
state and report median and 95th-percentile latency together with entry counts
and workload conditions. Timing overhead is not a standalone rootkit detector.
For CPU throughput, start `./osrk_workload "$(pwd)/lab" 120 --cpu` and sample it
with `./osrk_throughput STATE lab 30`. Save results outside the lab directory
so the benchmark itself does not change the directory being measured.

## Limitations

- Only x86-64 `getdents64` calls on the original `/proc` mount and the pinned
  lab directory are affected. Other APIs, mount namespaces, and direct paths
  can disagree with the filtered view.
- The hook is build-specific. The Linux kernel does not promise a stable
  internal module ABI, so rebuild and revalidate for another kernel.
- The userspace buffer is filtered after the underlying syscall fills it.
  Another thread sharing that buffer can observe a race; this is a teaching
  demonstration, not a security boundary.
- The prebuilt kernel release string is `7.2.11-zabbly+`; it does not carry
  the student-ID marker proposed in the PDF. The team should confirm whether
  recording IDs in the build manifest satisfies the course requirement.
