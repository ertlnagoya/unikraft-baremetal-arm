/* memorder.c — QEMU TCG plugin: the order in which speedtest1's accesses leave the L2 cache (ARM_NATIVE_BENCHMARK §4.10)
 *
 *   qemu-system-aarch64 -accel tcg ... -plugin ./memorder.so,out=<file>,start=<hex addr of main>,mark=<hex addr of speedtest1_begin_test>[,gaps=<file>][,ifetch=1]
 *
 * Simulates a Cortex-A76 L1D (64 KiB, 4 ways) and L2 (512 KiB, 8 ways), write-back with LRU, and writes one 32-bit word
 * per access that reaches the L3: bit 31 set for a dirty line written back, otherwise a line read; the rest is the
 * virtual address / 64. The word 0xffffffff marks the start of a test. No prefetchers, no write streaming. dc zva
 * is counted as a store to its 64 bytes without a read, as QEMU's helper for it gives plugins no memory callback.
 * gaps= writes one byte per word: the instructions before it since the last word, in eights (at most 255, counted per
 * translation block). ifetch=1 also passes instruction fetches through an L1I (64 KiB, 4 ways) to the L2.
 */
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <glib.h>
#include <qemu-plugin.h>

QEMU_PLUGIN_EXPORT int qemu_plugin_version = QEMU_PLUGIN_VERSION;

#define L1_SETS	256
#define L1_WAYS	4
#define L2_SETS	1024
#define L2_WAYS	8
#define MARK	0xffffffffu
#define BUF	(1 << 20)

struct way { uint64_t tag; uint64_t lru; uint8_t valid, dirty; };
static struct way l1[L1_SETS][L1_WAYS], l2[L2_SETS][L2_WAYS];
static uint64_t tick, n_mem, n_rd, n_wb, n_zva, n_clean, n_insn, gap;
static struct way l1i[L1_SETS][L1_WAYS];
static FILE *gaps;
static int ifetch;
static uint64_t start_pc, mark_pc;
static int on;
static FILE *out;
static uint32_t buf[BUF];
static unsigned nbuf;
static struct qemu_plugin_register *reg_x[31];

static void emit(uint32_t w)
{
	if (gaps) {
		uint8_t g = gap / 8 > 255 ? 255 : gap / 8;

		fputc(g, gaps);
		gap = 0;
	}
	buf[nbuf++] = w;
	if (nbuf == BUF) {
		fwrite(buf, 4, BUF, out);
		nbuf = 0;
	}
}

static void l2_access(uint64_t line, int write, int noread)
{
	struct way *s = l2[line % L2_SETS], *v = &s[0];
	int i;

	for (i = 0; i < L2_WAYS; i++)
		if (s[i].valid && s[i].tag == line) {
			s[i].lru = ++tick;
			s[i].dirty |= write;
			return;
		}
	for (i = 0; i < L2_WAYS; i++) {
		if (!s[i].valid) {
			v = &s[i];
			break;
		}
		if (s[i].lru < v->lru)
			v = &s[i];
	}
	if (v->valid && v->dirty) {
		emit((uint32_t)v->tag | 0x80000000u);
		n_wb++;
	} else if (v->valid) {
		n_clean++;
	}
	if (!write && !noread) {
		emit((uint32_t)line & 0x7fffffffu);
		n_rd++;
	}
	v->valid = 1;
	v->tag = line;
	v->dirty = write;
	v->lru = ++tick;
}

static void l1_access(uint64_t line, int write, int noread)
{
	struct way *s = l1[line % L1_SETS], *v = &s[0];
	int i;

	for (i = 0; i < L1_WAYS; i++)
		if (s[i].valid && s[i].tag == line) {
			s[i].lru = ++tick;
			s[i].dirty |= write;
			return;
		}
	for (i = 0; i < L1_WAYS; i++) {
		if (!s[i].valid) {
			v = &s[i];
			break;
		}
		if (s[i].lru < v->lru)
			v = &s[i];
	}
	if (v->valid && v->dirty)
		l2_access(v->tag, 1, 0);
	/* the fill: a line that will be written still comes from below when not all of it is written */
	l2_access(line, 0, noread);
	v->valid = 1;
	v->tag = line;
	v->dirty = write;
	v->lru = ++tick;
}

static void mem_cb(unsigned int vcpu, qemu_plugin_meminfo_t info, uint64_t va, void *ud)
{
	unsigned sz = 1u << qemu_plugin_mem_size_shift(info);
	int w = qemu_plugin_mem_is_store(info);
	uint64_t a = va >> 6, b = (va + sz - 1) >> 6;

	if (!on)
		return;
	n_mem++;
	l1_access(a, w, 0);
	if (b != a)
		l1_access(b, w, 0);
}

static void start_cb(unsigned int vcpu, void *ud)
{
	on = 1;
}

static void mark_cb(unsigned int vcpu, void *ud)
{
	if (on)
		emit(MARK);
}

static void zva_cb(unsigned int vcpu, void *ud)
{
	GByteArray *b;
	uint64_t v = 0;

	if (!on)
		return;
	b = g_byte_array_new();
	qemu_plugin_read_register(reg_x[(uintptr_t)ud], b);
	memcpy(&v, b->data, 8);
	g_byte_array_free(b, TRUE);
	n_zva++;
	l1_access(v >> 6, 1, 1);
}

struct tbinfo { uint64_t pc; unsigned n, bytes; };

static void l1i_access(uint64_t line)
{
	struct way *s = l1i[line % L1_SETS], *v = &s[0];
	int i;

	for (i = 0; i < L1_WAYS; i++)
		if (s[i].valid && s[i].tag == line) {
			s[i].lru = ++tick;
			return;
		}
	for (i = 0; i < L1_WAYS; i++) {
		if (!s[i].valid) {
			v = &s[i];
			break;
		}
		if (s[i].lru < v->lru)
			v = &s[i];
	}
	l2_access(line, 0, 0);
	v->valid = 1;
	v->tag = line;
	v->lru = ++tick;
}

static void tbexec_cb(unsigned int vcpu, void *ud)
{
	struct tbinfo *t = ud;
	uint64_t l;

	if (!on)
		return;
	n_insn += t->n;
	gap += t->n;
	if (ifetch)
		for (l = t->pc >> 6; l <= (t->pc + t->bytes - 1) >> 6; l++)
			l1i_access(l);
}

static void tb_cb(qemu_plugin_id_t id, struct qemu_plugin_tb *tb)
{
	size_t i, n = qemu_plugin_tb_n_insns(tb);
	struct tbinfo *t = malloc(sizeof(*t));

	t->pc = qemu_plugin_tb_vaddr(tb);
	t->n = n;
	t->bytes = n * 4;
	qemu_plugin_register_vcpu_tb_exec_cb(tb, tbexec_cb, QEMU_PLUGIN_CB_NO_REGS, t);
	for (i = 0; i < n; i++) {
		struct qemu_plugin_insn *in = qemu_plugin_tb_get_insn(tb, i);
		uint64_t pc = qemu_plugin_insn_vaddr(in);
		uint32_t op = 0;

		qemu_plugin_insn_data(in, &op, 4);
		if (pc == start_pc)
			qemu_plugin_register_vcpu_insn_exec_cb(in, start_cb, QEMU_PLUGIN_CB_NO_REGS, NULL);
		if (pc == mark_pc)
			qemu_plugin_register_vcpu_insn_exec_cb(in, mark_cb, QEMU_PLUGIN_CB_NO_REGS, NULL);
		if ((op & ~31u) == 0xd50b7420u && (op & 31) != 31)
			qemu_plugin_register_vcpu_insn_exec_cb(in, zva_cb, QEMU_PLUGIN_CB_R_REGS,
							       (void *)(uintptr_t)(op & 31));
		qemu_plugin_register_vcpu_mem_cb(in, mem_cb, QEMU_PLUGIN_CB_NO_REGS, QEMU_PLUGIN_MEM_RW, NULL);
	}
}

static void init_cb(qemu_plugin_id_t id, unsigned int vcpu)
{
	g_autoptr(GArray) regs = qemu_plugin_get_registers();
	guint i;

	for (i = 0; i < regs->len; i++) {
		qemu_plugin_reg_descriptor *d = &g_array_index(regs, qemu_plugin_reg_descriptor, i);
		int k;

		if (d->name[0] == 'x' && sscanf(d->name + 1, "%d", &k) == 1 && k >= 0 && k < 31)
			reg_x[k] = d->handle;
	}
}

static void exit_cb(qemu_plugin_id_t id, void *ud)
{
	char s[240];

	fwrite(buf, 4, nbuf, out);
	fclose(out);
	if (gaps)
		fclose(gaps);
	snprintf(s, sizeof(s), "memorder: insn %" PRIu64 " mem %" PRIu64 " zva %" PRIu64 " l3-reads %" PRIu64
		 " l3-writebacks %" PRIu64 " l2-clean-evictions %" PRIu64 "\n", n_insn, n_mem, n_zva, n_rd, n_wb, n_clean);
	qemu_plugin_outs(s);
}

QEMU_PLUGIN_EXPORT int qemu_plugin_install(qemu_plugin_id_t id, const qemu_info_t *info, int argc, char **argv)
{
	int i;

	for (i = 0; i < argc; i++) {
		char *e = strchr(argv[i], '=');

		if (!e)
			return -1;
		*e++ = 0;
		if (!strcmp(argv[i], "out"))
			out = fopen(e, "wb");
		else if (!strcmp(argv[i], "gaps"))
			gaps = fopen(e, "wb");
		else if (!strcmp(argv[i], "ifetch"))
			ifetch = atoi(e);
		else if (!strcmp(argv[i], "start"))
			start_pc = strtoull(e, NULL, 16);
		else if (!strcmp(argv[i], "mark"))
			mark_pc = strtoull(e, NULL, 16);
	}
	if (!out || !start_pc)
		return -1;
	qemu_plugin_register_vcpu_init_cb(id, init_cb);
	qemu_plugin_register_vcpu_tb_trans_cb(id, tb_cb);
	qemu_plugin_register_atexit_cb(id, exit_cb, NULL);
	return 0;
}
