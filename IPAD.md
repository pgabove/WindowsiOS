# Windows 11 26H2 on an M5 iPad Pro (branch `ipad-26h2`)

What this branch adds to WindowsiOS, and how the pieces are built.

## What changed

| Area | Change |
|---|---|
| Windows | Windows 11 26H2 (build 26300) Arm64, from Microsoft's own Media Creation Tool catalog |
| RAM | 8 GB guest RAM on 16 GB iPads (6 GB, then the stock tiers, as fallbacks) |
| Internet | the built-in USB network adapter (below); virtio-win NetKVM is optional |
| Screen | patched UEFI firmware lets the app choose Windows' resolution: **Smooth** = half the iPad's width and height (Windows at 100%), **Sharp** = every pixel (Windows at 200%); on the 11-inch iPad Pro that is 1208x834 and 2420x1668 |
| Drawing | 120 Hz ProMotion pacing, GPU reads the guest framebuffer directly where possible, crisp nearest-neighbour scaling at 1x/2x, full-screen Windows when the toolbar is hidden |
| Speed | Windows tuned during setup (`scripts/windows/winios-setup.ps1`): animations, transparency, background apps, Widgets, Copilot, Spotlight and preinstalled extras off; Windows Update asks before downloading; Defender stays on with scans limited to 20% CPU |
| App status | the toolbar's **Net** button shows whether Windows has a network driver running, the built-in USB one or NetKVM (OK, No driver, Off); the footer shows the RAM Windows got; `boot_status.txt` adds `net_on`, `net_driver`, `net_tx_frames`, `net_rx_frames` and `drivers_disk` |
| Drivers disk | files in a **Drivers** folder next to the machine files appear in Windows as a drive labelled WINDRIVERS (built fresh on each start, network stays on) |
| Touch | Windows sees a real 10-finger USB touch screen (its built-in HID touch driver), sized to the 11-inch M5 iPad Pro's panel (23.3 x 16.0 cm): tap, press and hold for right-click, swipe, pinch and the touch keyboard work as on a Windows tablet. The toolbar's finger button cycles **Tablet** (touch screen, the default) -> **Mouse** (tap to click) -> **Trackpad** (relative pointer); until Windows has its touch driver running, fingers drive the pointer |
| Magic Keyboard | keys go straight to Windows; the trackpad moves Windows' pointer directly, a click is a left click, a two-finger click (or Control-click) is a right click, two-finger swipes scroll, and click-and-drag drags (upstream PR #7) |
| Built-in network | a USB network adapter (CDC NCM) that Windows 11 drives with its built-in **UsbNcm** driver, so the internet works with nothing to install; it shares the iPad's connection through the same NAT as virtio-net (10.0.2.x). virtio-net stays for anyone who installs NetKVM |
| Delivery | the finished disk is LZFSE-compressed, cut into parts under GitHub's 2 GiB file limit and uploaded to a **draft** release (visible only to people with write access); the app joins and checks the parts |

## Workflows

- **Build iPad IPA** (`build-ipad.yml`): unsigned app, ad-hoc signed with its entitlements, as the artifact `WindowsiOS-iPad-ipa`.
- **Build UEFI firmware** (`firmware.yml`, `firmware/build.sh`): QEMU's EDK2 build (edk2-stable202408) plus `firmware/edk2-ramfb-host-resolution.patch`.

The **Provision Windows 11 26H2 image** and **Display test** workflows were removed in commit `6a9f8b7`; they installed Windows on GitHub's runners, which is not what those runners are for.

## On the iPad

1. Install the IPA from the newest successful **Build iPad IPA** run.
2. From the newest draft release, download `code.fd`, `vars.fd`, `windows11.hvsparse.parts` and every `windows11.hvsparse.NNN` part.
3. Put them in Files > On My iPad > Windows 11 > Machines > Win11.
4. Open the app, pick Smooth or Sharp, tap ENABLE JIT, then BOOT WINDOWS 11. The app joins the parts, unpacks the disk and starts Windows.

The draft release holds Microsoft's Windows files: keep it a draft. Windows is not activated.

## Drivers Windows uses on this iPad

Every device Windows sees is virtual, made by the app, and each one uses a driver that comes with Windows 11 on Arm:

| Device | What Windows sees | Driver |
|---|---|---|
| Disk | NVMe SSD | stornvme (built in) |
| Keyboard | USB keyboard | kbdhid (built in) |
| Pointer | USB absolute mouse | mouhid (built in) |
| Touch | USB 10-finger touch screen | HID touch screen (built in) |
| Network | USB Ethernet (NCM) | UsbNcm (built in) |
| Sound | Intel HD Audio | HD Audio (built in) |
| Screen | UEFI framebuffer | Microsoft Basic Display Adapter (built in) |

The iPad's own Wi-Fi chip, GPU and Neural Engine can't be handed to Windows; the internet goes through the iPad's connection.

## Using Windows as a tablet

Windows 11 shows its touch keyboard on its own only when no keyboard is attached, and the app always presents one. To have it pop up when you tap a text box: Settings > Time & language > Typing > Touch keyboard > **Show the touch keyboard** > Always.

## No network in Windows

The **Net** button should change to **OK** a few seconds after the desktop appears, once Windows has started its built-in USB network driver. If it stays on **No driver**, check Settings > Network & internet for an Ethernet adapter, and Device Manager > Network adapters for a USB or NCM network adapter.

NetKVM (optional, for the virtio-net adapter): put the Microsoft-signed Arm64 NetKVM files (`netkvm.inf`, `netkvm.sys`, `netkvm.cat` from Fedora's attestation-signed virtio-win build) in Files > On My iPad > Windows 11 > Machines > Win11 > **Drivers**, start Windows, and in Terminal (Admin) run `pnputil /add-driver D:\*.inf /subdirs /install` with the WINDRIVERS drive's letter.
