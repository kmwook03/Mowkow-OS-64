/* Build a v17 tree independently, including non-root buses and reversed slots. */
#include <arch/aarch64_virt64.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint8_t blob64[16384], names64[4096];
static size_t pos64, used64;

static void put64(size_t at, uint32_t value)
{
	assert(at <= sizeof(blob64) - 4);
	for (unsigned int i = 0; i < 4; i++) {
		blob64[at + i] = (uint8_t) (value >> (24 - 8 * i));
	}
}

static size_t word64(uint32_t value)
{
	put64(pos64, value);
	pos64 += 4;
	return pos64 - 4;
}

static void bytes64(const char *text, size_t length)
{
	assert(length <= sizeof(blob64) - pos64);
	memcpy(blob64 + pos64, text, length);
	pos64 = (pos64 + length + 3) & ~(size_t) 3;
}

static void begin64(const char *name)
{
	word64(1);
	bytes64(name, strlen(name) + 1);
}

static size_t prop64(const char *name, size_t size)
{
	size_t bytes = strlen(name) + 1;

	word64(3);
	word64((uint32_t) size);
	word64((uint32_t) used64);
	assert(bytes <= sizeof(names64) - used64);
	memcpy(names64 + used64, name, bytes);
	used64 += bytes;
	return pos64;
}

static size_t text64(const char *name, const char *value)
{
	size_t bytes = strlen(value) + 1;
	size_t offset = prop64(name, bytes);

	bytes64(value, bytes);
	return offset;
}

static size_t reg64(uint32_t start, uint32_t size)
{
	size_t offset = word64(0);

	word64(start);
	word64(0);
	word64(size);
	return offset;
}

static void reject64(size_t length)
{
	struct VIRT_BOARD64 board = { .timer_irq = 999 };
	const char *reason = NULL;

	assert(virt_parse_dtb64(blob64, length, &board, &reason) == -22);
	assert(reason && board.timer_irq == 999 && !board.ram.end);
}

static void corrupt64(size_t offset, uint32_t value)
{
	uint8_t saved[4];

	memcpy(saved, blob64 + offset, 4);
	put64(offset, value);
	reject64(pos64);
	memcpy(blob64 + offset, saved, 4);
}

int main(void)
{
	struct VIRT_BOARD64 board;
	const char *reason;
	size_t cells, ram, uart, cpu, fw, timer, method, slot = 0, strings, end;
	size_t address_name, size_name, uart_type;

	pos64 = 56;
	begin64("");
	word64(4);
	text64("compatible", "linux,dummy-virt");
	address_name = used64;
	prop64("#address-cells", 4);
	cells = word64(2);
	size_name = prop64("#size-cells", 4) - 4;
	word64(2);
	prop64("interrupt-parent", 4);
	word64(7);
	begin64("memory@40000000");
	text64("device_type", "memory");
	prop64("reg", 16);
	ram = reg64(0x40000000, 0x40000000);
	word64(2);
	begin64("intc@8000000");
	text64("compatible", "arm,cortex-a15-gic");
	prop64("#interrupt-cells", 4);
	word64(3);
	prop64("interrupt-controller", 0);
	prop64("phandle", 4);
	word64(7);
	prop64("reg", 32);
	reg64(0x8000000, 65536);
	cpu = reg64(0x8010000, 65536);
	begin64("child");
	text64("compatible", "virtio,mmio");
	word64(2);
	word64(2);
	begin64("pl011@9000000");
	uart_type = text64("compatible", "arm,pl011");
	prop64("reg", 16);
	uart = reg64(0x9000000, 4096);
	word64(2);
	begin64("fw-cfg@9020000");
	text64("compatible", "qemu,fw-cfg-mmio");
	prop64("reg", 16);
	fw = reg64(0x9020000, 24);
	word64(2);
	begin64("timer");
	text64("compatible", "arm,armv8-timer");
	timer = prop64("interrupts", 48);
	for (int i = 0; i < 4; i++) {
		word64(1);
		word64((uint32_t[]) { 13, 14, 11, 10 }[i]);
		word64(0x104);
	}
	word64(2);
	begin64("psci");
	text64("compatible", "arm,psci-0.2");
	method = text64("method", "hvc");
	word64(2);
	for (int i = 31; i >= 0; i--) {
		uint32_t address = 0xa000000 + (uint32_t) i * 512;
		char name[32];

		snprintf(name, sizeof(name), "virtio_mmio@%x", address);
		begin64(name);
		prop64("dma-coherent", 0);
		text64("compatible", "virtio,mmio");
		prop64("reg", 16);
		slot = reg64(address, 512);
		word64(2);
	}
	word64(2);
	end = word64(9);
	strings = pos64;
	memcpy(blob64 + pos64, names64, used64);
	pos64 += used64;
	put64(0, 0xd00dfeed);
	put64(4, pos64);
	put64(8, 56);
	put64(12, strings);
	put64(16, 40);
	put64(20, 17);
	put64(24, 16);
	put64(32, used64);
	put64(36, strings - 56);

	assert(!virt_parse_dtb64(blob64, pos64, &board, &reason) && !reason);
	for (size_t i = 0; i < pos64; i++) { reject64(i); }
	corrupt64(0, 0);
	corrupt64(4, UINT32_MAX);
	corrupt64(8, 52);
	corrupt64(12, 60);
	corrupt64(16, 41);
	corrupt64(32, used64 - 1);
	corrupt64(36, strings - 60);
	corrupt64(40, 1);
	corrupt64(56, 2);
	corrupt64(cells, 1);
	corrupt64(size_name, address_name); /* duplicate property */
	corrupt64(cells - 4, UINT32_MAX);
	corrupt64(cells - 8, UINT32_MAX);
	corrupt64(ram + 4, 0);
	put64(ram + 8, UINT32_MAX);
	corrupt64(ram + 12, 0xfffff000);
	put64(ram + 8, 0);
	corrupt64(uart_type, 0x61626364); /* missing PL011 */
	corrupt64(uart + 4, 0x9001000);
	corrupt64(uart + 12, 16);
	corrupt64(cpu + 4, 0x8000000);
	corrupt64(fw + 4, 0x40000000);
	corrupt64(timer - 8, 12);
	corrupt64(timer + 16, 15);
	corrupt64(method, 0x736d6300);
	corrupt64(method, 0x68766378);
	corrupt64(slot + 4, 0xa000200);
	corrupt64(slot + 4, 0xa000001);
	corrupt64(slot + 4, 0x9000000);
	corrupt64(slot, 1);
	corrupt64(slot - 40, 0); /* missing DMA coherence */
	corrupt64(slot - 24, 0x61626364); /* missing slot */
	corrupt64(end, 4);

	memset(blob64, 0, sizeof(blob64));
	assert(board.ram.start == 0x40000000 && board.ram.end == 0x80000000);
	assert(board.uart.start == 0x9000000 && board.fw_cfg.end == 0x9020018);
	assert(board.distributor.start == 0x8000000 && board.cpu.start == 0x8010000);
	assert(board.timer_irq == 30 && board.psci_hvc);
	assert(board.slots[0].start == 0xa003e00 && board.slots[31].end == 0xa000200);
	return 0;
}
