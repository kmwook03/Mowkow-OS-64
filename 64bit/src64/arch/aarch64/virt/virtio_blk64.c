/* One in-flight request under block64's device mutex. No caller memory is
 * exposed to delayed DMA, even after an unacknowledged device reset.
 */
#include <arch/aarch64_poll64.h>
#include <arch/virtio64.h>
#include <block64.h>
#include <kstring64.h>
#include "../platform_io64.h"

#define BLK_RO64 (1U << 5)
#define BLK_FLUSH64 (1U << 9)
#define CHUNK64 8U

enum REQUEST64 { READ64 = 0, WRITE64 = 1, FLUSH64 = 4 };

static uintptr_t base64;
static uint64_t capacity64;
static int io_error64;

/* ext2 can still mount read-only after a failed dirty mark or flush.
 * Keep that failure visible to the boot task even after a successful read.
 */
int virtio_blk_boot_error64(void)
{
	return io_error64;
}
static struct VIRTIO_QUEUE64 queue64;
static struct {
	uint32_t type, reserved;
	uint64_t sector;
} header64;
static uint8_t data64[CHUNK64 * BLOCK64_SECTOR_SIZE];
static uint8_t status64;

static int offline64(int error)
{
	io_error64 = error;
	capacity64 = 0;
	/* Probe can retry only after this same device acknowledges reset. */
	if (!virtio_reset64(base64)) { base64 = 0; }
	return error;
}

static int fail64(const char *stage, int error)
{
	uintptr_t reg = base64 + VIRTIO_STATUS64;

	aarch64_poll_fail64("virtio-blk", stage, "Status", reg, a64_read32_64(reg), error);
	return offline64(error);
}

static int request64(enum REQUEST64 type, uint64_t lba, uint32_t bytes)
{
	struct VIRTIO_BUFFER64 chain[3];
	struct VIRTIO_USED64 used;
	struct POLL_DEADLINE64 deadline;
	uint16_t count = 0;
	int error;

	header64.type = type;
	header64.sector = lba;
	status64 = 0xff;
	chain[count++] = (struct VIRTIO_BUFFER64) { &header64, sizeof(header64), 0 };
	if (bytes) {
		chain[count++] = (struct VIRTIO_BUFFER64) { data64, bytes, type == READ64 };
	}
	chain[count++] = (struct VIRTIO_BUFFER64) { &status64, 1, 1 };
	error = virtio_post64(&queue64, 0, chain, count, 1);
	if (error) { return fail64("submit", error); }
	poll_deadline_init64(&deadline, a64_counter64(), a64_frequency64(), 2, 1);
	for (;;) {
		error = virtio_take64(&queue64, &used);
		if (error != -11) { break; }
		if (poll_deadline_expired64(&deadline, a64_counter64())) {
			return fail64("completion timeout", -110);
		}
		a64_relax64();
	}
	if (error || status64 > 2) { return fail64("invalid completion", -5); }
	if (status64) {
		/* An I/O error can complete without returning read data. */
		error = status64 == 1 ? -5 : -95;
		io_error64 = error;
		aarch64_poll_fail64("virtio-blk", type == READ64 ? "read" :
			(type == WRITE64 ? "write" : "flush"), "request status",
			(uintptr_t) &status64, status64, error);
		return error;
	}
	if (type == READ64 && used.length != bytes + 1) { return fail64("short read", -5); }
	return 0;
}

static int transfer64(uint64_t lba, uint32_t count, uint8_t *dst, const uint8_t *src)
{
	uintptr_t buffer = dst ? (uintptr_t) dst : (uintptr_t) src;

	if (!capacity64) { return -5; }
	if (!buffer || !count || lba >= capacity64 || count > capacity64 - lba ||
		count > (UINTPTR_MAX - buffer) / BLOCK64_SECTOR_SIZE) { return -22; }
	while (count) {
		uint32_t n = count > CHUNK64 ? CHUNK64 : count;
		uint32_t bytes = n * BLOCK64_SECTOR_SIZE;
		int error;

		if (src) { memcpy(data64, src, bytes); }
		error = request64(src ? WRITE64 : READ64, lba, bytes);
		if (error) { return error; }
		if (src) { src += bytes; }
		else {
			memcpy(dst, data64, bytes);
			dst += bytes;
		}
		lba += n;
		count -= n;
	}
	return 0;
}

static int read64(uint64_t lba, uint32_t count, void *dst)
{
	return transfer64(lba, count, dst, NULL);
}

static int write64(uint64_t lba, uint32_t count, const void *src)
{
	return transfer64(lba, count, NULL, src);
}

static int flush64(void)
{
	return capacity64 ? request64(FLUSH64, 0, 0) : -5;
}

static uint64_t sectors64(void) { return capacity64; }

int virtio_blk_probe64(const struct VIRT_BOARD64 *board, const struct BLOCK64_OPS **out)
{
	static const struct BLOCK64_OPS ops = {
		"virtio-blk", read64, write64, sectors64, flush64
	};
	uint32_t generation, low, high;
	int error;

	if (base64 && (capacity64 || virtio_reset64(base64))) { return -16; }
	base64 = virtio_find64(board, 2, 0);
	if (!base64) { return -19; }
	error = virtio_begin64(base64, BLK_FLUSH64, BLK_RO64);
	if (error) { return fail64("features or reset", error); }
	error = virtio_queue_init64(base64, &queue64, 0, 3);
	if (error) { return fail64("queue setup", error); }
	/* Reject torn config reads. Live resizing is unsupported. */
	generation = a64_read32_64(base64 + 0xfc);
	low = a64_read32_64(base64 + 0x100);
	high = a64_read32_64(base64 + 0x104);
	if ((!low && !high) || generation != a64_read32_64(base64 + 0xfc)) {
		return fail64("capacity", -5);
	}
	if (virtio_ready64(base64)) { return fail64("driver ready", -5); }
	capacity64 = ((uint64_t) high << 32) | low;
	io_error64 = 0;
	*out = &ops;
	return 0;
}
