# gm86x command tools

The I2C and UVC tools share the same command implementation.

Commands require GMSL protocol version 2 (MAGIC 0x47). Version 1 status
numbers are incompatible and are not decoded. Error output includes the original
8-bit module code; the post-processor chip's own response codes are separate.

When the selected device is in BOOT (recovery) mode, the tools print a warning
to stderr before running the command. BOOT supports only a limited command set.
On firmware supporting BOOT serial reads, the serial is `BAD` followed
by the chip's 12-byte UID in uppercase hexadecimal, in UID address order. This
is a recovery identifier, not the normal camera serial. Older BOOT firmware may
not support reading it. Help, version and offline commands do not access a device.

`isp-get-version` displays the current ISP version and, when provided by the
MCU firmware, its configured `expected_version`. Older firmware and ISP models
without a configured expected version display only the current version.
`get-hw-info` also displays the current ISP version and the expected version
when available. It reports `ISPVersion` as unavailable if the device has no
version, the ISP is not ready, or the firmware does not support the command.

`temp-read left` reads the cached temperature. Use `temp-read left 1` to also
show the supported minimum and maximum, in hundredths of a degree Celsius.
Omitting the optional argument or specifying `0` retains the original response.
The range option requires updated MCU firmware.

## AEC diagnostics

```sh
gm86x_cmd_i2c_tools de100-dump-aec        # both channels
gm86x_cmd_i2c_tools de100-dump-aec 1      # channel 1 only
gm86x_cmd_uvc_tools de100-dump-aec 2      # channel 2 only
```

The command uses the standalone `DE100_AE_DUMP` GMSL command (`0x47`), not
`PERCIPIO_DEBUG` or individual host-side register requests. It requires updated
MCU firmware and the matching DE100 patch containing the AE debug snapshot.
Older or mismatched patches cannot be detected automatically and may return
misleading data. This read-only debug operation does not require
`percipio-debug-unlock`.

The output includes target and measured luma, exposure, gain, stability,
thresholds, sorted block bounds, ratio and convergence mode. Exposure and gain
include their raw fixed-point values and scaled values. Debug values marked
unavailable were not produced in the last processed frame. The MCU retries
inconsistent debug snapshots and reports an error if it cannot obtain one.
Ordinary software-register values are sampled separately and need not belong to
the same frame as the snapshot. Sequential register reads are not hardware-atomic.
The operation temporarily holds the DE100 I2C bus lock while reading.

### Recording and offline replay

```sh
gm86x_cmd_i2c_tools --sn CAMERA_SN de100-record-aec all --output capture.csv \
  --count 120 --interval-ms 500 --device CAMERA_SN --firmware VERSION --sensor ar0145
# Open tools/aec_viewer.html locally in a browser and select capture.csv.
```

`de100-record-aec` also works with the full UVC tool. The channel argument is
`1`, `2`, or `all` (default). `--count` is the number of cycles (default 100),
and `--interval-ms` is the minimum time between cycle starts (default 500 ms).
Both must be positive. Channels are read sequentially; if reading takes longer
than the interval, the next cycle starts after the preceding one finishes.
Each completed cycle prints `AEC < completed/total` to stderr after all selected
channels have been saved.
Choose an interval based on measured latency and impact on camera operation.
Linux I2C holds its advisory bus lock for the entire recording.

The output is a versioned CSV containing all 46 raw unsigned 32-bit response
fields, channel, cycle, host Unix start time, monotonic elapsed time, read
duration, requested interval and cycle count. `--device`, `--firmware` and
`--sensor` are optional operator-supplied labels, not verified device identity.
Existing files are rejected. Each completed sample is flushed; an error stops
the command with a nonzero exit status and leaves the completed samples in the
file. The viewer warns when the number of rows does not match the requested
cycles and channels. An interrupted or incomplete recording is not a
successful capture.

The offline viewer requires no network or external libraries. It shows curves
and replays samples using host elapsed time; channel selection is independent.
The chart legends show selected-sample values and let users toggle individual
curves, making overlapping series easier to distinguish. Brightness values are
raw; exposure, gain and ratio values are scaled as described below. Ratio chart
event markers remain visible when the ratio curve is hidden.
Ratio is decoded as signed S.6 only when its validity bit is set. Exposure and
gain are scaled according to their respective fixed-point formats. The raw CSV
is also suitable for spreadsheet analysis. Read duration is observable, but
sampling is not frame-synchronous: ordinary software registers and the DEBUG
snapshot are read separately, individual register reads are not hardware-atomic,
and two channels are sampled at different times. `nFrameCnt` is not a global
frame number and `DEBUG_SEQ` cannot establish the number of missed frames.
Matching MCU and DE100 patch builds are required; the protocol does not verify
patch identity, so mismatched builds can produce misleading data.

The viewer plots signed luma error with the configured stable/unstable
thresholds and exposure and gain with their configured upper limits. It reports
the number of host samples in each threshold range and at each limit, including
samples below target with both exposure and total gain at their limits. These
are sample counts, not frame percentages or a diagnosis of the cause. The
stability flag depends on previous state and scene detection, not just the
displayed thresholds; a calculated ratio does not imply a hardware change.
Small-highlight detection is shown as enabled only when the AE mode is not
manual and the new-average and automatic-target modes are both enabled.
`global_avg` is the firmware output and is not necessarily an independently
measured full-frame average. The current CSV does not include 5x5 block values,
weights, or attention flags. Missing or invalid optional limit and threshold
columns are displayed as unavailable. Wall-clock timestamps before 2020, more
than one day ahead of the browser clock, or diverging by over five seconds from
elapsed time are flagged; playback continues to use monotonic elapsed time.

To run the viewer regression tests, serve this directory locally and open
`tools/tests/aec_viewer_test.html`; the result should read `PASS`. The HTTP
origin is needed to exercise the online preview message path.

## Linux I2C HTTP service

The full Linux I2C tool can hold one device connection and execute HTTP jobs
sequentially. It requires `python3` at runtime; the standard-library service
code is embedded in the binary. The upgrade-only and UVC tools do not support
this mode.

```sh
gm86x_cmd_i2c_tools --sn CAMERA_SN --server 0.0.0.0 8080
```

The IPv4 bind address and port are required after `--server`. Device selection
and global options such as `--buffer-updates` are fixed at server
startup; job arguments are command-specific, not global options. The I2C
advisory lock is held for the life of the service.

**Security:** HTTP has no authentication or encryption. Any reachable client
can run all commands, including firmware updates, register writes and resets,
and read or overwrite files accessible to the service account through command
arguments. Bind to a trusted interface, use a firewall or an SSH tunnel, and
run under a minimally privileged account. Do not expose this service to the
internet or untrusted networks.

API (HTTP/1.0 or HTTP/1.1; JSON requests use `Content-Type: application/json`):

1. `POST /jobs` with `{}` creates a job and returns its `id`.
2. Before starting, optionally upload each input file using
   `PUT /jobs/<id>/files/<name>` with `Content-Type: application/octet-stream`.
3. `POST /jobs/<id>/run` with `{"command":"de100-dump-aec","args":["1"]}`
   queues the command. Only one job executes on the device at a time.
4. `GET /jobs/<id>` returns `pending`, `queued`, `running`, `succeeded` or
   `failed` (or `stopped` for an interrupted AE recording), an error message, and the last 8192 bytes of stdout/stderr decoded
   as UTF-8. Poll until the job finishes; disconnecting a client does not cancel it.
   For a running `de100-record-aec` job, `POST /jobs/<id>/control` with
   `{"action":"pause"}`, `{"action":"resume"}`, or `{"action":"stop"}`
   requests control. Status fields `control` and `control_ack` distinguish a
   requested action from one observed by the recorder.
5. `GET /jobs/<id>/files` lists regular files, including `__stdout` and
   `__stderr`. `GET /jobs/<id>/files/<name>` downloads a file as binary.
   `GET /jobs/<id>/files/<name>/chunks/<offset>` reads up to 65536 bytes
   starting at a decimal byte offset. It returns JSON fields `offset`,
   `next_offset`, `size` (the file size observed at open), and `data`
   (base64). An offset beyond the current size returns HTTP 416.
   `DELETE /jobs/<id>` removes a pending or finished job and its files;
   queued/running jobs cannot be deleted.

For example, from a client with `curl` and Python:

```sh
base=http://192.168.1.10:8080
id=$(curl -sS -H 'Content-Type: application/json' -d '{}' "$base/jobs" | python3 -c 'import json,sys; print(json.load(sys.stdin)["id"])')
curl -sS -H 'Content-Type: application/json' -d '{"command":"de100-record-aec","args":["1","--output","capture.csv","--count","120","--interval-ms","500"]}' "$base/jobs/$id/run"
curl -sS "$base/jobs/$id"
# After state becomes succeeded:
curl -sS -o capture.csv "$base/jobs/$id/files/capture.csv"
```

For a file update, create a new job, upload the input before starting, and
poll for completion as above:

```sh
id=$(curl -sS -H 'Content-Type: application/json' -d '{}' "$base/jobs" | python3 -c 'import json,sys; print(json.load(sys.stdin)["id"])')
curl -sS -X PUT -H 'Content-Type: application/octet-stream' --data-binary @firmware.bin "$base/jobs/$id/files/fw.bin"
curl -sS -H 'Content-Type: application/json' -d '{"command":"update-sys-file","args":["fw.bin"]}' "$base/jobs/$id/run"
```

Relative command paths resolve inside that job's directory. Upload/download
names must be flat ASCII
names consisting of letters, digits, `_`, `-`, and `.` and start with a
letter, digit or `_`; nested paths and the reserved names `__stdout` and
`__stderr` cannot be uploaded. Other server-side paths can still be passed
directly to commands, but cannot be downloaded through this file API.
Uploads are limited to 16 MiB each, JSON bodies to 64 KiB, and the service
holds at most 100 jobs until deleted. The service prints the temporary job
directory at startup. Job state is not recovered after restart; files are
retained on disk unless the job was deleted. Interrupting the service can
interrupt an active device operation, including an update.

### Local browser client

On the client computer, run the standard-library Python web client:

```sh
python3 tools/http_client.py --device http://192.168.120.121:8080
```

Open the printed `http://127.0.0.1:8765/` address. Choose an operation from
the device, AE, register, camera configuration, or firmware tabs and fill in
its fields. Each execution creates a job automatically; update forms upload
the selected file before starting. The advanced tab accepts other commands,
JSON argument arrays, and optional uploads. Writes and updates require
confirmation. The command is submitted once; status and output refresh while
the job is queued or running and stop refreshing when it finishes. Job files can be
downloaded or deleted. The recording subtab under AE diagnostics shows
progress, automatically requests a CSV download on success, and loads the
result into the curve viewer with per-channel summary statistics. If the
browser blocks the download, use the download button. Failed captures are not
automatically treated as complete; partial files can be retrieved explicitly.
The viewer also accepts previously saved CSV files. Job IDs are retained in
the browser's local storage, but the device service does not restore jobs
after a restart. Use `--port 0` to choose an available local port, or specify
another port explicitly.

The AE diagnostics tab can read or set the DE100 AE enable state (`1` enabled,
`0` disabled). This is a shared switch, not a per-channel control. Enabling
previously disabled AE reinitializes exposure and gain through the firmware.
Read the enable state again after setting it to verify the change.

The tab can also read or set the DE100 target brightness (decimal
0–1023). It uses the current AE reference sensor, not an independently
selected channel. Read it again after setting it to verify the value. The
corresponding raw `nTargetY` in the DE100 dump is four times this value.
Commands are serialized: an AE enable or target change submitted during an AE recording
will not execute until the recording ends, including while it is paused.
Restart the local browser client after updating its HTML, then reload the page.

The HTTP job service does not currently capture video. On the camera host,
inspect `v4l2-ctl -d /dev/video2 --all` and
`v4l2-ctl -d /dev/video2 --list-formats-ext` before capturing. For a single
frame in the currently configured format, stop other users of that video
node and run `v4l2-ctl -d /dev/video2 --stream-mmap --stream-count=1
--stream-to=frame.raw`, then copy `frame.raw` to the client with `scp`.
The output may be raw pixels rather than a browser-viewable image; interpreting
it requires the actual pixel format, dimensions, stride and bit depth.
Capturing or previewing may occupy the video node and interfere with other
stream users; no image/AE frame synchronization is implied.

The separate online AE recording subtab incrementally reads the growing CSV
and updates the graphs while recording. The preview retains the latest 1200
samples; the complete CSV remains on the device service and is downloaded and
analyzed after successful recording. Reloading an active tab re-reads the
recording from the beginning. Online recording requires a device service
rebuilt with the chunk API; if the API is unavailable, the recording can
still finish and the complete CSV can be downloaded. Sampling, transport and
UI refresh introduce latency, and the device executes jobs sequentially.
Pause and stop take effect between complete sampling cycles; an in-flight
device read cannot be interrupted. Pausing keeps the job and device connection
occupied. Resuming continues the same recording and elapsed time includes the
pause. Stop returns a `stopped` state and retains a partial CSV, which is not
treated as a complete recording. If the last cycle finishes before the stop
request is observed, the job may instead succeed. Closing the browser does
not stop recording.

The client listens only on localhost and forwards requests to the single
device configured at startup. It does not add authentication or encryption to
the device service: both endpoints must be used only in a trusted environment.
Closing the browser or client does not cancel a running device job.

## Linux I2C locking

The I2C tool acquires an exclusive, nonblocking `flock(LOCK_EX | LOCK_NB)` on
the opened `/dev/i2c-*` device before any transfer and holds it for the entire
command, including file updates. If locking fails, the command exits immediately
with an error identifying the bus and the reason. Closing the device releases
the lock automatically.

This is an advisory, bus-wide lock: other programs must use the same locking
convention. It does not prevent access by programs that ignore the lock or by
kernel drivers. Stop conflicting camera applications/services before updating
firmware.

## Optional I2C wait state

The full and upgrade tools support `--wait-state 1` for firmware advertising
wait-state support. The option enables the device's `WAIT_STATE` register and
reads the response directly instead of polling `TX_READY`; `--wait-state 0`
disables the device mode and uses polling. Without the option, the tool uses
polling and does not change the device setting. The device setting persists
until changed or reset; the tool does not restore it on exit.

```sh
gm86x_cmd_i2c_tools --wait-state 1 get-hw-info
gm86x_cmd_i2c_tools --wait-state 0 get-hw-info
```

The option applies only to the selected device, after serial-number discovery.
Older firmware without the capability flag is rejected before the setting is
written. The master, GMSL bridge and any UVC forwarding path must support clock
stretching for the full command duration. The tool cannot extend their timeout:
UVC control transfers currently time out after 2 seconds. Poll retry and interval
options do not control this timeout. On timeout, the command may still be running,
and SCL may remain low until it finishes or the device is reset.

On one Jetson/MAX9296A test setup, the bridge's original 32 ms timeout returned
an all-`0xff` response header; with that timeout temporarily disabled, a 50 ms
wait succeeded but a 1000 ms wait timed out in the Tegra I2C driver after about
110 ms. These are setup-specific observations, not guaranteed limits. Use
polling (`--wait-state 0`) unless the entire path supports the command duration;
changing a bridge timeout can affect other devices and bus recovery.

## Selecting a camera by serial number

Both full and upgrade-only tools accept global options before or after the command.
Use `--` after the command to treat the remaining arguments literally.
For example, `--sn <serial>` selects a camera by serial number.
It matches the camera serial returned by `read-sn`, exactly and case-sensitively,
not the USB descriptor serial. For example:

```sh
gm86x_upgrade_i2c_tools --sn 207000160583 get-hw-info
gm86x_upgrade_i2c_tools get-hw-info --sn 207000160583
gm86x_upgrade_i2c_tools --list-devices
```

For example:

```text
Devices (1):
`-- USB index 0
    |-- Bus: 4
    |-- Address: 10
    `-- SN: SN123
```

I2C scans all discovered GM800 devices; with `--scan 0`, it verifies the
manually specified bus and address instead. UVC scans devices matching the
configured VID/PID; `--sn` and an explicit `--index` cannot be combined.
I2C discovery identifies each GMSL group by its `GM800 IR_L` subdevice, not by
its `/dev/videoN` number. It accepts IR_L at either the start or offset two of
each four-alias group: `0066` or `0068` maps to MCU address `0x1a`, and `006a`
or `006c` maps to `0x1b`. Each four-alias step advances the MCU address by one.
For example, `GM800 IR_L 9-0068` selects bus 9 and address `0x1a`. These
addresses depend on the host's alias configuration; use
`--scan 0 -b <bus> -a <addr>` for a different layout.
`--list-devices` lists candidates with their camera serial numbers and
I2C bus/address or USB index; it cannot be combined with a command, `--sn`,
or a UVC `--index`. With I2C `--scan 0`, it lists the specified bus/address only.
Unreadable candidates are listed with an error and cause a nonzero exit.
All candidates must be readable. No match, duplicate matches, or a read failure
aborts before the command executes; an unmatched serial or USB index prints the
candidate list to stderr. The selected device is reopened and its
serial verified again before the command; avoid connecting or disconnecting
devices during selection. Offline commands cannot be combined with `--sn`.
Without `--sn`, existing device selection is unchanged.

## Building

CMake 3.16+ and a C++20 compiler are required. zlib is optional.
Linux UVC support additionally requires libusb-1.0 development files.
CMake checks whether zlib can compile and link with the selected toolchain.
If it is missing or incompatible, tools still build with raw ZIP download support,
but `.xml` output and printing XML report an explicit error before downloading.
Cross builds should provide zlib for the target architecture, not the host.
Use `-DCMAKE_DISABLE_FIND_PACKAGE_ZLIB=TRUE` to build without XML extraction explicitly.

```sh
cmake -S . -B build_pc -DCMAKE_BUILD_TYPE=Release
cmake --build build_pc
```

For the Linux I2C discovery regression test, configure with `-DBUILD_TESTING=ON`,
build, and run `ctest --test-dir build_pc --output-on-failure -R media_discovery`.

The build produces the existing full tools and customer upgrade-only tools:

| Platform | Full tool | Upgrade-only tool |
| --- | --- | --- |
| Linux I2C | `gm86x_cmd_i2c_tools` | `gm86x_upgrade_i2c_tools` |
| Linux UVC | `gm86x_cmd_uvc_tools` | `gm86x_upgrade_uvc_tools` |
| Windows UVC | `gm86x_cmd_uvc_tools.exe` | `gm86x_upgrade_uvc_tools.exe` |

Paths are relative to the build directory; Linux UVC requires libusb as above.
The upgrade-only tool supports the commands used by the GMSL upgrade control XML:
`low-power-mode`, `update-sys-file`, `update-cfg-file`,
`update-boot-file`, `erase-calib`, `format-userdata`, `erase-userset`, and
`mcu-reset`, plus the identification commands `read-sn` and `get-hw-info`.
Other commands, including raw and offline commands, are rejected
before connecting to a device. Connection options and update behavior match the
full tool. Run `ctest --test-dir build_pc --output-on-failure` to test the
upgrade command selection.

File update commands validate the file size and start offset before sending any
erase or write request. Empty files are rejected. Out-of-range errors include
the offset, file size, and partition capacity.

| Command | Capacity |
| --- | --- |
| `update-sys-file` | 128 KiB |
| `update-boot-file` | 32 KiB |
| `update-cfg-file` | 768 KiB |
| `update-calib-file` | 8 KiB |
| `update-userdata-file` | 8 KiB |
| `update-userset-file` | 2 KiB per slot |

For Windows, install `zlib:x64-windows-static-md` using vcpkg and configure CMake
with its toolchain file and `-DVCPKG_TARGET_TRIPLET=x64-windows-static-md`,
as in [the CI workflow](.github/workflows/build.yml).
