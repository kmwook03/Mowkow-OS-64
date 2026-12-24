/* Intel gigabit Ethernet with legacy descriptors, polled: no interrupt is ever
 * enabled. Register names follow Intel's 8254x and 82574 manuals.
 */
#include <arch/x86_boot64.h>
#include <e1000_64.h>
#include <kstring64.h>
#include <memory64.h>
#include <pci64.h>
#include <timer64.h>

#define ID_82540EM 0x100e8086U
#define ID_82574L 0x10d38086U

#define REG_CTRL 0x0000
#define REG_STATUS 0x0008
#define REG_ICR 0x00c0
#define REG_IMC 0x00d8
#define REG_RCTL 0x0100
#define REG_TCTL 0x0400
#define REG_TIPG 0x0410
#define REG_RDBAL 0x2800
#define REG_TDBAL 0x3800
#define REG_MTA 0x5200
#define REG_RAL 0x5400
#define REG_RAH 0x5404
/* From the base registers of either ring. */
#define RING_HIGH 0x04
#define RING_BYTES 0x08
#define RING_HEAD 0x10
#define RING_TAIL 0x18

#define CTRL_SLU 0x00000040U
#define CTRL_RST 0x04000000U
#define RCTL_EN 0x00000002U
#define RCTL_BAM 0x00008000U
#define RCTL_SECRC 0x04000000U
#define TCTL_EN 0x00000002U
#define TCTL_PSP 0x00000008U
#define TCTL_TIMING 0x000400f0U
#define TIPG_COPPER 0x0060200aU
#define RAH_VALID 0x80000000U

#define TX_LAST 0x01U
#define TX_CHECKSUM 0x02U
#define TX_REPORT 0x08U
#define DONE 0x01U
#define RX_WHOLE 0x02U

#define TX_COUNT 64U
#define RX_COUNT 128U
#define BUFFER_BYTES 2048U
#define RESET_TIMEOUT_MS 100U

struct TX_DESCRIPTOR64 {
	uint64_t address;
	uint16_t length;
	uint8_t checksum_offset;
	uint8_t command;
	uint8_t status;
	uint8_t checksum_start;
	uint16_t special;
};

struct RX_DESCRIPTOR64 {
	uint64_t address;
	uint16_t length;
	uint16_t checksum;
	uint8_t status;
	uint8_t errors;
	uint16_t special;
};

/* One allocation the device reads and writes: below 4 GiB, where memory is mapped
 * at its own address.
 */
struct RINGS64 {
	volatile struct TX_DESCRIPTOR64 tx[TX_COUNT];
	volatile struct RX_DESCRIPTOR64 rx[RX_COUNT];
	uint8_t tx_buffers[TX_COUNT][BUFFER_BYTES];
	uint8_t rx_buffers[RX_COUNT][BUFFER_BYTES];
};

_Static_assert(sizeof(struct TX_DESCRIPTOR64) == 16 && sizeof(struct RX_DESCRIPTOR64) == 16,
	"descriptor layout");
_Static_assert(offsetof(struct RINGS64, rx) % 128 == 0, "ring alignment");

static volatile uint8_t *registers64;
static struct RINGS64 *rings64;
static unsigned int tx_next64;
static unsigned int rx_next64;

static uint32_t read64(uint32_t offset)
{
	return *(volatile uint32_t *) (registers64 + offset);
}

/* x86 keeps stores in order, so a descriptor is written before its tail moves. */
static void write64(uint32_t offset, uint32_t value)
{
	__asm__ volatile ("" : : : "memory");
	*(volatile uint32_t *) (registers64 + offset) = value;
}

static uint8_t *transmit_buffer64(void)
{
	return rings64->tx[tx_next64].status & DONE ? rings64->tx_buffers[tx_next64] : NULL;
}

static void transmit64(size_t size)
{
	volatile struct TX_DESCRIPTOR64 *descriptor = &rings64->tx[tx_next64];

	descriptor->length = (uint16_t) size;
	descriptor->command = TX_LAST | TX_CHECKSUM | TX_REPORT;
	descriptor->status = 0;
	tx_next64 = (tx_next64 + 1) % TX_COUNT;
	write64(REG_TDBAL + RING_TAIL, tx_next64);
}

static void release64(void)
{
	rings64->rx[rx_next64].status = 0;
	/* The tail is the last descriptor the device may not use yet. */
	write64(REG_RDBAL + RING_TAIL, rx_next64);
	rx_next64 = (rx_next64 + 1) % RX_COUNT;
}

static size_t receive64(const uint8_t **frame)
{
	volatile struct RX_DESCRIPTOR64 *descriptor;

	/* At most once around, past what is damaged or longer than a frame may be. */
	for (unsigned int i = 0; i < RX_COUNT; i++) {
		descriptor = &rings64->rx[rx_next64];
		if (!(descriptor->status & DONE)) { return 0; }
		__asm__ volatile ("" : : : "memory");
		if ((descriptor->status & RX_WHOLE) && descriptor->errors == 0 &&
			descriptor->length != 0 && descriptor->length <= NET64_FRAME_MAX) {
			*frame = rings64->rx_buffers[rx_next64];
			return descriptor->length;
		}
		release64();
	}
	return 0;
}

static struct NET_DEVICE64 device64 = {
	.transmit_buffer = transmit_buffer64,
	.transmit = transmit64,
	.receive = receive64,
	.release = release64,
};

static int reset64(void)
{
	uint64_t deadline = poll_deadline64(RESET_TIMEOUT_MS);

	write64(REG_IMC, 0xffffffffU);
	write64(REG_CTRL, read64(REG_CTRL) | CTRL_RST);
	while (read64(REG_CTRL) & CTRL_RST) {
		if (poll_deadline_expired64(deadline)) { return -110; }
	}
	write64(REG_IMC, 0xffffffffU);
	(void) read64(REG_ICR);
	return 0;
}

static void ring64(uint32_t base, volatile const void *descriptors, uint32_t bytes)
{
	write64(base, (uint32_t) (uintptr_t) descriptors);
	write64(base + RING_HIGH, (uint32_t) ((uint64_t) (uintptr_t) descriptors >> 32));
	write64(base + RING_BYTES, bytes);
	write64(base + RING_HEAD, 0);
	write64(base + RING_TAIL, 0);
}

static void start64(void)
{
	uint32_t low = read64(REG_RAL), high = read64(REG_RAH);

	/* Reset loads the station address from the EEPROM. */
	for (int i = 0; i < 4; i++) { device64.mac[i] = (uint8_t) (low >> (8 * i)); }
	for (int i = 0; i < 2; i++) { device64.mac[4 + i] = (uint8_t) (high >> (8 * i)); }
	write64(REG_RAH, high | RAH_VALID);
	for (uint32_t i = 0; i < 128; i++) { write64(REG_MTA + i * 4, 0); }
	for (unsigned int i = 0; i < TX_COUNT; i++) {
		rings64->tx[i].address = (uintptr_t) rings64->tx_buffers[i];
		rings64->tx[i].status = DONE;
	}
	for (unsigned int i = 0; i < RX_COUNT; i++) {
		rings64->rx[i].address = (uintptr_t) rings64->rx_buffers[i];
	}
	write64(REG_CTRL, read64(REG_CTRL) | CTRL_SLU);
	ring64(REG_TDBAL, rings64->tx, sizeof(rings64->tx));
	write64(REG_TIPG, TIPG_COPPER);
	write64(REG_TCTL, TCTL_EN | TCTL_PSP | TCTL_TIMING);
	ring64(REG_RDBAL, rings64->rx, sizeof(rings64->rx));
	/* Buffers of 2048 bytes are size 0; frames come without their checksum. */
	write64(REG_RCTL, RCTL_EN | RCTL_BAM | RCTL_SECRC);
	write64(REG_RDBAL + RING_TAIL, RX_COUNT - 1);
}

const struct NET_DEVICE64 *e1000_64_probe(void)
{
	uint32_t bdf = pci64_find_class(0x02, 0x00), id, command, bar;
	int status;

	if (bdf == PCI64_NONE) { return NULL; }
	id = pci64_read32(bdf, 0x00);
	bar = pci64_read32(bdf, PCI64_REG_BAR0);
	/* Memory space, and not above 4 GiB. */
	if ((id != ID_82540EM && id != ID_82574L) || (bar & 1U) != 0 || (bar & ~0xfU) == 0 ||
		((bar & 6U) == 4U && pci64_read32(bdf, PCI64_REG_BAR0 + 4) != 0)) {
		x86_boot_log64("net: unsupported device id=");
		x86_boot_log_uint64(id);
		x86_boot_log64("\r\n");
		return NULL;
	}
	rings64 = (struct RINGS64 *) memman64_alloc_4k(&memman64, sizeof(*rings64));
	if (rings64 == NULL) { return NULL; }
	memset(rings64, 0, sizeof(*rings64));
	registers64 = (volatile uint8_t *) (uintptr_t) (bar & ~0xfU);
	/* The upper half is status bits that a one clears. */
	command = pci64_read32(bdf, PCI64_REG_COMMAND) & 0xffffU;
	pci64_write32(bdf, PCI64_REG_COMMAND,
		command | PCI64_COMMAND_MEMORY | PCI64_COMMAND_MASTER);
	status = reset64();
	if (status != 0) {
		x86_boot_log64("net: e1000 reset timeout STATUS=");
		x86_boot_log_uint64(read64(REG_STATUS));
		x86_boot_log64("\r\n");
		pci64_write32(bdf, PCI64_REG_COMMAND, command);
		(void) memman64_free_4k(&memman64, (uintptr_t) rings64, sizeof(*rings64));
		return NULL;
	}
	start64();
	return &device64;
}
