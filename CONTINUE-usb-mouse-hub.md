# Continue: USB mouse on hub (all speeds)

## Goal
Make all USB mice (LS/FS/HS) work when connected through a USB hub on the ESP32-P4 (Martendo32) USB host port.

## What was found
- USB host is started in `components/retro-go/rg_storage.c` (`rg_usb_host_task()` -> `usb_host_install()` + `msc_host_install()`; HID init via `rg_usb_hid_init()`).
- HID mouse/gamepad/keyboard handling is in `components/retro-go/rg_usb_hid.c` (already parses relative mouse X/Y, boot-protocol fallback exists).
- Bundled USB host stack: `launcher/managed_components/espressif__usb` v1.6.1 (also copied under other app `managed_components/` dirs).
- Root cause hypothesis (strong): the hub driver rejects FS/LS downstream devices when the root port enumerated as HS because there is no TT support.
  - Evidence: `launcher/managed_components/espressif__usb/src/hub.c` in `ext_port_event_callback()`:
    - gets `port_speed` and `parent_speed`; if `parent_speed == USB_SPEED_HIGH` and device speed differs it logs `"Connected device is %s, transaction translator (TT) is not supported"` and disables the port.
  - Most mice are LS/FS, so they fail on a hub when root is HS.

## Change made (not working on this IDF yet)
Edited `components/retro-go/rg_storage.c` to force FS/LS-only root port:

```c
usb_host_config_t host_config = {
    .intr_flags = ESP_INTR_FLAG_LEVEL1,
    // The USB host stack has no transaction translator (TT) support, so a
    // HS root port rejects FS/LS devices behind a hub. Force FS/LS-only so
    // mice (and other devices) of all speeds enumerate correctly on hubs.
    .fsls_only = true,
};
```

`usb_host_config_t.fsls_only` exists in the bundled `espressif__usb` 1.6.1 header (`launcher/managed_components/espressif__usb/include/usb/usb_host.h`).

## Why it fails on device
Boot log (launcher, MARTENDO32-IPS-HDMI, built Dec 7 2026):
```
E (1545) HCD DWC: FS/LS-only host requires ESP-IDF with USB DWC HAL configuration support
E (1545) HUB: HCD Port 0 init error: ESP_ERR_NOT_SUPPORTED
E (1545) USB HOST: Hub driver Install error: ESP_ERR_NOT_SUPPORTED
[error] rg_usb_host_task: rg_usb: usb_host_install failed: 262
```

Cause: `launcher/managed_components/espressif__usb/src/hcd_dwc.c` only applies `fsls_only` when `USB_DWC_HAL_INIT_HAS_CONFIG` is defined (uses `usb_dwc_hal_init_with_config()` + `USB_DWC_HAL_CONFIG_FLAG_FSLS_ONLY`). Otherwise it logs the above and returns `ESP_ERR_NOT_SUPPORTED`.
The local ESP-IDF HAL (seen under `~/.espressif/v5.5.4/esp-idf/components/hal/...`) does NOT have `usb_dwc_hal_init_with_config` / FSLS config flag; it only has `usb_dwc_hal_init(hal, port_id)`.

## Next steps to try (most promising first)
1. **Patch `hcd_dwc.c` to support `fsls_only` on IDF without HAL config support (ESP32-P4).**
   - File: `launcher/managed_components/espressif__usb/src/hcd_dwc.c` (and mirror the same fix into other app `managed_components/espressif__usb/src/hcd_dwc.c` copies, or decide the canonical location).
   - In the `#else` branch (no `USB_DWC_HAL_INIT_HAS_CONFIG`), instead of failing when `port_config->fsls_only` is set:
     - call `usb_dwc_hal_init(port_obj->hal, port_number);`
     - then force FSLS-only via LL helpers on the DWC registers (ESP32-P4 LL has them): `usb_dwc_ll_hcfg_set_fsls_supp_only(...)` and likely `usb_dwc_ll_hcfg_set_fsls_phy_clock(...)` / frame interval adjustments.
   - Relevant LL helpers (IDF 5.5.4 esp32p4): `components/hal/esp32p4/include/hal/usb_dwc_ll.h`
     - `usb_dwc_ll_hcfg_set_fsls_supp_only(usb_dwc_dev_t *hw)` sets `hcfg_reg.fslssupp = 1`
     - `usb_dwc_ll_hcfg_set_fsls_phy_clock(usb_dwc_dev_t *hw)` sets `fslspclksel` based on `hprt` speed
     - `usb_dwc_ll_hfir_set_frame_interval(usb_dwc_dev_t *hw)` adjusts frame interval for FS/LS
   - Need to confirm the correct register/clock sequencing for ESP32-P4 DWC (may need to set after core init / before port power or after reset depending on HAL behavior). Inspect v5.5.4 `usb_dwc_hal.c` init sequence to be safe.
   - Also confirm the HAL context gives access to the DWC dev/register base (`port_obj->hal->dev` / similar) for LL calls.

2. **Alternative (if LL patch is risky):** do not use `fsls_only`; instead modify hub handling to not reject FS/LS behind HS hub when no TT — BUT that is not spec-compliant and unlikely to work electrically/protocol-wise without a TT. Not recommended.

3. **Alternative:** upgrade ESP-IDF to a version whose USB DWC HAL supports `usb_dwc_hal_init_with_config` / FSLS-only flag used by `espressif__usb` 1.6.1. (Bigger change; check project/toolchain constraints.)

4. **After fsls_only works:** re-test with LS/FS/HS mice on the hub. If a specific mouse still fails:
   - check logs for `rg_usb_hid` slot/proto/descriptor parsing.
   - verify boot-protocol fallback path (currently triggers only when no usable report fields parsed for mouse/keyboard).
   - consider hub port power/reset timing issues.

## Files touched
- `components/retro-go/rg_storage.c` (added `.fsls_only = true` + comment) — currently causes boot failure on IDF 5.5.4 because hcd_dwc lacks HAL config support.

## Notes
- The `rg_storage.c` change is logically correct for the TT problem but depends on hcd_dwc fsls_only support; keep it together with the hcd_dwc fix.
- Managed components are duplicated per app (`launcher/managed_components`, `sm64-go/managed_components`, etc.); decide whether to patch all copies or the one used by the target build.
