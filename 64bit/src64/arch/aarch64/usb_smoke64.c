/* Pi 5 input probes run before arming the live USB transfers. */
#include <arch/arch64.h>
#include <arch/usb_xhci64.h>
#include <arch/aarch64_boot64.h>
#include <arch/aarch64_poll64.h>
#include <fifo64.h>
#include <usbhid64.h>

int aarch64_boot_smoke_mouse64(void)
{
	static const uint8_t report3[3] = { 0x05U, 0x05U, 0xfbU };
	static const uint8_t report4[4] = { 0x02U, 0x80U, 0x7fU, 0xffU };
	struct USBHID64_MOUSE_REPORT decoded;

	if (usbhid64_decode_mouse_report(report3, sizeof(report3), &decoded) != 0 ||
			decoded.buttons != 0x05U || decoded.dx != 5 || decoded.dy != -5 ||
			decoded.wheel != 0) {
		return -1;
	}
	if (usbhid64_decode_mouse_report(report4, sizeof(report4), &decoded) != 0 ||
			decoded.buttons != 0x02U || decoded.dx != -128 || decoded.dy != 127 ||
			decoded.wheel != -1) {
		return -2;
	}
	if (usbhid64_decode_mouse_report(report3, 2U, &decoded) == 0) {
		return -3;
	}
	return 0;
}

int aarch64_boot_smoke_keyboard64(uintptr_t rp1_base, uint32_t slot_id,
	const struct XHCI64_HID_RESULT *hid)
{
	struct XHCI64_KEY_RESULT xhci_key;
	struct FIFO64 hid_fifo;
	struct EVENT64 hid_event_buffer[2];
	struct EVENT64 hid_event;
	uint8_t hid_report[8];
	uint32_t hid_index;
	uint16_t key_make;
	uint16_t key_break;
	struct POLL_DEADLINE64 keyboard_test_deadline;
	uint64_t heartbeat_frequency;
	int status;

	xhci_key.modifier = 0;
	xhci_key.keycode = 0;
	xhci_key.endpoint_id = ((hid->endpoint_address & 0x0fU) << 1) + 1U;
	xhci_key.event_status = 0;
	xhci_key.event_control = 0;
	xhci_key.trb_pointer_low = 0;
	status = xhci64_keyboard_set_boot_protocol(rp1_base, slot_id, hid);
	if (status == 0) {
		status = xhci64_keyboard_arm(rp1_base, slot_id, hid);
	}
	arch64_dbg_puts("M6 keyboard test: press and release one letter key\n");
	heartbeat_frequency = aarch64_boot_frequency64();
	if (poll_deadline_init64(&keyboard_test_deadline, aarch64_boot_counter64(),
			heartbeat_frequency, 30U, 1U) != 0) {
		aarch64_poll_fail64("usb-keyboard", "boot-input", "CNTFRQ_EL0",
			0, heartbeat_frequency, -22);
		arch64_dbg_puts("M6k: USB keyboard test clock frequency invalid\n");
		return -1;
	}
	while (status == 0 && xhci_key.keycode == 0) {
		if (poll_deadline_expired64(&keyboard_test_deadline, aarch64_boot_counter64())) {
			status = -110;
			aarch64_poll_fail64("usb-keyboard", "boot-key-press", "EVENT_STATUS",
				0, xhci_key.event_status, status);
			break;
		}
		status = xhci64_keyboard_poll(rp1_base, slot_id,
			hid, hid_report);
		if (status == 0) {
			aarch64_boot_relax64();
			continue;
		}
		if (status < 0) {
			break;
		}
		if (usbhid64_keyboard_report_valid(hid_report, (size_t) status) != 0) {
			status = xhci64_keyboard_arm(rp1_base, slot_id, hid);
			continue;
		}
		xhci_key.modifier = hid_report[0];
		for (hid_index = 2U; hid_index < 8U; hid_index++) {
			if (usbhid64_key_transition(hid_report[hid_index], 1, &key_make) == 0) {
				xhci_key.keycode = hid_report[hid_index];
				break;
			}
		}
		if (xhci_key.keycode != 0) {
			status = 0;
		} else {
			status = xhci64_keyboard_arm(rp1_base, slot_id, hid);
		}
	}
	if (status != 0) {
		arch64_dbg_puts("M6k: USB keyboard report failed, status=");
		aarch64_boot_log_hex64((uint32_t) status);
		arch64_dbg_puts(" ep/mod/key=");
		aarch64_boot_log_hex64(xhci_key.endpoint_id);
		arch64_dbg_puts("/");
		aarch64_boot_log_hex64(xhci_key.modifier);
		arch64_dbg_puts("/");
		aarch64_boot_log_hex64(xhci_key.keycode);
		arch64_dbg_puts(" event=");
		aarch64_boot_log_hex64(xhci_key.event_status);
		arch64_dbg_puts("/");
		aarch64_boot_log_hex64(xhci_key.event_control);
		arch64_dbg_puts(" ptr-lo=");
		aarch64_boot_log_hex64(xhci_key.trb_pointer_low);
		arch64_dbg_puts("\n");
		return -1;
	}
	key_make = 0;
	key_break = 0;
	(void) poll_deadline_init64(&keyboard_test_deadline, aarch64_boot_counter64(),
		heartbeat_frequency, 30U, 1U);
	status = xhci64_keyboard_arm(rp1_base, slot_id, hid);
	while (status == 0) {
		int key_still_pressed = 0;

		if (poll_deadline_expired64(&keyboard_test_deadline, aarch64_boot_counter64())) {
			status = -110;
			aarch64_poll_fail64("usb-keyboard", "boot-key-release", "EVENT_STATUS",
				0, xhci_key.event_status, status);
			break;
		}
		status = xhci64_keyboard_poll(rp1_base, slot_id,
			hid, hid_report);
		if (status == 0) {
			aarch64_boot_relax64();
			continue;
		}
		if (status < 0) {
			break;
		}
		for (hid_index = 2U; hid_index < 8U; hid_index++) {
			if (hid_report[hid_index] == xhci_key.keycode) {
				key_still_pressed = 1;
				break;
			}
		}
		if (usbhid64_keyboard_report_valid(hid_report, (size_t) status) != 0) {
			key_still_pressed = 1;
		}
		if (key_still_pressed == 0) {
			status = 0;
			break;
		}
		status = xhci64_keyboard_arm(rp1_base, slot_id, hid);
	}
	if (status == 0) {
		status = usbhid64_key_transition((uint8_t) xhci_key.keycode, 1,
			&key_make);
	}
	if (status == 0) {
		status = usbhid64_key_transition((uint8_t) xhci_key.keycode, 0,
			&key_break);
	}
	if (status != 0) {
		arch64_dbg_puts("M6l: USB HID translation failed, status=");
		aarch64_boot_log_hex64((uint32_t) status);
		arch64_dbg_puts(" usage/release=");
		aarch64_boot_log_hex64(xhci_key.keycode);
		arch64_dbg_puts("/");
		aarch64_boot_log_hex64(0);
		arch64_dbg_puts("\n");
		return -1;
	}
	hid_event.type = 0;
	hid_event.data = 0;
	status = fifo64_init(&hid_fifo, 2U, hid_event_buffer, NULL);
	if (status == 0) {
		status = usbhid64_emit_transition(&hid_fifo,
			(uint8_t) xhci_key.keycode, 1);
	}
	if (status == 0) {
		status = usbhid64_emit_transition(&hid_fifo,
			(uint8_t) xhci_key.keycode, 0);
	}
	if (status == 0 && (fifo64_status(&hid_fifo) != 2U ||
			fifo64_get(&hid_fifo, &hid_event) != 0 ||
			hid_event.type != EVENT64_KEYBOARD ||
			hid_event.data != key_make)) {
		status = -2;
	}
	if (status == 0 && (fifo64_get(&hid_fifo, &hid_event) != 0 ||
			hid_event.type != EVENT64_KEYBOARD ||
			hid_event.data != key_break || fifo64_status(&hid_fifo) != 0)) {
		status = -3;
	}
	if (status != 0) {
		arch64_dbg_puts("M6m: USB keyboard FIFO failed, status=");
		aarch64_boot_log_hex64((uint32_t) status);
		arch64_dbg_puts(" remaining/type/data=");
		aarch64_boot_log_hex64(fifo64_status(&hid_fifo));
		arch64_dbg_puts("/");
		aarch64_boot_log_hex64(hid_event.type);
		arch64_dbg_puts("/");
		aarch64_boot_log_hex64(hid_event.data);
		arch64_dbg_puts("\n");
		arch64_panic_blink(27);
	}
	return 0;
}
