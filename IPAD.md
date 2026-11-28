# Windows 11 26H2 on an M5 iPad Pro (branch `ipad-26h2`)

What this branch adds to WindowsiOS, and how the pieces are built.

## What changed

| Area | Change |
|---|---|
| Windows | Windows 11 26H2 (build 26300) Arm64, from Microsoft's own Media Creation Tool catalog |
| RAM | 8 GB guest RAM on 16 GB iPads (6 GB, then the stock tiers, as fallbacks) |
| Internet | virtio-win NetKVM (attestation-signed by Microsoft) installed during Windows setup |
| Screen | patched UEFI firmware lets the app choose Windows' resolution: **Smooth** = half the iPad's width and height (Windows at 100%), **Sharp** = every pixel (Windows at 200%); on the 11-inch iPad Pro that is 1208x834 and 2420x1668 |
| Drawing | 120 Hz ProMotion pacing, GPU reads the guest framebuffer directly where possible, crisp nearest-neighbour scaling at 1x/2x, full-screen Windows when the toolbar is hidden |
| Speed | Windows tuned during setup (`scripts/windows/winios-setup.ps1`): animations, transparency, background apps, Widgets, Copilot, Spotlight and preinstalled extras off; Windows Update asks before downloading; Defender stays on with scans limited to 20% CPU |
| App status | the toolbar's **Net** button shows whether Windows has loaded its network driver (OK, No driver, Off); the footer shows the RAM Windows got; `boot_status.txt` adds `net_on`, `net_driver`, `net_tx_frames`, `net_rx_frames` and `drivers_disk` |
| Drivers disk | files in a **Drivers** folder next to the machine files appear in Windows as a drive labelled WINDRIVERS (built fresh on each start, network stays on) |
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

## No network in Windows

If the **Net** button says **No driver** once Windows is at the desktop, the network driver was copied during setup but not installed. In Terminal (Admin):

```
pnputil /add-driver C:\Drivers\NetKVM\netkvm.inf /install
```

If `C:\Drivers\NetKVM` is missing, put the Microsoft-signed Arm64 NetKVM files (`netkvm.inf`, `netkvm.sys`, `netkvm.cat` from Fedora's attestation-signed virtio-win build) in Files > On My iPad > Windows 11 > Machines > Win11 > **Drivers**, start Windows, and run the same command with the WINDRIVERS drive's path, for example `pnputil /add-driver D:\*.inf /subdirs /install`.
