# gm86x command tools

The I2C and UVC tools share the same command implementation.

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

The build produces the existing full tools and customer upgrade-only tools:

| Platform | Full tool | Upgrade-only tool |
| --- | --- | --- |
| Linux I2C | `gm86x_cmd_i2c_tools` | `upgrade/i2c/gm89x_upgrade_tool` |
| Linux UVC | `gm86x_cmd_uvc_tools` | `upgrade/uvc/gm89x_upgrade_tool` |
| Windows UVC | `gm86x_cmd_uvc_tools.exe` | `upgrade/uvc/Release/gm89x_upgrade_tool.exe` (Release configuration) |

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
