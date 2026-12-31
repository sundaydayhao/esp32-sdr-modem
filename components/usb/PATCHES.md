# Local patches to the ESP-IDF v5.5.5 `usb` component

Copied from ESP-IDF v5.5.5 (`components/usb`, tag v5.5.5, Apache-2.0, see LICENSE) without the
`host_test` and `test_apps` folders. A project component named `usb` replaces the IDF one, so the
build picks this copy. Drop it when ESP-IDF ships the fix, or when the project moves to an IDF
release that takes the USB host stack from the `espressif/usb` managed component.

## Packet error on a bulk or control QTD

`_buffer_parse_bulk()` and `_buffer_parse_ctrl()` in `hcd_dwc.c` asserted that the QTD status was
SUCCESS. A QTD can finish with PKTERR (CRC, timeout, bit stuffing) without the channel raising an
error interrupt, so the HCD parsed it as a completed URB and the assertion rebooted the board:

    assert failed: _buffer_parse_bulk hcd_dwc.c (desc_status == USB_DWC_HAL_XFER_DESC_STS_SUCCESS)

Seen on an ESP32-S31-Korvo-1 with an R820T RTL-SDR (same DWC host controller and HCD code), once in
about a thousand retunes, on the first bulk IN transfers after the stream restarts. The patch
reports such a URB as `USB_TRANSFER_STATUS_ERROR` with no data; `main/rtlsdr.c` then restarts the
bulk stream, and reopens the dongle only after three errors in a row.
