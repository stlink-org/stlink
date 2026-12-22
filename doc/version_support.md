## Supported Operating Systems

### Microsoft Windows

The MSVC build gets `libusb` from vcpkg (see the [compiling manual](compiling.md)).
The cross-build with MinGW on Debian/Ubuntu (`gen_binaries_win.sh`) **automatically** downloads and builds `libusb` v1.0.30.

- Windows 11 (GitHub-Actions CI-test environment)
- Windows 10

### Apple macOS:

- macOS 26 [Tahoe] (GitHub-Actions CI-test environment)

### Linux-/Unix-based:

Actively maintained versions of:
- Debian
- Ubuntu
- Fedora
- openSUSE
- OpenMandriva
- Arch Linux
- FreeBSD
- NetBSD
- OpenBSD
- KaOS
- Solus
- Void Linux

Other Linux-/Unix-based Operating Systems:

| Operating System         | libusb      | cmake      | libgtk-4-dev | End of<br />OS-Support |
| ------------------------ | ----------- | ---------- | ------------ | ---------------------- |
| CentOS Stream 9 [x64]    | 1.0.26      | 3.**26.5** | 4.12.3       | May 2027               |
| Mageia 9 [x64]           | 1.0.26      | 3.**26.4** | 4.10.3       |                        |
| Slackware 15 [x64]       | 1.0.**24**  | 3.**24.1** | 4.4.1 ¹      |                        |
| NetBSD 9.x               | 1.0.**24**  | 3.**21.2** | (N/A) ¹      |                        |

¹ `stlink-gui` requires GTK 4.6 or newer and is not built on this system.


## Unsupported Operating Systems (as of Release v1.9.0)

Systems with highlighted versions remain compatible with this toolset until further notice.

| Operating System | libusb      | cmake      | End of<br />OS-Support |
| ---------------- | ----------- | ---------- | ---------------------- |
| Alpine 3.15      | 1.0.**24**  | 3.**21.3** | Nov 2023               |
| Fedora 35 [x64]  | 1.0.**24**  | 3.**21.3** | Dec 2022               |
| FreeBSD 13.x     | 1.0.**24**  | 3.**22.1** | Jan 2026               |

_All other operating systems which are not listed are unsupported._
