/* insncount.c — QEMU TCG plugin: count executed instructions per translation block (TB) start address
 *
 *   qemu-system-aarch64 -accel tcg ... -plugin tools/insncount.so,out=<file>
 *
 * Counts executions per TB (fast, since it is an inline add), and on exit
 * writes "start address (hex) instruction count execution count" one per line. The address of the first executed TB is also
 * written as "# first <address>" (to check the offset between the load address and the ELF link address. On QEMU virt
 * Unikraft runs at its link address (0x40100000-) and there was no offset, so insn-profile.py does not use this line). If a TB at the same address is retranslated there are multiple lines, so they are summed when aggregating.
 * Assignment to functions is done by insn-profile.py using nm. Same idea as contrib/plugins/hotblocks.c.
 * Assumes a single vCPU.
 */
#include <glib.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <qemu-plugin.h>

QEMU_PLUGIN_EXPORT int qemu_plugin_version = QEMU_PLUGIN_VERSION;

struct tbrec {
	uint64_t vaddr;
	size_t n;
	struct qemu_plugin_scoreboard *sb;
};

static GPtrArray *recs;
static GMutex lock;
static uint64_t first_vaddr;
static int have_first;
static char out_path[512] = "insncount.txt";

static void tb_trans(qemu_plugin_id_t id, struct qemu_plugin_tb *tb)
{
	struct tbrec *r = g_new0(struct tbrec, 1);

	r->vaddr = qemu_plugin_tb_vaddr(tb);
	r->n = qemu_plugin_tb_n_insns(tb);
	r->sb = qemu_plugin_scoreboard_new(sizeof(uint64_t));
	qemu_plugin_register_vcpu_tb_exec_inline_per_vcpu(
		tb, QEMU_PLUGIN_INLINE_ADD_U64,
		qemu_plugin_scoreboard_u64(r->sb), 1);
	g_mutex_lock(&lock);
	if (!have_first) {
		first_vaddr = r->vaddr;
		have_first = 1;
	}
	g_ptr_array_add(recs, r);
	g_mutex_unlock(&lock);
}

static void at_exit(qemu_plugin_id_t id, void *p)
{
	FILE *f = fopen(out_path, "w");
	uint64_t total = 0;
	guint i;

	if (!f)
		return;
	fprintf(f, "# first %" PRIx64 "\n", first_vaddr);
	for (i = 0; i < recs->len; i++) {
		struct tbrec *r = g_ptr_array_index(recs, i);
		uint64_t c = qemu_plugin_u64_sum(qemu_plugin_scoreboard_u64(r->sb));

		if (c) {
			fprintf(f, "%" PRIx64 " %zu %" PRIu64 "\n", r->vaddr, r->n, c);
			total += c * r->n;
		}
	}
	fprintf(f, "# total_insns %" PRIu64 "\n", total);
	fclose(f);
}

QEMU_PLUGIN_EXPORT int qemu_plugin_install(qemu_plugin_id_t id,
					   const qemu_info_t *info,
					   int argc, char **argv)
{
	int i;

	for (i = 0; i < argc; i++)
		if (!strncmp(argv[i], "out=", 4))
			g_strlcpy(out_path, argv[i] + 4, sizeof(out_path));
	recs = g_ptr_array_new();
	qemu_plugin_register_vcpu_tb_trans_cb(id, tb_trans);
	qemu_plugin_register_atexit_cb(id, at_exit, NULL);
	return 0;
}
