# Intel i915 desktop compatibility

## Observed on Fedora 44

The Intel Tiger Lake-LP GT2 Iris Xe GPU at PCI ID `8086:9a49` was using
i915 with kernel `7.1.3-200.fc44.x86_64`, Mesa `26.1.4-1.fc44`, libdrm
`2.4.134-1.fc44`, and Intel GPU firmware `20260622-1.fc44`. The boot
journal identified DMC firmware `tgl_dmc_ver2_12.bin`.

On December 14, 2026, two Oakwatch ElClient windows from integration
checkpoint `050ae40` were running on the Fedora desktop with hardware
OpenGL. The desktop became temporarily unresponsive during log-drop
testing, then recovered and let the tester force quit an unresponsive
client. The kernel journal recorded i915 render-engine timeouts,
expired fences, and resets for both client contexts. ElClient's longest
logged frame interval was about nine seconds. Some stalls occurred in Classic
with zero model uploads, texture uploads, or shadow submissions in
the logged frame. The triggering GPU batch remains unidentified.

Controlled software runs completed repeated drops and pickups with
bounded CPU and GPU resource counts. An unchanged pile snapshot reused
its model without uploading buffers or textures. The ground-pile
resource regression exercises both rendering presets. Mesa llvmpipe
is a diagnostic fallback while the hardware issue remains open.

## Launcher modes

Use the same cache and built applications for each mode. The original
movement demonstration still uses the system OpenGL selection by default.
Woodcutting takes an explicit mode to avoid an accidental hardware launch
from an older command.

```bash
./tools/run-multiplayer-demo.sh --woodcutting --hardware-gl
./tools/run-multiplayer-demo.sh --woodcutting --software-gl
./tools/run-multiplayer-demo.sh --hardware-diagnostics
```

Hardware mode clears Mesa software, Gallium driver, loader and indirect
rendering overrides, then uses the system OpenGL selection. Reserve an
accelerated comparison on the affected GPU for a dedicated test machine
or a session on a separate GPU. Software mode selects Mesa llvmpipe for
both clients and the printed reconnect command. Its frame rate can be
lower, especially in Enhanced Classic. [Mesa OpenGL environment variables](https://docs.mesa3d.org/envvars.html)

Diagnostics without a display collect package versions, GPU IDs, boot
journal excerpts, and the stored DRM error state when readable. The
capture opens no graphics context. The original error-state file at
`/sys/class/drm/card1/error` required privileges on the test host.
Diagnostic logs are local and private.

For a bounded hardware run, pass a dedicated local X11 display. Here
`:8` stands for the test display. An X11 display can share its GPU with
the desktop, so use a dedicated test machine or a separate GPU.

```bash
./tools/run-multiplayer-demo.sh --woodcutting --hardware-diagnostics --diagnostic-display :8
```

The diagnostic path checks for accelerated OpenGL inside a user systemd
scope before launching the clients. The scope has a 45-second limit,
a 3 GiB memory limit, a three-core CPU quota, and a 96-task limit. An
external journal watcher requests scope termination on the first new GPU
hang or reset message. Closing either client also ends the run. Limits
bound the application processes. Recovery from a graphics-driver stall
depends on the kernel and GPU. [systemd scope limits](https://www.freedesktop.org/software/systemd/man/latest/systemd.scope.html)

## Fedora updates

A read-only query of Fedora's stable `updates` repository on December 14,
2026 returned the following candidates. Their effect on this hang has
yet to be verified. [Mesa packages](https://packages.fedoraproject.org/pkgs/mesa/mesa-dri-drivers/fedora-44-updates.html) · [Fedora kernel packages](https://packages.fedoraproject.org/pkgs/kernel/kernel-core/fedora-44-updates.html) · [Intel GPU firmware packages](https://packages.fedoraproject.org/pkgs/linux-firmware/intel-gpu-firmware/fedora-44-updates.html)

| Component | Installed during the incident | Stable update candidate |
| --- | --- | --- |
| Mesa DRI, GL and EGL | `26.1.4-1.fc44` | `26.2.8-1.fc44` |
| Kernel | `7.1.3-200.fc44` | `7.3.8-200.fc44` |
| Intel GPU firmware | `20260622-1.fc44` | `20261124-1.fc44` |
| libdrm | `2.4.134-1.fc44` | No newer package returned |

The firmware changelog includes a Tiger Lake GuC update. [Fedora Intel firmware changelog](https://packages.fedoraproject.org/pkgs/linux-firmware/intel-gpu-firmware/fedora-44-updates.html#changelog)

Refresh the read-only query with the current Fedora metadata before a driver
comparison. [DNF repoquery](https://dnf5.readthedocs.io/en/latest/commands/repoquery.8.html)

```bash
dnf --repo=updates --refresh repoquery --upgrades --latest-limit=1 \
  mesa-dri-drivers mesa-libGL mesa-libEGL kernel-core intel-gpu-firmware libdrm
```
