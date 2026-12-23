#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <fd64.h>
#include <process_file64.h>
#include <pty64.h>
#include <vfs64.h>

#define CHECK64(condition) do { \
	if (!(condition)) { \
		fprintf(stderr, "devfs check failed at line %d\n", __LINE__); \
		return 1; \
	} \
} while (0)

static int irq_depth64, console_opens64, console_status64;

uint64_t platform_irq_save64(void) { return (uint64_t) irq_depth64++; }
void platform_irq_restore64(uint64_t state) { assert((uint64_t) --irq_depth64 == state); }

/* The console stream itself is covered by the process file fixture. */
int process_file_console64(struct UNIX_FILE64 *file)
{
	assert(file->ops == NULL && file->node == NULL);
	console_opens64++;
	return console_status64;
}

/* Terminal 3 is the only pseudoterminal; see the terminal fixture for more. */
static struct TTY64 pseudo64;
static int masters64, slaves64;

struct TTY64 *tty64_pseudo(uint32_t number)
{
	if (number != 3) { return NULL; }
	pseudo64.references++;
	return &pseudo64;
}
void tty64_put(struct TTY64 *tty) { tty->references--; }
int pty64_open_master(struct UNIX_FILE64 *file)
{
	assert(file->ops == NULL && file->node == NULL);
	masters64++;
	return console_status64;
}
int pty64_open(struct UNIX_FILE64 *file, uint32_t number)
{
	assert(file->ops == NULL && file->node == NULL && number == 3);
	slaves64++;
	return console_status64;
}

/* "/" is a fake tree with one directory, dev. */
static struct VFS_MOUNT64 fake_mount64;
static int fake_lookup64(struct VFS_NODE64 *dir, const char *name,
	struct VFS_NODE64 **out);
static const struct VFS_NODE_OPS64 fake_ops64 = {.lookup = fake_lookup64};
static struct VFS_NODE64 fake_root64 = {1, VFS_NODE_DIR64, 1, &fake_mount64, &fake_ops64};
static struct VFS_NODE64 fake_dev64 = {1, VFS_NODE_DIR64, 2, &fake_mount64, &fake_ops64};

static int fake_lookup64(struct VFS_NODE64 *dir, const char *name,
	struct VFS_NODE64 **out)
{
	if (dir != &fake_root64 || strcmp(name, "dev") != 0) { return -2; }
	vfs_node_get64(&fake_dev64);
	*out = &fake_dev64;
	return 0;
}

static int open64(struct UNIX_FILE64 *file, const char *path, unsigned int flags)
{
	memset(file, 0, sizeof(*file));
	return vfs_open_path64(NULL, file, path, flags);
}

int main(void)
{
	const unsigned int create = FILE_WRITING64 | FILE_CREATE64;
	struct UNIX_FILE64 file;
	struct FILE_INFO64 info, other;
	char buffer[4] = "abc";

	CHECK64(vfs_devfs_mount64() == -5);
	CHECK64(vfs_mount64(&fake_mount64, &fake_root64, NULL) == 0);
	CHECK64(vfs_devfs_mount64() == 0 && vfs_devfs_mount64() == -16);
	CHECK64(vfs_stat_path64(NULL, "/dev", &info) == 0 && info.flags64 == FILE_DIRECTORY64);
	CHECK64(info.identity64 == 1ULL << 61);
	/* `> /dev/null`: CREATE and TRUNCATE are harmless. */
	CHECK64(open64(&file, "/dev/null", create | FILE_TRUNCATE64) == 0);
	CHECK64(file.node != NULL && file.node->references == 2 && console_opens64 == 0);
	CHECK64(file.ops->write(&file, "x", 1) == 1 && file.ops->read(&file, buffer, 3) == 0);
	CHECK64(file.ops->write_at(&file, "xy", 2, 1LL << 40) == 2);
	CHECK64(file.ops->read_at(&file, buffer, 3, 5) == 0 && strcmp(buffer, "abc") == 0);
	CHECK64(file.ops->seek(&file, 100, 0) == 0 && file.ops->seek(&file, 0, 2) == 0);
	CHECK64(file.ops->truncate == NULL && file.ops->sync == NULL);
	CHECK64(file.ops->stat(&file, &info) == 0 && info.flags64 == FILE_DEVICE64);
	CHECK64(vfs_stat_path64(NULL, "/dev/null", &other) == 0);
	CHECK64(info.identity64 == other.identity64 && info.size64 == 0);
	vfs_node_put64(file.node);
	/* tty is the terminal stdio reports; console has its own name. */
	CHECK64(vfs_stat_path64(NULL, "/dev/tty", &info) == 0);
	CHECK64(info.identity64 == VFS_TTY_IDENTITY64 && info.flags64 == FILE_DEVICE64);
	CHECK64(info.identity64 != other.identity64);
	CHECK64(vfs_stat_path64(NULL, "/dev/console", &other) == 0);
	CHECK64(info.identity64 != other.identity64 && other.flags64 == FILE_DEVICE64);
	CHECK64(open64(&file, "/dev/tty", FILE_WRITING64) == 0 && console_opens64 == 1);
	CHECK64(file.node->identity == VFS_TTY_IDENTITY64 && file.node->references == 2);
	vfs_node_put64(file.node);
	CHECK64(open64(&file, "/dev/console", 0) == 0 && console_opens64 == 2);
	vfs_node_put64(file.node);
	/* Failures keep the OFD and drop the node. */
	console_status64 = -6;
	CHECK64(open64(&file, "/dev/tty", 0) == -6 && file.node == NULL);
	console_status64 = 0;
	CHECK64(open64(&file, "/dev/tty", 0) == 0 && file.node->references == 2);
	vfs_node_put64(file.node);
	CHECK64(open64(&file, "/dev/null", create | FD64_OPEN_EXCL) == -17);
	CHECK64(open64(&file, "/dev/null", FILE_CREATE64) == -22 && file.node == NULL);
	CHECK64(open64(&file, "/dev/new", create) == -13 && open64(&file, "/dev/new", 0) == -2);
	CHECK64(open64(&file, "/dev", 0) == -95 && open64(&file, "/dev/", 0) == -21);
	CHECK64(open64(&file, "/dev/null/", 0) == -20 && open64(&file, "/dev/null/x", 0) == -20);
	CHECK64(vfs_change_path64(NULL, VFS_UNLINK64, "/dev/null", NULL) == -95);
	CHECK64(open64(&file, "/dev/null", 0) == 0 && file.node->references == 2);
	vfs_node_put64(file.node);
	/* Pseudoterminals. */
	static const char *const absent[] = {"0", "03", "2", "16", "3x", "4294967299", "x"};

	CHECK64(open64(&file, "/dev/ptmx", FILE_WRITING64) == 0 && masters64 == 1);
	vfs_node_put64(file.node);
	CHECK64(vfs_stat_path64(NULL, "/dev/pts", &info) == 0 && info.flags64 == FILE_DIRECTORY64);
	CHECK64(open64(&file, "/dev/pts/", 0) == -21 && open64(&file, "/dev/pts", 0) == -21);
	CHECK64(open64(&file, "/dev/pts/3", FILE_WRITING64) == 0 && slaves64 == 1);
	CHECK64(file.node->identity == VFS_TTY_IDENTITY64 + 19 && file.node->references == 2);
	vfs_node_put64(file.node);
	CHECK64(vfs_stat_path64(NULL, "/dev/pts/../pts/3", &other) == 0);
	CHECK64(other.identity64 == VFS_TTY_IDENTITY64 + 19 && other.flags64 == FILE_DEVICE64);
	for (size_t i = 0; i < sizeof(absent) / sizeof(absent[0]); i++) {
		char path[40];

		snprintf(path, sizeof(path), "/dev/pts/%s", absent[i]);
		CHECK64(open64(&file, path, 0) == -2 && file.node == NULL);
	}
	console_status64 = -11;
	CHECK64(open64(&file, "/dev/ptmx", 0) == -11 && file.node == NULL);
	CHECK64(slaves64 == 1 && pseudo64.references == 0);
	CHECK64(irq_depth64 == 0);
	puts("devfs: null, tty, console, pseudoterminals, identities, open flags and references: PASS");
	return 0;
}
