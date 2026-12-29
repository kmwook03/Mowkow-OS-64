/* Read the flat, root-addressed devices of QEMU virt-8.2 before allocation.
 * Do not treat a child bus address as a physical address.
 */
#include <arch/aarch64_virt64.h>
#include <arch/aarch64_boot64.h>
#include <kstring64.h>

#define FDT_BEGIN_NODE64 1U
#define FDT_END_NODE64 2U
#define FDT_PROP64 3U
#define FDT_NOP64 4U
#define FDT_END64 9U
#define MAX_PROPERTIES64 32U

struct PROPERTY64 {
	const char *name;
	const uint8_t *data;
	size_t size;
};

struct NODE64 {
	struct PROPERTY64 properties[MAX_PROPERTIES64];
	size_t count;
};

struct TREE64 {
	const uint8_t *cursor, *end, *strings;
	size_t strings_size;
	struct VIRT_BOARD64 board;
	uint32_t interrupt_parent;
	size_t slots;
	const char *reason;
};

static uint32_t cell64(const uint8_t *p)
{
	return (uint32_t) p[0] << 24 | (uint32_t) p[1] << 16 |
		(uint32_t) p[2] << 8 | p[3];
}

static uint64_t pair64(const uint8_t *p)
{
	return (uint64_t) cell64(p) << 32 | cell64(p + 4);
}

static int header64(struct TREE64 *tree, const uint8_t *p, size_t available)
{
	uint32_t total, structure, strings, reserve, text_bytes, data_bytes;

	if (!p || available < 40 || (uintptr_t) p > UINTPTR_MAX - 40 ||
		cell64(p) != 0xd00dfeedU || cell64(p + 20) != 17 || cell64(p + 24) != 16) {
		return -22;
	}
	total = cell64(p + 4);
	structure = cell64(p + 8);
	strings = cell64(p + 12);
	reserve = cell64(p + 16);
	text_bytes = cell64(p + 32);
	data_bytes = cell64(p + 36);
	/* Require ordered, disjoint blocks and the empty reservation map of
	 * direct -kernel boot. Never silently release a firmware reservation.
	 */
	if (total > available || total > VIRT_DTB_MAX64 || (uintptr_t) p > UINTPTR_MAX - total ||
		reserve < 40 || (reserve & 7) || reserve > structure || structure - reserve < 16 ||
		(structure & 3) || (data_bytes & 3) || structure > strings ||
		data_bytes > strings - structure || strings > total || text_bytes > total - strings ||
		pair64(p + reserve) || pair64(p + reserve + 8)) {
		return -22;
	}
	tree->cursor = p + structure;
	tree->end = tree->cursor + data_bytes;
	tree->strings = p + strings;
	tree->strings_size = text_bytes;
	return 0;
}

/* Both ends are word aligned, so rounding a fitting field to a word is safe. */
static int advance64(struct TREE64 *tree, size_t bytes)
{
	if (bytes > (size_t) (tree->end - tree->cursor)) { return -22; }
	tree->cursor += (bytes + 3U) & ~(size_t) 3;
	return 0;
}

static size_t string_bytes64(const uint8_t *p, size_t size)
{
	for (size_t i = 0; i < size; i++) {
		if (p[i] == 0) { return i + 1; }
	}
	return 0;
}

static const struct PROPERTY64 *find64(const struct NODE64 *node, const char *name)
{
	for (size_t i = 0; i < node->count; i++) {
		if (!strcmp(node->properties[i].name, name)) { return &node->properties[i]; }
	}
	return NULL;
}

static int property64(struct TREE64 *tree, struct NODE64 *node)
{
	const uint8_t *header = tree->cursor;
	uint32_t offset, size;
	const char *name;
	size_t limit;

	if (node->count == MAX_PROPERTIES64 || advance64(tree, 8)) { return -22; }
	size = cell64(header);
	offset = cell64(header + 4);
	if (offset >= tree->strings_size) { return -22; }
	limit = tree->strings_size - offset;
	name = (const char *) tree->strings + offset;
	if (string_bytes64(tree->strings + offset, limit < 64 ? limit : 64) <= 1 ||
		find64(node, name)) { return -22; }
	node->properties[node->count++] = (struct PROPERTY64) { name, tree->cursor, size };
	return advance64(tree, size);
}

static int equals64(const struct PROPERTY64 *p, const char *text)
{
	return p && p->size == strlen(text) + 1 && !memcmp(p->data, text, p->size);
}

static int compatible64(const struct PROPERTY64 *p, const char *text)
{
	if (!p) { return 0; }
	/* The caller has checked the final terminator. */
	for (size_t i = 0; i < p->size;) {
		const char *entry = (const char *) p->data + i;

		if (!strcmp(entry, text)) { return 1; }
		i += strlen(entry) + 1;
	}
	return 0;
}

static uint32_t number64(const struct NODE64 *node, const char *name)
{
	const struct PROPERTY64 *p = find64(node, name);

	return p && p->size == 4 ? cell64(p->data) : 0;
}

static int range64(struct VIRT_RANGE64 *out, const uint8_t *data, uint64_t alignment,
	uint64_t minimum, uint64_t limit)
{
	uint64_t start = pair64(data), size = pair64(data + 8);

	if (out->end || !start || start >= limit || size < minimum || size > limit - start ||
		((start | size) & (alignment - 1))) { return -22; }
	*out = (struct VIRT_RANGE64) { start, start + size };
	return 0;
}

static int timer64(struct VIRT_BOARD64 *board, const struct PROPERTY64 *irq)
{
	uint32_t used = 0;

	if (board->timer_irq || !irq || irq->size != 48) { return -22; }
	for (size_t i = 0; i < irq->size; i += 12) {
		const uint8_t *p = irq->data + i;
		uint32_t ppi = cell64(p + 4);

		if (cell64(p) != 1 || ppi >= 16 || (used & (1U << ppi)) ||
			cell64(p + 8) != 0x104) { return -22; }
		used |= 1U << ppi;
		/* The second GIC specifier is the non-secure physical timer. */
		if (i == 12) { board->timer_irq = 16 + ppi; }
	}
	return board->timer_irq == AARCH64_TIMER_PPI64 ? 0 : -22;
}

static int device64(struct TREE64 *tree, const struct NODE64 *node, unsigned int depth)
{
	struct VIRT_BOARD64 *board = &tree->board;
	const struct PROPERTY64 *type = find64(node, "compatible");
	const struct PROPERTY64 *reg = find64(node, "reg");
	const struct PROPERTY64 *status = find64(node, "status");

	if (type && (!type->size || type->data[type->size - 1])) { return -22; }
	if (depth == 1) {
		tree->reason = "virt root";
		tree->interrupt_parent = number64(node, "interrupt-parent");
		if (!compatible64(type, "linux,dummy-virt") || !tree->interrupt_parent ||
			tree->interrupt_parent == UINT32_MAX || number64(node, "#address-cells") != 2 ||
			number64(node, "#size-cells") != 2) { return -22; }
		return 0;
	}
	if (depth != 2 || (status && !equals64(status, "okay") && !equals64(status, "ok"))) {
		return 0;
	}
	if (equals64(find64(node, "device_type"), "memory")) {
		tree->reason = "RAM";
		if (!reg || reg->size != 16 || pair64(reg->data) != VIRT_RAM_BASE64) { return -22; }
		return range64(&board->ram, reg->data, 4096, 4096, UINT64_MAX);
	}
	if (compatible64(type, "arm,psci-0.2")) {
		tree->reason = "PSCI method";
		if (board->psci_hvc || !equals64(find64(node, "method"), "hvc")) { return -22; }
		board->psci_hvc = 1;
	} else if (compatible64(type, "arm,armv8-timer")) {
		tree->reason = "timer";
		if (find64(node, "interrupt-parent") &&
			number64(node, "interrupt-parent") != tree->interrupt_parent) { return -22; }
		return timer64(board, find64(node, "interrupts"));
	} else if (compatible64(type, "arm,cortex-a15-gic")) {
		const struct PROPERTY64 *controller = find64(node, "interrupt-controller");

		tree->reason = "GICv2";
		if (!controller || controller->size || number64(node, "#interrupt-cells") != 3 ||
			number64(node, "phandle") != tree->interrupt_parent || !reg || reg->size != 32 ||
			range64(&board->distributor, reg->data, 4096, 4096, VIRT_RAM_BASE64)) {
			return -22;
		}
		return range64(&board->cpu, reg->data + 16, 4096, 4096, VIRT_RAM_BASE64);
	} else if (compatible64(type, "arm,pl011")) {
		tree->reason = "PL011";
		if (!reg || reg->size != 16 || pair64(reg->data) != VIRT_PL011_BASE64) { return -22; }
		return range64(&board->uart, reg->data, 4096, 4096, VIRT_RAM_BASE64);
	} else if (compatible64(type, "qemu,fw-cfg-mmio")) {
		tree->reason = "fw_cfg";
		if (!reg || reg->size != 16) { return -22; }
		return range64(&board->fw_cfg, reg->data, 8, 24, VIRT_RAM_BASE64);
	} else if (compatible64(type, "virtio,mmio")) {
		const struct PROPERTY64 *coherent = find64(node, "dma-coherent");

		if (!coherent || coherent->size) { tree->reason = "VirtIO DMA coherence"; return -22; }
		tree->reason = "VirtIO MMIO";
		if (!reg || reg->size != 16 || tree->slots == VIRT_SLOTS64) { return -22; }
		return range64(&board->slots[tree->slots++], reg->data, 512, 512, VIRT_RAM_BASE64);
	}
	return 0;
}

static int walk64(struct TREE64 *tree)
{
	struct NODE64 node;
	unsigned int depth = 0;
	int started = 0, properties = 0;

	while (tree->cursor < tree->end) {
		uint32_t token = cell64(tree->cursor);

		tree->cursor += 4;
		if (token == FDT_NOP64) { continue; }
		if (token == FDT_PROP64) {
			if (!properties || property64(tree, &node)) { return -22; }
			continue;
		}
		/* Properties precede children. Consume them once, without recursion
		 * or retaining pointers to a parent node.
		 */
		if (properties && device64(tree, &node, depth)) { return -22; }
		properties = 0;
		tree->reason = "structure";
		if (token == FDT_BEGIN_NODE64) {
			const uint8_t *name = tree->cursor;
			size_t bytes = string_bytes64(name, (size_t) (tree->end - name));

			if (!bytes || depth == 16 || (!depth && started) ||
				((bytes == 1) != (depth == 0)) || advance64(tree, bytes)) { return -22; }
			if (depth == 1 && !strcmp((const char *) name, "reserved-memory")) {
				tree->reason = "reserved-memory";
				return -22;
			}
			depth++;
			started = properties = 1;
			node.count = 0;
		} else if (token == FDT_END_NODE64 && depth) {
			depth--;
		} else if (token == FDT_END64 && started && !depth && tree->cursor == tree->end) {
			return 0;
		} else {
			return -22;
		}
	}
	return -22;
}

static const char *validate_devices64(const struct TREE64 *tree)
{
	const struct VIRT_BOARD64 *b = &tree->board;

	if (!b->ram.end) { return "missing RAM"; }
	if (!b->uart.end) { return "missing PL011"; }
	if (!b->distributor.end) { return "missing GICv2"; }
	if (!b->fw_cfg.end) { return "missing fw_cfg"; }
	if (!b->timer_irq) { return "missing timer"; }
	if (!b->psci_hvc) { return "missing PSCI"; }
	if (tree->slots != VIRT_SLOTS64) { return "missing VirtIO MMIO"; }
	for (size_t i = 0; i < VIRT_MMIO_COUNT64; i++) {
		struct VIRT_RANGE64 current = virt_mmio_range64(b, i);

		for (size_t j = 0; j < i; j++) {
			struct VIRT_RANGE64 prior = virt_mmio_range64(b, j);

			if (current.start < prior.end && prior.start < current.end) {
				return "overlapping MMIO";
			}
		}
	}
	return NULL;
}

int virt_parse_dtb64(const void *blob, size_t available,
	struct VIRT_BOARD64 *board, const char **reason)
{
	struct TREE64 tree = { 0 };

	if (!board || !reason) { return -22; }
	*reason = "header";
	if (header64(&tree, blob, available)) { return -22; }
	tree.reason = "structure";
	if (walk64(&tree)) {
		*reason = tree.reason;
		return -22;
	}
	*reason = validate_devices64(&tree);
	if (*reason) { return -22; }
	*board = tree.board;
	return 0;
}
