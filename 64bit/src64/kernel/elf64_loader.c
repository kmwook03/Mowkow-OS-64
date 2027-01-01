#include <elf64_loader.h>
#include <fd64.h>
#include <memory64.h>
#include <process_file64.h>
#include <stddef.h>
#include <stdint.h>
#include <uapi/unix64.h>

#define EI_NIDENT 16
#define ET_EXEC 2
#define EM_X86_64 62
#define EM_AARCH64 183
#define PT_LOAD 1
#define PT_DYNAMIC64 2
#define PT_INTERP64 3
#define PT_NOTE64 4
#define PT_TLS64 7
#define PF_X64 0x1U
#define PF_W64 0x2U
#define PF_R64 0x4U
#define PF_MASK64 (PF_X64 | PF_W64 | PF_R64)
#define ELF_VERSION64 1
#define USER_IMAGE_MIN USER_IMAGE_BASE64
#define USER_IMAGE_MAX USER_IMAGE_END64

struct ELF64_EHDR {
	unsigned char e_ident[EI_NIDENT];
	uint16_t e_type;
	uint16_t e_machine;
	uint32_t e_version;
	uint64_t e_entry;
	uint64_t e_phoff;
	uint64_t e_shoff;
	uint32_t e_flags;
	uint16_t e_ehsize;
	uint16_t e_phentsize;
	uint16_t e_phnum;
	uint16_t e_shentsize;
	uint16_t e_shnum;
	uint16_t e_shstrndx;
} __attribute__((packed));

struct ELF64_PHDR {
	uint32_t p_type;
	uint32_t p_flags;
	uint64_t p_offset;
	uint64_t p_vaddr;
	uint64_t p_paddr;
	uint64_t p_filesz;
	uint64_t p_memsz;
	uint64_t p_align;
} __attribute__((packed));

_Static_assert(sizeof(struct ELF64_EHDR) == 64,
	"ELF64 file header size mismatch");
_Static_assert(offsetof(struct ELF64_EHDR, e_entry) == 24,
	"ELF64 entry offset mismatch");
_Static_assert(offsetof(struct ELF64_EHDR, e_phoff) == 32,
	"ELF64 program-header offset field mismatch");
_Static_assert(sizeof(struct ELF64_PHDR) == 56,
	"ELF64 program header size mismatch");
_Static_assert(offsetof(struct ELF64_PHDR, p_offset) == 8,
	"ELF64 segment offset field mismatch");
_Static_assert(offsetof(struct ELF64_PHDR, p_vaddr) == 16,
	"ELF64 segment address field mismatch");
_Static_assert(offsetof(struct ELF64_PHDR, p_filesz) == 32,
	"ELF64 file-size field mismatch");
_Static_assert(offsetof(struct ELF64_PHDR, p_memsz) == 40,
	"ELF64 memory-size field mismatch");

static void copy_bytes(void *dst, const void *src, size_t size)
{
	uint8_t *d;
	const uint8_t *s;

	d = (uint8_t *) dst;
	s = (const uint8_t *) src;
	while (size-- > 0) {
		*d++ = *s++;
	}
}

static int valid_header(const struct ELF64_EHDR *ehdr, size_t file_size)
{
	uint16_t machine;

#ifdef __aarch64__
	machine = EM_AARCH64;
#else
	machine = EM_X86_64;
#endif
	return file_size >= sizeof(*ehdr) &&
		ehdr->e_ident[0] == 0x7f && ehdr->e_ident[1] == 'E' &&
		ehdr->e_ident[2] == 'L' && ehdr->e_ident[3] == 'F' &&
		ehdr->e_ident[4] == 2 && ehdr->e_ident[5] == 1 &&
		ehdr->e_ident[6] == ELF_VERSION64 &&
		ehdr->e_type == ET_EXEC && ehdr->e_machine == machine &&
		ehdr->e_version == ELF_VERSION64 && ehdr->e_flags == 0 &&
		ehdr->e_ehsize == sizeof(*ehdr) &&
		ehdr->e_phentsize == sizeof(struct ELF64_PHDR) &&
		ehdr->e_phoff >= sizeof(*ehdr) &&
		ehdr->e_phoff <= file_size &&
		ehdr->e_phnum <=
			(file_size - ehdr->e_phoff) / sizeof(struct ELF64_PHDR);
}

/* Notes are only four-byte aligned and may be unaligned in a hostile file. */
static uint32_t note_word64(const uint8_t *bytes)
{
	return (uint32_t) bytes[0] | (uint32_t) bytes[1] << 8 |
		(uint32_t) bytes[2] << 16 | (uint32_t) bytes[3] << 24;
}

/* Requires valid_header(). Unknown owners are opaque, but all note records
 * must be bounded. A recognized owner cannot silently fall back to legacy.
 * Scan every PT_NOTE, including duplicates that alias the same file bytes.
 */
static int image_abi64(const uint8_t *file, size_t file_size, uint32_t *abi)
{
	const struct ELF64_EHDR *header = (const struct ELF64_EHDR *) file;
	const struct ELF64_PHDR *segments =
		(const struct ELF64_PHDR *) (file + header->e_phoff);
	const uint8_t owner[] = UNIX64_NOTE_NAME;
	int found = 0;

	*abi = UNIX64_ABI_LEGACY;
	for (uint16_t i = 0; i < header->e_phnum; i++) {
		const struct ELF64_PHDR *segment = &segments[i];
		uint64_t offset, remaining;

		if (segment->p_type != PT_NOTE64) { continue; }
		if (segment->p_offset > file_size ||
			segment->p_filesz > file_size - segment->p_offset) {
			return -UNIX64_ENOEXEC;
		}
		offset = segment->p_offset;
		remaining = segment->p_filesz;
		while (remaining != 0) {
			uint32_t namesz, descsz, type;
			uint64_t name_span, desc_span;
			int matches = 1;

			if (remaining < 12) { return -UNIX64_ENOEXEC; }
			namesz = note_word64(file + offset);
			descsz = note_word64(file + offset + 4);
			type = note_word64(file + offset + 8);
			offset += 12;
			remaining -= 12;
			/* Widen before rounding UINT32_MAX to the next four-byte slot. */
			name_span = ((uint64_t) namesz + 3) & ~(uint64_t) 3;
			desc_span = ((uint64_t) descsz + 3) & ~(uint64_t) 3;
			if (name_span > remaining || desc_span > remaining - name_span) {
				return -UNIX64_ENOEXEC;
			}
			/* Reserve the MOWKOW namespace even with a missing/extra NUL. */
			if (namesz < sizeof(owner) - 1) { matches = 0; }
			for (size_t j = 0; matches && j < sizeof(owner) - 1; j++) {
				if (file[offset + j] != owner[j]) { matches = 0; }
			}
			if (matches) {
				if (found || namesz != UNIX64_NOTE_NAMESZ ||
					file[offset + sizeof(owner) - 1] != 0 ||
					type != UNIX64_NOTE_TYPE || descsz != UNIX64_NOTE_DESCSZ ||
					note_word64(file + offset + name_span) != UNIX64_ABI_VERSION) {
					return -UNIX64_ENOEXEC;
				}
				found = 1;
			}
			offset += name_span + desc_span;
			remaining -= name_span + desc_span;
		}
	}
	if (found) { *abi = UNIX64_ABI_VERSION; }
	return 0;
}

/* Requires valid_header(); validate ranges before touching the image window. */
static int image_range64(const uint8_t *file, size_t file_size,
	uintptr_t *low, uintptr_t *high, uint32_t abi)
{
	const struct ELF64_EHDR *ehdr = (const struct ELF64_EHDR *) file;
	const struct ELF64_PHDR *phdr;
	uint16_t i;
	uint16_t j;
	uint64_t end;
	int executable_entry = 0;

	*low = USER_IMAGE_MAX;
	*high = 0;
	phdr = (const struct ELF64_PHDR *) (file + ehdr->e_phoff);
	for (i = 0; i < ehdr->e_phnum; i++) {
		/* No interpreter/relocator; only the UNIX entry path initializes TLS. */
		if (phdr[i].p_type == PT_DYNAMIC64 ||
			phdr[i].p_type == PT_INTERP64 ||
			(phdr[i].p_type == PT_TLS64 && abi == UNIX64_ABI_LEGACY)) {
			return -5;
		}
		if (phdr[i].p_type != PT_LOAD) {
			continue;
		}
		/* Subtract only after checking the start; never form an unchecked end. */
		if ((phdr[i].p_flags & ~PF_MASK64) != 0 ||
			(phdr[i].p_flags & PF_R64) == 0 ||
			(phdr[i].p_flags & (PF_W64 | PF_X64)) == (PF_W64 | PF_X64) ||
			phdr[i].p_filesz > phdr[i].p_memsz ||
			phdr[i].p_offset > file_size ||
			phdr[i].p_filesz > file_size - phdr[i].p_offset) {
			return -5;
		}
		/* Explicit PHDRS may emit an empty LOAD at VA 0. It maps no bytes,
		 * contributes no permissions and cannot authorize the entry point. */
		if (phdr[i].p_memsz == 0) { continue; }
		if (phdr[i].p_vaddr < USER_IMAGE_MIN ||
			phdr[i].p_vaddr >= USER_IMAGE_MAX ||
			phdr[i].p_memsz > USER_IMAGE_MAX - phdr[i].p_vaddr ||
			phdr[i].p_align < MEMMAN64_PAGE_SIZE ||
			(phdr[i].p_align & (phdr[i].p_align - 1)) != 0 ||
			(phdr[i].p_vaddr & (phdr[i].p_align - 1)) !=
				(phdr[i].p_offset & (phdr[i].p_align - 1))) {
			return -5;
		}
		end = phdr[i].p_vaddr + phdr[i].p_memsz;
		if ((phdr[i].p_flags & PF_X64) != 0 &&
			ehdr->e_entry >= phdr[i].p_vaddr && ehdr->e_entry < end) {
			executable_entry = 1;
		}
		/* Byte-disjoint segments may share a page only if their union is W^X. */
		for (j = 0; j < i; j++) {
			uint64_t page_mask = USER_PAGE_SIZE64 - 1;

			if (phdr[j].p_type == PT_LOAD && phdr[j].p_memsz != 0 &&
				(phdr[i].p_vaddr & ~page_mask) <
					((phdr[j].p_vaddr + phdr[j].p_memsz + page_mask) & ~page_mask) &&
				(phdr[j].p_vaddr & ~page_mask) < ((end + page_mask) & ~page_mask) &&
				((phdr[i].p_flags | phdr[j].p_flags) & (PF_W64 | PF_X64)) ==
					(PF_W64 | PF_X64)) {
				return -5;
			}
			if (phdr[j].p_type == PT_LOAD && phdr[j].p_memsz != 0 &&
				phdr[i].p_vaddr < phdr[j].p_vaddr + phdr[j].p_memsz &&
				phdr[j].p_vaddr < end) {
				return -5;
			}
		}
		if (phdr[i].p_vaddr < *low) {
			*low = (uintptr_t) phdr[i].p_vaddr;
		}
		if (end > *high) {
			*high = (uintptr_t) end;
		}
	}
	/* Empty PT_LOAD entries cannot establish an image or a usable entry. */
	return *low < *high && executable_entry ? 0 : -6;
}

/* All headers and page permission unions were validated before allocation. */
static unsigned int image_page_permissions64(const struct ELF64_EHDR *header,
	const struct ELF64_PHDR *segments, uintptr_t address)
{
	unsigned int permissions = 0;

	for (uint16_t i = 0; i < header->e_phnum; i++) {
		const struct ELF64_PHDR *segment = &segments[i];

		if (segment->p_type != PT_LOAD || segment->p_memsz == 0 ||
			segment->p_vaddr >= address + USER_PAGE_SIZE64 ||
			segment->p_vaddr + segment->p_memsz <= address) { continue; }
		permissions |= USER_READ64;
		if (segment->p_flags & PF_W64) { permissions |= USER_WRITE64; }
		if (segment->p_flags & PF_X64) { permissions |= USER_EXEC64; }
	}
	return permissions;
}

/* PHDR and the initialized TLS template must describe readable LOAD bytes.
 * TLS BSS need not occupy LOAD memory: libc allocates and zeroes each TLS block.
 */
static int unix_metadata64(const uint8_t *bytes, size_t file_size, struct PROCESS_IMAGE64 *image)
{
	const struct ELF64_EHDR *header = (const void *) bytes;
	const struct ELF64_PHDR *segments = (const void *) (bytes + header->e_phoff);
	const struct ELF64_PHDR *tls = NULL, *phdr = NULL;
	size_t phbytes = header->e_phnum * sizeof(*segments);
	uintptr_t phva = 0;

	for (uint16_t i = 0; i < header->e_phnum; i++) {
		const struct ELF64_PHDR *load = &segments[i];

		if (load->p_type == PT_TLS64) {
			if (tls != NULL) { return -8; }
			tls = load;
		}
		if (load->p_type == 6) {
			if (phdr != NULL) { return -8; }
			phdr = load;
		}
		if (load->p_type != PT_LOAD || load->p_memsz == 0 ||
			load->p_offset > header->e_phoff) { continue; }
		uint64_t offset = header->e_phoff - load->p_offset;

		if (offset > load->p_filesz || phbytes > load->p_filesz - offset) { continue; }
		if (phva != 0 && phva != load->p_vaddr + offset) { return -8; }
		phva = load->p_vaddr + offset;
	}
	if (phva == 0 || (phdr != NULL && (phdr->p_vaddr != phva ||
		phdr->p_offset != header->e_phoff || phdr->p_filesz != phbytes ||
		phdr->p_memsz != phbytes || phdr->p_flags != PF_R64))) { return -8; }
	image->phdr = phva;
	image->phnum = header->e_phnum;
	if (tls == NULL) { return 0; }
	if (tls->p_filesz > tls->p_memsz || tls->p_memsz > 0x100000 ||
		tls->p_offset > file_size || tls->p_filesz > file_size - tls->p_offset ||
		tls->p_align == 0 || tls->p_align > USER_PAGE_SIZE64 ||
		(tls->p_align & (tls->p_align - 1)) != 0 || tls->p_flags != PF_R64 ||
		(tls->p_offset & (tls->p_align - 1)) != (tls->p_vaddr & (tls->p_align - 1))) {
		return -8;
	}
	if (tls->p_memsz == 0) { return 0; }
	for (uint16_t i = 0; i < header->e_phnum; i++) {
		const struct ELF64_PHDR *load = &segments[i];

		if (load->p_type != PT_LOAD || load->p_memsz == 0 ||
			tls->p_vaddr < load->p_vaddr || tls->p_offset < load->p_offset) { continue; }
		uint64_t offset = tls->p_vaddr - load->p_vaddr;

		/* With only .tbss the linker may align the TLS start past the
		 * last file byte. Only initialized bytes require file backing.
		 */
		if (offset != tls->p_offset - load->p_offset || offset > load->p_memsz) {
			continue;
		}
		if (tls->p_filesz && (offset > load->p_filesz ||
			tls->p_filesz > load->p_filesz - offset)) { continue; }
		image->tls_address = tls->p_vaddr;
		image->tls_filesz = tls->p_filesz;
		image->tls_memsz = tls->p_memsz;
		image->tls_align = tls->p_align;
		return 0;
	}
	return -8;
}

/* Exactly one of `fat` and `file` is the source, open at offset 0. */
static int prepare_image64(struct FDHANDLE64 *fat, struct UNIX_FILE64 *file, size_t size,
	struct PROCESS_IMAGE64 *image, uint32_t expected_abi)
{
	const struct ELF64_EHDR *header;
	const struct ELF64_PHDR *segments;
	const uint8_t *bytes;
	uintptr_t low, high, base, end, snapshot_size;
	int64_t count;
	uint32_t abi;
	int status;

	if (size < sizeof(*header)) { return expected_abi == UNIX64_ABI_VERSION ? -8 : -4; }
	if (align_up_checked64(size, USER_PAGE_SIZE64, &snapshot_size) != 0) {
		return expected_abi == UNIX64_ABI_VERSION ? -8 : -4;
	}
	status = user_backing_alloc64(&image->elf_snapshot, snapshot_size);
	if (status != 0) { return status; }
	bytes = (const uint8_t *) image->elf_snapshot.kernel_address;
	count = file != NULL ? file->ops->read(file, (void *) bytes, size) :
		fd64_read_checked(fat, (void *) bytes, size);
	if (count != (int64_t) size) {
		return expected_abi == UNIX64_ABI_VERSION ? -5 : -3;
	}
	header = (const struct ELF64_EHDR *) bytes;
	if (!valid_header(header, size)) { return expected_abi == UNIX64_ABI_VERSION ? -8 : -4; }
	status = image_abi64(bytes, size, &abi);
	if (status != 0) { return status; }
	/* Legacy console launch must never interpret a UNIX image as register argv. */
	if (abi != expected_abi) { return -UNIX64_ENOEXEC; }
	status = image_range64(bytes, size, &low, &high, abi);
	if (status != 0) { return abi == UNIX64_ABI_VERSION ? -8 : status; }
	if (abi == UNIX64_ABI_VERSION) {
		status = unix_metadata64(bytes, size, image);
		if (status != 0) { return status; }
	}
	if (align_down_checked64(low, USER_PAGE_SIZE64, &base) != 0 ||
		align_up_checked64(high, USER_PAGE_SIZE64, &end) != 0) { return -5; }
	status = user_backing_alloc64(&image->image_storage, end - base);
	if (status != 0) { return status; }
	segments = (const struct ELF64_PHDR *) (bytes + header->e_phoff);
	for (uint16_t i = 0; i < header->e_phnum; i++) {
		if (segments[i].p_type != PT_LOAD || segments[i].p_memsz == 0) { continue; }
		copy_bytes((void *) (image->image_storage.kernel_address +
			segments[i].p_vaddr - base), bytes + segments[i].p_offset,
			(size_t) segments[i].p_filesz);
	}
	status = user_backing_sync_code64(&image->image_storage, 0, end - base);
	if (status != 0) { return status; }
	for (uintptr_t address = base; address < end; address += USER_PAGE_SIZE64) {
		unsigned int permissions = image_page_permissions64(header, segments, address);

		if (permissions == 0) { continue; }
		status = address_space_map_backing64(image->space, address,
			&image->image_storage, address - base, USER_PAGE_SIZE64,
			permissions);
		if (status != 0) { return status; }
	}
	/* Publish the image only after the snapshot is released successfully. */
	uintptr_t entry = (uintptr_t) header->e_entry;

	status = user_backing_free64(&image->elf_snapshot);
	if (status != 0) { return status; }
	image->abi = abi;
	image->entry = entry;
	image->image.base = base;
	image->image.size = end - base;
	return 0;
}

static int empty_image64(const struct PROCESS_IMAGE64 *image)
{
	return image != NULL && image->space != NULL && image->image_storage.size == 0 &&
		image->elf_snapshot.size == 0 && image->image.size == 0;
}

int elf64_prepare_image(const char *path, struct PROCESS64 *process)
{
	struct FDHANDLE64 file;
	int status;

	if (path == NULL || process == NULL || !empty_image64(process->memory)) { return -22; }
	status = fd64_open_checked(&file, path, 0);
	if (status != 0) { return status; }
	return prepare_image64(&file, NULL, file.info.size, process->memory, UNIX64_ABI_LEGACY);
}

int elf64_prepare_unix64(struct UNIX_FILE64 *file, struct PROCESS_IMAGE64 *image)
{
	struct FILE_INFO64 info;
	int status;

	if (file == NULL || !empty_image64(image)) { return -22; }
	status = file->ops->stat(file, &info);
	if (status != 0) { return status; }
	return prepare_image64(NULL, file, info.size64, image, UNIX64_ABI_VERSION);
}
