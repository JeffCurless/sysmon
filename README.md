# sysmon — System Monitor

A graphical system resource monitor for Raspberry Pi based systems, written in C++ with Qt 6. It displays live rolling charts for CPU utilization, disk I/O, network I/O, temperatures, and fan speed, updated once per second with 60 seconds of history.

sysmon started life as *oneUpMon*, a monitor written specifically for the [Argon ONE UP](https://argon40.com/) laptop (a Raspberry Pi Compute Module 5 in a laptop case). It has since been generalized: nothing in it is tied to the ONE UP any more, and it runs on any Raspberry Pi with a desktop, whether that's a bare Pi on a desk, a Pi in a case with an NVMe drive, or a CM4/CM5 in a carrier board or a laptop or handheld build.

## Features

- **Live charts, no configuration needed**: CPU cores, drives, and network interfaces are discovered automatically from the kernel at startup.
- **Per-core CPU utilization**, one line per logical core.
- **Disk and network throughput** that auto-scales from Bytes/s up to GiB/s, so an idle SD card and a busy NVMe drive are both readable.
- **Temperatures** for the CPU and for every drive that reports one over SMART (NVMe, SATA, and SATA-over-USB).
- **Fan speed** for the official Raspberry Pi 5 active cooler / fan header, plus an optional case fan read from a GPIO tachometer.
- **Collapsible, hideable charts**, with your layout remembered between runs.
- **Lightweight**: a single small process that reads `/proc` and `/sys` once a second and uses about 2% of one Pi 5 core at the default window size (see [Performance](#performance)); no daemon or background service.

## Supported hardware

sysmon reads standard Linux kernel interfaces, so most of it works on any Raspberry Pi. What differs between models is which sensors are present:

| System | CPU | Disk I/O | Network | CPU temp | Drive temps | Fan Speed chart |
|--------|:---:|:--------:|:-------:|:--------:|:-----------:|:---------------:|
| Raspberry Pi 5, Compute Module 5 (including the Argon ONE UP and other CM5 builds) | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ |
| Raspberry Pi 4 / 400, Compute Module 4 | ✓ | ✓ | ✓ | ✓ | ✓ | — |
| Raspberry Pi 3 and earlier | ✓ | ✓ | ✓ | ✓ | ✓ | — |

Notes:

- **Fan Speed chart**: only shown on a Pi 5 / CM5, because it relies on the Pi 5's `cooling_fan` kernel driver, which reports the fan's RPM. Older models have no standard fan tachometer interface, so the chart (and the optional case fan, which is drawn on it) is left out.
- **Drive temperatures** depend on the drive, not the Pi. NVMe drives and most SATA SSDs report a temperature; SD cards and eMMC never do, and some USB-SATA adapters need a `smartctl` device type (see [`[smartctl]`](#smartctl-per-drive-smartctl-options-optional)). Drives that can't report a temperature can be hidden from the Temperature chart with [`temp_ignore`](#drive-drive-filtering).
- **Other Linux machines**: the CPU, disk, network and NVMe temperature readings use standard kernel files, so they work on most Linux systems, but sysmon is only tested on Raspberry Pi hardware running Raspberry Pi OS.

## Requirements

- Qt 6.4 or later (Qt Widgets), with its Wayland or X11 platform plugin
- `smartmontools` and `sudo`, only for the temperature of drives without a kernel sensor (see [below](#drive-temperatures))
- to build: CMake 3.22 or later and a C++20 compiler

sysmon is a desktop (GUI) application, so it needs Raspberry Pi OS with desktop (or another distribution with a graphical session); it won't run on a headless Lite install without a display.

## Installation

### As a Debian package (recommended)

Build the `.deb` from the repository, then install it with `apt`, which pulls in all the dependencies:

```bash
sudo apt install debhelper cmake g++ qt6-base-dev clang-tidy   # one-time build tools
./build_package.sh                      # tests, builds, lintian; writes dist/sysmon_<version>_<arch>.deb
sudo apt install ./dist/sysmon_<version>_arm64.deb
```

`build_package.sh` runs `./run_tests.sh` first and stops if any check fails, then builds with `dpkg-buildpackage -us -uc -b`, moves the results into `dist/`, cleans the build tree, and checks the `.deb` with `lintian` (if installed). Options: `--skip-tests` skips the checks, and `--install` (re)installs the new package with `apt` afterwards. The package is for the architecture it was built on (`arm64` on 64-bit Raspberry Pi OS). The version comes from `debian/changelog`.

The package installs:

- the `sysmon` program in `/usr/bin`
- a **System Tools** menu entry with the sysmon icon
- an example configuration in `/usr/share/doc/sysmon/examples/sysmon.ini`

Remove it with `sudo apt remove sysmon`. The package installs no configuration file: sysmon works out [defaults](#built-in-defaults) from your hardware at every start, and your own changes, made with **File → Settings**, are saved per user in `~/.config/sysmon/sysmon.ini`.

Upgrading from a Python version (1.x) needs no changes: settings files and the saved layout keep working, and the old virtual environment is removed.

To release a new version, add an entry to `debian/changelog` (`dch -i` from the `devscripts` package does this) before building.

### From source

```bash
sudo apt install cmake g++ qt6-base-dev
git clone https://github.com/JeffCurless/sysmon.git
cd sysmon
cmake -B build -DBUILD_TESTING=OFF
cmake --build build -j4
./build/sysmon                    # run it from here, or:
sudo cmake --install build        # install to /usr/local
```

There is nothing to configure up front: sysmon uses [built-in defaults](#built-in-defaults), and **File → Settings** changes them.

### Drive temperatures

For drives with a temperature sensor the kernel knows about, sysmon simply reads it (`/sys/class/hwmon`). That covers NVMe drives with no setup. SATA drives are covered too if the kernel's `drivetemp` module is loaded and the drive or its USB adapter supports it.

For any other drive, sysmon runs `sudo -n smartctl` every 5 seconds. That only works if `smartmontools` is installed and `sudo` can run `smartctl` without asking for a password; `-n` means sudo never asks. Raspberry Pi OS's default user already has passwordless `sudo`. For any other user, add a rule with `sudo visudo -f /etc/sudoers.d/smartctl`:

```
<username> ALL=(root) NOPASSWD: /usr/sbin/smartctl
```

If a drive's temperature can't be read, its value on the Temperature chart is 0. If `smartctl` can't be run at all (sudo wants a password, or smartmontools isn't installed), sysmon turns it off for the session and says so once in a message box; set up sudo, then restart sysmon. SD cards and eMMC (`mmcblk*`) have no temperature to read, so sysmon doesn't try.

## Running

Start **sysmon** from the System Tools menu, or run `sysmon`. Options:

| Option | |
|--------|---|
| `--print-defaults` | Print this machine's [default settings](#built-in-defaults) as a settings file, and exit |
| `--version` | Print the version, and exit |
| `--help` | Print a short usage text, and exit |

Settings are changed with **File → Settings** and take effect immediately (see [Configuration](#configuration)).

### Example settings files

These are what `~/.config/sysmon/sysmon.ini` might contain; **File → Settings** writes the same thing.

A bare Raspberry Pi 5 booting from an SD card, connected over Wi-Fi:

```ini
[drive]
    temp_ignore = mmcblk0
    perf_ignore = mmcblk0

[network]
    device_ignore = lo, eth0
```

A Pi with an NVMe boot drive and a USB-attached SATA SSD, plus a case fan with its tachometer wire on GPIO 18:

```ini
[drive]
    temp_ignore = mmcblk0

[network]
    device_ignore = lo

[cooling]
    casefan = 18

[smartctl]
    sda = -d sat
```

The Argon ONE UP laptop (CM5 with NVMe; its `eth0` port isn't wired to anything):

```ini
[drive]
    temp_ignore = mmcblk0
    perf_ignore = mmcblk0

[network]
    device_ignore = lo, eth0
```

## The window

The window shows four chart rows, each with 60 seconds of history:

| Row | Chart | Notes |
|-----|-------|-------|
| 1 | **CPU Utilization** | One line per logical CPU core, 0–100% |
| 2 | **Disk I/O** | Read and write bytes/s per drive; auto-scales from Bytes/s through KiB/s, MiB/s, GiB/s |
| 3 | **Network I/O** | Receive and transmit bytes/s per interface; same auto-scaling as disk |
| 4 | **Temperature** | CPU and each monitored drive, 20–80 °C |
| 4 (right half) | **Fan Speed** | Raspberry Pi 5 / CM5 only: CPU fan RPM, plus a case fan if one is configured; 0–6000 RPM |

The disk and network charts rescale automatically: the unit in the title (e.g. `Disk I/O (MiB/s)`) and the Y axis follow the largest sample in the window. At the top unit (GiB/s) the Y axis simply grows to fit. A missing reading, such as for a CPU core that is offline, leaves a gap in its line.

### Showing, hiding and collapsing charts

- **Click a chart's title** (the `▼ CPU Utilization` text at the top of the chart) to collapse it to a slim `▶ CPU Utilization` bar; click the bar to expand it again. A collapsed chart keeps collecting data, so it shows the full last 60 seconds when expanded again.
- **View menu**: turn each chart on or off. A chart that is turned off stops collecting data; when turned back on it starts empty.
- Which charts are shown and expanded is saved in `~/.config/sysmon/sysmon.conf` and restored at the next start. (Before the app was renamed from oneUpMon, this was `~/.config/oneUpMon/oneUpMon.conf`; those settings are copied over automatically the first time sysmon runs.)

### Menus

- **File → Settings** (`Ctrl+,`) edits the settings: which drives appear on the Temperature and Disk I/O charts, which network interfaces appear, the case fan's GPIO pin, and each drive's `smartctl` device type. **Reset to defaults** fills in the [built-in defaults](#built-in-defaults). Saving applies the changes at once by rebuilding the charts (their history restarts; which are shown or collapsed is kept).
- **File → Close** (`Ctrl+Q`) quits.
- **View** shows or hides each chart.
- **Help → Repository** opens the project's GitHub page, <https://github.com/JeffCurless/sysmon>; **Help → About** shows the version, what sysmon does, and where your settings file is.

## Design

### Source files

| File | Purpose |
|------|---------|
| `src/main.cpp` | Start-up: command-line options, colours, icon |
| `src/monitorwindow.cpp` | The main window: layout, menus, the refresh and scroll timers |
| `src/rollingchart.cpp` | The charts: `RollingChart` (fixed Y axis) and `RateChart` (automatic units) |
| `src/systemsupport.cpp` | CPU load, model, temperature and fan; drive and network counters |
| `src/drivetemps.cpp` | Drive temperatures, from the kernel's sensors or `smartctl` |
| `src/fanspeed.cpp` | Optional case-fan tachometer on a GPIO pin |
| `src/configfile.cpp` | INI file reader; never fails, always falls back to defaults |
| `src/autoconfig.cpp` | Built-in defaults from the hardware (NVMe root, Argon ONE UP), and `Settings`, which reads and writes the settings file |
| `src/userconfig.cpp` | Where the per-user settings file lives, one-time migration from `/etc/sysmon.ini`, and atomic saving |
| `src/settingsdialog.cpp` | The **File → Settings** dialog |
| `icons/` | `sysmonicon.svg` (the master icon) and `sysmon<N>x<N>.png` renders of it; `cmake --build build --target icons` regenerates the PNGs after the SVG changes |
| `sysmon.ini` | Sample settings file |
| `tests/` | Qt Test suite (see [Testing](#testing)); `tests/fixtures/` holds its data files |
| `debian/` | Debian packaging; build it with `build_package.sh` (see [Installation](#installation)). `debian/changelog` is the only place the version is set |

### Data flow

Every second a `QTimer` calls `MonitorWindow::refresh()`, which reads each source and adds one sample to each chart:

```
QTimer (1 s)
  └─ refresh()
       ├─ CpuLoad::sample()            → /proc/stat delta
       ├─ DriveIo::sample()            → /sys/block/<dev>/stat delta × 512
       ├─ NetworkLoad::sample()        → /sys/class/net/<iface>/statistics/{rx,tx}_bytes delta
       ├─ cpuTemperature()             → /sys/class/thermal/thermal_zone0/temp
       ├─ DriveTemps::temperatures()   → the latest finished readings; poll() then starts the next:
       │                                   /sys/class/hwmon/*/temp1_input (on a thread), or
       │                                   sudo -n smartctl -A /dev/<drive> (every 5 s, in the background)
       ├─ cpuFanSpeed()                → /sys/devices/platform/cooling_fan/hwmon/*/fan1_input  (Pi 5 only)
       └─ CaseFan::rpm()               → pulse times queued by the kernel's GPIO driver  (optional)
```

A reading that fails is shown as 0 (temperatures, fan) or left as a gap, and never stops the application.

**Deltas.** CPU, disk, and network figures are differences between consecutive readings, so each sample is the activity during the last second, not a running total. For disk and network counters:

- A value is only reported between two good readings. If a read fails (including at startup), that second shows 0 and the next good reading becomes the new starting point. This avoids a huge one-off spike from reporting a counter's whole total as one second of traffic.
- If a counter goes backwards (a drive re-attached, or a VPN interface going down and up), it is treated as having restarted from zero.

**Hardware detection.**

- **CPU model**: read from `/proc/cpuinfo`. The Fan Speed chart only appears on a Raspberry Pi 5 or Compute Module 5.
- **Drives**: discovered from `/sys/block/` at startup, skipping loop, ram, and zram devices.
- **Network interfaces**: discovered from `/sys/class/net/` at startup.

### Performance

A monitor shouldn't show up in its own charts, so most of the design is about doing less:

- **The charts are drawn once per sample.** `RollingChart` draws its lines into an off-screen strip one sample wider than the plot. Scrolling copies a different part of that strip to the screen, which takes no drawing at all.
- **Only whole-pixel steps are shown.** The scroll timer runs just fast enough for the plot to move one pixel at a time (about 14 times a second at the default size, 30 at most). It stops while nothing on the screen moves: the window is minimized or not visible, or the charts are collapsed or flat.
- **No `sudo` for NVMe temperatures.** Each `sudo smartctl` run costs about 27 ms of CPU time; reading the kernel's sensor costs almost none.
- **The fan doesn't interrupt.** The kernel timestamps tachometer pulses and queues them, and sysmon collects them once a second.

Measured on a Compute Module 5 at the default window size, with all five charts shown and an NVMe drive (percent of one core, over 25 seconds):

| | 1.0.7 (Python, Qt Charts) | 2.0.0 (C++) |
|---|---:|---:|
| sysmon | 11.7% | 1.7% |
| `sudo smartctl` | 3.0% | 0% |
| Wayland compositor (labwc) | 1.8% | 1.5% |
| **Total** | **16.5%** | **3.2%** |
| Memory (PSS) | 75 MB | 35 MB |

## Configuration

Settings are per user, in `~/.config/sysmon/sysmon.ini` (or `$XDG_CONFIG_HOME/sysmon/sysmon.ini`). The easiest way to change them is **File → Settings**; you can also edit the file by hand (a sample is provided as `sysmon.ini` in this repository). It uses standard INI format. The file is optional: anything it doesn't set falls back to the [built-in defaults](#built-in-defaults), key by key, and a file that can't be parsed is treated as empty from the point of the error onward.

Older versions used a shared `/etc/sysmon.ini`. If it exists and you have no personal file yet, sysmon copies it to your personal file the first time it runs, and doesn't read it after that.

**Why per user, not `/etc`:** sysmon runs as you and reaches root only through `sudo smartctl`, so sudo, not the settings file, decides what root access you have. A personal file can't give you anything you couldn't already do. A shared file that users could edit would be the risk, because one user could then choose the `smartctl` options another user's sysmon runs as root. As a further safeguard, `[smartctl]` values are limited to `-d TYPE`.

### Built-in defaults

sysmon works these out from the hardware at every start (`src/autoconfig.cpp`):

- **`lo`** is always hidden from the Network I/O chart.
- If the **root filesystem is on an NVMe drive**, `mmcblk0` (the SD card or eMMC) is hidden from both the Temperature and Disk I/O charts.
- On an **Argon ONE UP**, `eth0` is hidden: the CM5 module has an Ethernet controller, but the ONE UP doesn't wire it to a port. A ONE UP is recognised as a Compute Module 5 with the laptop's built-in keyboard (USB `6080:8060` or `6080:8061`) or built-in display (EDID manufacturer `BOE`, product `0x088b`). The CM5 on its own can't be told apart from other carrier boards.

To see the defaults for your machine, run `sysmon --print-defaults` (it prints them as a settings file, with what was detected at the top).

List values are comma-separated; spaces and double quotes around items are ignored, so `lo, eth0` and `"lo,eth0"` are equivalent.

---

### `[drive]`: drive filtering

Controls which block devices appear in the Temperature and Disk I/O charts. Device names must match **exactly** as they appear in `/sys/block/` (e.g. `nvme0n1`, `mmcblk0`, `sda`); `mmcblk` does not match `mmcblk0`.

```ini
[drive]
    temp_ignore = mmcblk0, sda
    perf_ignore = mmcblk0
```

| Key | Default | Description |
|-----|---------|-------------|
| `temp_ignore` | *(none)* | Devices to exclude from the Temperature chart. Useful for devices that don't report a temperature (SD cards, RAID members). |
| `perf_ignore` | *(none)* | Devices to exclude from the Disk I/O chart. |

---

### `[network]`: network interface filtering

Controls which network interfaces appear in the Network I/O chart. Interface names must match exactly as listed in `/sys/class/net/`.

```ini
[network]
    device_ignore = lo, eth0
```

| Key | Default | Description |
|-----|---------|-------------|
| `device_ignore` | *(none)* | Interfaces to exclude. Typically `lo` and any unused physical ports (for example `eth0` on a Pi that only uses Wi-Fi, or on the Argon ONE UP, where `eth0` is not connected). |

---

### `[cooling]`: case fan (optional)

Enables monitoring of a case fan connected to a GPIO pin via its tachometer wire. It appears as a second line on the Fan Speed chart, so it is only shown on a Raspberry Pi 5 / CM5. If this key is absent, only the CPU fan is shown.

```ini
[cooling]
    casefan = 18
```

| Key | Default | Description |
|-----|---------|-------------|
| `casefan` | *(disabled)* | BCM GPIO pin number (0–27) connected to the fan tachometer. An invalid value, or a pin that can't be set up (e.g. already in use), is ignored with a message and only the CPU fan is shown. The pin is set to an input with a pull-up; RPM is the average over the last second, from the times of the falling edges, assuming 2 pulses per revolution. Your user must be able to open `/dev/gpiochip*` (on Raspberry Pi OS, be in the `gpio` group). Pulses less than 5 ms apart are ignored as noise, and the reading drops to 0 if no pulse arrives for 1 second (fan stopped). |

The GPIO pin is released when sysmon exits.

---

### `[smartctl]`: per-drive smartctl options (optional)

Some drives need a `smartctl` device type to be read correctly; for example, drives behind a USB-SATA bridge need `-d sat`. Add one entry per drive that needs it, or choose the type in **File → Settings**. It isn't used for drives whose temperature comes from the [kernel's sensor](#drive-temperatures).

```ini
[smartctl]
    sda = -d sat
    sdb = -d sat
```

| Key | Default | Description |
|-----|---------|-------------|
| `<device>` | *(none)* | The key is the device name (e.g. `sda`). The value must be `-d TYPE` (`-dTYPE` and `--device=TYPE` also work), giving `sudo smartctl -d sat -A /dev/sda`. |

Without an entry, the command is `sudo smartctl -A /dev/<device>`. Because `smartctl` runs as root, any other option (for example `-s`, `-t` or `--set`, which change drive settings) is ignored with a warning, and the command runs without it.

## Testing

```bash
./run_tests.sh                    # build with warnings as errors, all tests, clang-tidy
./run_tests.sh -R rollingchart    # extra arguments go to ctest
```

It builds in `build/`. `clang-tidy` (configured in `.clang-tidy`) takes most of the time, about a minute and a half on a Pi 5; for just the tests, use `cmake --build build && ctest --test-dir build -j4`.

The tests never touch real hardware. Kernel files come from a temporary fake `/proc` and `/sys` built from recorded data in `tests/fixtures/`, `sudo` is replaced with a script, and Qt runs headless. So the suite also runs on a machine that isn't a Raspberry Pi.

| File | Covers |
|------|--------|
| `test_systemsupport.cpp` | CPU %, drive and network discovery and deltas (including counter resets and failed reads), CPU model, temperature, and fan |
| `test_drivetemps.cpp` | choosing the kernel sensor or `smartctl`, parsing `smartctl` output for NVMe / SATA / USB-bridge / SD card, allowing only `-d TYPE`, and turning `smartctl` off when it can't run |
| `test_fanspeed.cpp` | RPM calculation, bounce rejection, stopped-fan timeout (claiming a real pin isn't tested) |
| `test_configfile.cpp` | values, lists, defaults, unparseable files, and the deliberate duplicate key in `tests/fixtures/test.ini` |
| `test_autoconfig.cpp` | built-in defaults: root disk and Argon ONE UP detection; writing and reading back settings |
| `test_userconfig.cpp` | the per-user settings path, one-time migration from `/etc/sysmon.ini`, and atomic saving |
| `test_rollingchart.cpp` | units and Y-axis sizing (including random traffic), smoothing, repainting only for whole-pixel steps, lines staying put when a sample arrives, gaps, and collapsing |
| `test_settingsdialog.cpp` | the File → Settings form |
| `test_monitorwindow.cpp` | the main window: filters, samples reaching the charts, showing and collapsing charts, plot sizes, applying new settings, saved layout and its migration from oneUpMon, and warnings |
