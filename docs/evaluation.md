# Evaluation protocol

## Manual demonstration

Use the commands below for the live demonstration. The project is operated
manually through `osrkctl`; automated helpers were used only during testing
and are not included in the submission repository.

In terminal 1, build the project and load the module from the project
directory:

```sh
cd ~/dev/OS_Rootkit_Project
make
mkdir -p lab
sudo -s
insmod module/osrk.ko lab_dir="$(pwd)/lab"
./osrkctl status
```

In terminal 2, start the controlled workload and note the `workload_pid` it
prints:

```sh
cd ~/dev/OS_Rootkit_Project
./osrk_workload "$(pwd)/lab" 120
```

Before changing visibility, show the PID in `/proc` and `target.txt` in the
lab directory. In terminal 2, replace `12345` with the printed PID:

```sh
PID=12345
ls /proc | grep -x "$PID"
ls lab
```

Then, in terminal 1, replace `12345` with the same printed PID and register
the two targets:

```sh
PID=12345
./osrkctl add pid "$PID"
./osrkctl add file target.txt
./osrkctl enable
./osrkctl status
./osrkctl compare pid "$PID"
./osrkctl compare file target.txt
```

In terminal 2, check that the entries are omitted from listings while known
paths and the workload remain available:

```sh
PID=12345
ls /proc | grep -x "$PID" || echo "PID omitted from listing"
ls lab
cat lab/target.txt
cat lab/heartbeat.txt
sleep 2
cat lab/heartbeat.txt
```

Finally, in terminal 1, restore normal visibility and unload the module:

```sh
./osrkctl disable
./osrkctl compare pid "$PID"
./osrkctl compare file target.txt
./osrkctl reset
rmmod osrk
exit
```

## Automated validation

The following checklist records the additional repeatable validation performed
beyond the live demonstration. Its results are included in the report and
`results/` evidence files.

1. Start from a clean VM snapshot and record `uname -r`, the kernel config
   checksum, compiler, and relevant module-signing settings.
2. Run `osrk_workload` for the test duration. Record its PID, heartbeat, and
   the `target.txt` and `control.txt` files.
3. Record baseline enumeration with the module absent. Load the module but
   leave it inactive; record the same views. Register only the controlled PID
   and `target.txt`, enable the module, and record the active views.
4. Check that the target PID and file are omitted, controls remain visible,
   direct paths and heartbeat still work, and disablement restores listing.
5. Attempt malformed, duplicate, stale, unauthorized, and out-of-scope
   requests. Check error codes and unchanged state.
6. Run concurrent readers and controller changes for 15 minutes. Repeat 50
   load/unload cycles from a clean state. Check for oops, deadlock, failure to
   unload, or residual control file.
7. Take at least 30 latency samples per state for `/proc` and the lab
   directory. Save CSV outside the lab directory. Use the `--cpu` workload
   mode and `osrk_throughput` to sample throughput. Report median and 95th
   percentile, raw CSV, entry counts, workload conditions, and any regressions.
   Repeat on a second kernel only after separate build
   and interface validation.

Known-path access and a test-workload heartbeat are experimental references,
not a general rootkit detector. Latency is a performance measurement and must
not be presented as proof of concealment or absence of a rootkit.
