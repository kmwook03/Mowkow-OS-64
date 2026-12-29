ENTRY(_start)

KERNEL_PHYS_BASE = KERNEL_RAM_BASE + 0x80000;
KERNEL_VA_BASE = 0xffffff8000000000;

PHDRS
{
	text PT_LOAD FLAGS(5);
	data PT_LOAD FLAGS(6);
}

SECTIONS
{
	/*
	 * The loader places the flat image at KERNEL_PHYS_BASE, but the kernel
	 * executes through TTBR1 after the short bootstrap.  Giving sections their
	 * final high-half VMA makes pointers emitted by static initializers usable
	 * there.  Their LMA remains physical so objcopy still produces the exact
	 * flat image.  PC-relative bootstrap references continue to resolve to
	 * the corresponding physical address while executing before the MMU jump.
	 */
	. = KERNEL_VA_BASE + KERNEL_PHYS_BASE;
	__image_start = .;

	.text ALIGN(16) : AT(ADDR(.text) - KERNEL_VA_BASE) {
		KEEP(*(.text.boot))
		*(.text)
		*(.text.*)
	} :text

	.vectors ALIGN(2048) : AT(ADDR(.vectors) - KERNEL_VA_BASE) {
		*(.vectors.boot)
		/* arch64_cpu_init references the table once the board uses VBAR. */
		*(.vectors)
	} :text

	.rodata ALIGN(16) : AT(ADDR(.rodata) - KERNEL_VA_BASE) {
		*(.rodata)
		*(.rodata.*)
	} :text

	.data ALIGN(16) : AT(ADDR(.data) - KERNEL_VA_BASE) {
		*(.data)
		*(.data.*)
	} :data

	.bss ALIGN(16) (NOLOAD) : AT(ADDR(.bss) - KERNEL_VA_BASE) {
		__bss_start = .;
		*(COMMON)
		*(.bss)
		*(.bss.*)
		. = ALIGN(8);
		__bss_end = .;
	} :data

	.stack ALIGN(16) (NOLOAD) : AT(ADDR(.stack) - KERNEL_VA_BASE) {
		__stack_bottom = .;
		stack_bottom = .;
		. += 64K;
		__stack_top = .;
	} :data

	__image_end = .;
	__image_phys_end = __image_end - KERNEL_VA_BASE;
	__image_offset = KERNEL_PHYS_BASE - KERNEL_RAM_BASE;
	__image_size = __image_end - __image_start;

	/DISCARD/ : {
		*(.comment)
		*(.note*)
		*(.eh_frame*)
	}
}

ASSERT(KERNEL_RAM_BASE == 0 || KERNEL_RAM_BASE == 0x40000000,
	"Unsupported AArch64 RAM base")
ASSERT(__stack_top == __image_end && __image_phys_end <= KERNEL_RAM_BASE + 0x800000,
	"AArch64 image overlaps the early allocator area")
ASSERT(__image_start - KERNEL_VA_BASE == KERNEL_PHYS_BASE,
	"AArch64 image must start at the board load address")
ASSERT(_start == __image_start && __image_offset == 0x80000,
	"AArch64 entry must be the first instruction at RAM + 512 KiB")
ASSERT(SIZEOF(.vectors) >= 2048 && (SIZEOF(.vectors) & 2047) == 0,
	"AArch64 requires complete EL1 vector tables")
ASSERT((ADDR(.vectors) & 2047) == 0,
	"AArch64 exception vectors must be 2 KiB aligned")
ASSERT((__stack_bottom & 15) == 0 && (__stack_top & 15) == 0,
	"AArch64 kernel stack must be 16-byte aligned")
ASSERT(__stack_top - __stack_bottom == 64K,
	"AArch64 kernel stack size changed unexpectedly")
