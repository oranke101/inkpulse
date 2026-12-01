<!-- Pull request body for the Seeed Sticky Playground registry (Seeed-Projects/reterminal-sticky-playground-registry).
     Title: Add Inkpulse 1.0.0
     Fill the TODOs after the registry's "Build inkpulse" job has run and its artifact was tested on the device.
     Everything above the first "## Contribution type" line is not part of the body. -->

## Contribution type

Select one and complete only the matching section below.

- [x] Firmware: new community firmware
- [ ] Firmware: new partner firmware coordinated with the platform owner
- [ ] Firmware: official Sticky firmware update maintained by Seeed
- [ ] Firmware: update to an existing firmware
- [ ] 3D printable design: new design or update

## Common verification

- [x] `npm test` passes locally.
- [ ] `npm run validate` passes locally. <!-- TODO: tick after export.sh with the real preview.jpg; passes today only with a stand-in -->
- [x] The directory name and the `id` in the metadata file are the same lowercase kebab-case identifier.
- [x] All links use HTTPS and open the intended page.
- [x] The submitted files contain no user-specific credentials, API keys, tokens, passwords, or private keys.

---

## Firmware

- Firmware name: Inkpulse
- Directory: `firmwares/inkpulse`
- Firmware version: 1.0.0
- Upstream project: https://github.com/oranke101/inkpulse (tag `v1.0.0`)
- Source license (community and partner firmware-only packages): MIT (source contribution; `source/LICENSE` and a copy in `source/targets/sticky/LICENSE`)
- Firmware artifact origin and SHA-256 (firmware-only packages): n/a — source contribution, built by this PR's GitHub Actions job

### Package type

- [x] Source contribution built by GitHub Actions
- [ ] Firmware-only package
- [ ] External community project (complete the application below)

### What this firmware provides

Three games at game speed on the Sticky's e-paper, in one firmware, fully offline — classic genres, with their own
levels, art and sounds:

- **INKPULSE**, a brick-breaker with 50 stages (touch or tilt to move the paddle).
- **STARFALL**, tap-only missile defence with chain bursts.
- **INKWELL**, a tilt maze played with the board's accelerometer.

The display driver drives each changed pixel on its own, about 18 scans a second, so motion is drawn without
full-screen flashing; the panel is cleaned with the factory full refresh only at natural stops. Unattended demos take
turns when nobody plays. Nothing is stored on the device.

### Firmware verification

- [x] `firmware.json` uses the `group`, `catalogSection`, `mode`, and `category` documented in [docs/contributing-firmware.md](https://github.com/Seeed-Projects/reterminal-sticky-playground-registry/blob/main/docs/contributing-firmware.md) for the selected type.
- [x] The README identifies the package origin, firmware version, and tested hardware.
- [ ] Community entries include author attribution and a real Sticky preview; partner entries use the official logo as identity artwork. <!-- TODO: tick when tools/registry/preview.jpg is the real photo -->

Source contribution:

- [x] `source.path` and `build` identify the tested source tree, build system, version, and target.
- [x] The local source includes its license and every dependency needed for a clean build.
- [x] The newest firmware version sets `sourceBuild: true`.
- [ ] The GitHub Actions source build passes and provides the firmware artifact. <!-- TODO: tick when the job is green -->

### Physical-device test

- Device and hardware revision: reTerminal Sticky E1005 (ESP32-S3 rev v0.2, 32 MB flash, 8 MB octal PSRAM, SSD1677 panel)
- Installation method: TODO <!-- the firmware-inkpulse-1.0.0 artifact, esptool write-flash at 0x0 / 0x8000 / 0x10000 -->
- Tested firmware version: 1.0.0 (TODO: artifact SHA-256 of inkpulse.bin)
- Main workflow tested: TODO <!-- start screen; play INKPULSE, STARFALL, INKWELL; the three demos take turns -->
- Reboot and saved-state result: TODO <!-- back to the start screen; nothing is stored -->
- USB reconnection and repeated-install result: TODO

- [ ] The submitted firmware-only package or a local build of the submitted source was installed on a physical reTerminal Sticky.
- [ ] First boot and the main user workflow passed.
- [ ] Touch and hardware buttons used by the firmware passed.
- [ ] Reboot, saved state, USB reconnection, and repeated installation were tested where applicable.

---

## Additional context

- `source/` is `LICENSE`, `README.md`, `src/` and `targets/sticky/` from the upstream `v1.0.0` tag, written by the
  upstream's `tools/registry/export.sh`. The ESP-IDF project is `source/targets/sticky`; it includes `src/` by relative
  path, which is why the project path is nested. A plain `idf.py build` there gives this firmware (no `-D` options).
- The firmware has its own partition table (nvs, phy_init, a 2 MB factory app) and replaces the firmware the Sticky runs;
  the flashing notes say how to go back.
- Panel safety: the driver loads its own waveforms into the controller's volatile memory only (`0x32`, never the OTP
  `0x30`), leaves the drive voltages at the controller's values and keeps a factory full refresh at natural stops.
  The long-term effect of custom waveforms on the panel is unknown; this is stated on the card and in the README.
- Support: https://github.com/oranke101/inkpulse/issues
