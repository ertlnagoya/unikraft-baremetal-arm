/* fatro.c — read-only FAT32 for vfscore, on a ukblkdev block device (filesystem type "fatro")
 *
 *   mount("blkdev0", "/boot", "fatro", MS_RDONLY, "1")   partition 1 of the MBR on block device 0 ("0": no MBR)
 *
 * Reads the boot partition of the Pi 5's SD card through rpisd.c (README §2), or a disk image through virtio-blk on QEMU.
 * Supports what a FAT32 file system needs for reading: the BPB, the cluster chain in the first FAT, directories with
 * 8.3 names (with the lower-case flags) and long names (VFAT, ASCII only: other characters read as '?'). Names are
 * compared without regard to case, as FAT does. Every operation that would change the file system returns EROFS.
 * Block I/O polls for completion (submit_one, then finish_reqs until done), so it works with drivers that complete
 * at once (rpisd.c) and with ones that complete later (virtio-blk).
 */
#define _GNU_SOURCE	/* struct dirent64 (musl), as ramfs */
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <sys/mount.h>
#include <uk/alloc.h>
#include <uk/blkdev.h>
#include <uk/mutex.h>
#include <uk/print.h>
#include <vfscore/dentry.h>
#include <vfscore/file.h>
#include <vfscore/mount.h>
#include <vfscore/uio.h>
#include <vfscore/vnode.h>

#define FAT_EOC		0x0ffffff8u
#define ATTR_DIR	0x10
#define ATTR_VOLUME	0x08
#define ATTR_LFN	0x0f
#define SECTOR		512
#define RUN_BYTES	(128U << 10)

struct fatro_mount {
	struct uk_blkdev *bd;
	__u64 part_lba;
	__u64 fat_lba;
	__u64 data_lba;
	__u32 root_clus;
	__u32 spc;		/* sectors per cluster */
	__u32 clus_bytes;
	__u32 nclus;
	__u8 *clus_buf;		/* one cluster, cached by number */
	__u8 *run_buf;		/* RUN_BYTES: consecutive clusters read with one request */
	__u32 clus_cached;
	__u8 *fat_buf;		/* one sector of the FAT */
	__u64 fat_cached;
	struct uk_mutex lock;
};

struct fatro_node {
	__u32 clus;		/* first cluster (0: empty file) */
	__u32 size;
	int dir;
};

static inline __u16 le16(const __u8 *p) { return p[0] | p[1] << 8; }
static inline __u32 le32(const __u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (__u32)p[3] << 24; }

/* read n sectors at lba into buf, waiting for completion */
static int blk_read(struct uk_blkdev *bd, __u64 lba, __u32 n, void *buf)
{
	__sector max = uk_blkdev_max_sec_per_req(bd);
	struct uk_blkreq req;
	__u32 done = 0, k;
	int rc;

	while (done < n) {
		k = n - done > max ? max : n - done;
		uk_blkreq_init(&req, UK_BLKREQ_READ, lba + done, k, (__u8 *)buf + (unsigned long)SECTOR * done, NULL, NULL);
		rc = uk_blkdev_queue_submit_one(bd, 0, &req);
		if (!uk_blkdev_status_successful(rc))
			return EIO;
		while (!uk_blkreq_is_done(&req))
			uk_blkdev_queue_finish_reqs(bd, 0);
		if (req.result)
			return EIO;
		done += k;
	}
	return 0;
}

/* make block device 0 ready (configure, one queue, start) unless it already runs */
static int blk_ready(struct uk_blkdev *bd)
{
	struct uk_blkdev_conf conf = { .nb_queues = 1 };
	struct uk_blkdev_queue_info qi;
	struct uk_blkdev_queue_conf qc = { 0 };

	if (uk_blkdev_state_get(bd) == UK_BLKDEV_RUNNING)
		return 0;
	if (uk_blkdev_configure(bd, &conf) || uk_blkdev_queue_get_info(bd, 0, &qi))
		return EIO;
	qc.a = uk_alloc_get_default();
	if (uk_blkdev_queue_configure(bd, 0, qi.nb_max, &qc) || uk_blkdev_start(bd))
		return EIO;
	return 0;
}

static int next_clus(struct fatro_mount *m, __u32 c, __u32 *next)
{
	__u64 lba = m->fat_lba + (__u64)c * 4 / SECTOR;
	int rc;

	if (c < 2 || c >= m->nclus + 2)
		return EIO;
	if (lba != m->fat_cached) {
		if ((rc = blk_read(m->bd, lba, 1, m->fat_buf)))
			return rc;
		m->fat_cached = lba;
	}
	*next = le32(m->fat_buf + (c * 4) % SECTOR) & 0x0fffffff;
	return 0;
}

static int read_clus(struct fatro_mount *m, __u32 c)
{
	int rc;

	if (c < 2 || c >= m->nclus + 2)
		return EIO;
	if (c == m->clus_cached)
		return 0;
	m->clus_cached = 0;
	if ((rc = blk_read(m->bd, m->data_lba + (__u64)(c - 2) * m->spc, m->spc, m->clus_buf)))
		return rc;
	m->clus_cached = c;
	return 0;
}

static __u8 lfn_sum(const __u8 *n)
{
	__u8 s = 0;
	int i;

	for (i = 0; i < 11; i++)
		s = ((s & 1) << 7) + (s >> 1) + n[i];
	return s;
}

/* Walk a directory. For each entry (no deleted ones, no volume labels, no long-name parts) call cb with its name, the
 * 32-byte 8.3 entry and a number unique in the file system (the entry's place); stop when cb returns non-zero */
typedef int (*dir_cb_t)(void *arg, const char *name, const __u8 *e, __u64 ino);

static int dir_walk(struct fatro_mount *m, __u32 clus, dir_cb_t cb, void *arg)
{
	char lfn[256], name[256];
	int have_lfn = 0, rc;
	__u8 lfn_check = 0;
	__u32 i, n = m->clus_bytes / 32;

	while (clus >= 2 && clus < FAT_EOC) {
		if ((rc = read_clus(m, clus)))
			return rc;
		for (i = 0; i < n; i++) {
			const __u8 *e = m->clus_buf + 32 * i;

			if (e[0] == 0)
				return 0;
			if (e[0] == 0xe5) {
				have_lfn = 0;
				continue;
			}
			if ((e[11] & 0x3f) == ATTR_LFN) {
				static const int off[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };
				int seq = e[0] & 0x1f, k;

				if (e[0] & 0x40) {
					memset(lfn, 0, sizeof(lfn));
					have_lfn = 1;
					lfn_check = e[13];
				}
				if (seq < 1 || seq > 19 || e[13] != lfn_check) {
					have_lfn = 0;
					continue;
				}
				for (k = 0; k < 13; k++) {
					__u16 ch = le16(e + off[k]);

					if (ch == 0 || ch == 0xffff)
						break;
					lfn[(seq - 1) * 13 + k] = ch < 0x80 ? (char)ch : '?';
				}
				continue;
			}
			if (e[11] & ATTR_VOLUME) {
				have_lfn = 0;
				continue;
			}
			if (have_lfn && lfn_sum(e) == lfn_check && lfn[0]) {
				strcpy(name, lfn);
			} else {
				int k, j = 0;

				for (k = 0; k < 8 && e[k] != ' '; k++)
					name[j++] = (e[12] & 0x08) && e[k] >= 'A' && e[k] <= 'Z' ? e[k] + 32 : e[k];
				if (e[8] != ' ') {
					name[j++] = '.';
					for (k = 8; k < 11 && e[k] != ' '; k++)
						name[j++] = (e[12] & 0x10) && e[k] >= 'A' && e[k] <= 'Z' ? e[k] + 32 : e[k];
				}
				name[j] = 0;
				if ((__u8)name[0] == 0x05)
					name[0] = (char)0xe5;
			}
			have_lfn = 0;
			if ((rc = cb(arg, name, e, ((__u64)clus << 16 | i) + 2)))
				return rc > 0 ? 0 : rc;
		}
		if ((rc = next_clus(m, clus, &clus)))
			return rc;
	}
	return 0;
}

static void fill_node(struct fatro_node *np, const __u8 *e)
{
	np->clus = (__u32)le16(e + 20) << 16 | le16(e + 26);
	np->size = le32(e + 28);
	np->dir = !!(e[11] & ATTR_DIR);
}

/* vnode operations */
struct lookup_arg { const char *name; __u8 e[32]; __u64 ino; int found; };

static int lookup_cb(void *arg, const char *name, const __u8 *e, __u64 ino)
{
	struct lookup_arg *a = arg;

	if (strcasecmp(name, a->name))
		return 0;
	memcpy(a->e, e, 32);
	a->ino = ino;
	a->found = 1;
	return 1;
}

static int fatro_lookup(struct vnode *dvp, const char *name, struct vnode **vpp)
{
	struct fatro_mount *m = dvp->v_mount->m_data;
	struct fatro_node *dnp = dvp->v_data, *np;
	struct lookup_arg a = { .name = name };
	struct vnode *vp;
	int rc;

	*vpp = NULL;
	if (!*name)
		return ENOENT;
	uk_mutex_lock(&m->lock);
	rc = dir_walk(m, dnp->clus, lookup_cb, &a);
	uk_mutex_unlock(&m->lock);
	if (rc)
		return rc;
	if (!a.found)
		return ENOENT;
	if (vfscore_vget(dvp->v_mount, a.ino, &vp)) {
		*vpp = vp;	/* in the cache */
		return 0;
	}
	if (!vp)
		return ENOMEM;
	np = malloc(sizeof(*np));
	if (!np) {
		vput(vp);
		return ENOMEM;
	}
	fill_node(np, a.e);
	vp->v_data = np;
	vp->v_type = np->dir ? VDIR : VREG;
	vp->v_mode = np->dir ? 0555 : 0444;
	vp->v_size = np->size;
	*vpp = vp;
	return 0;
}

static int fatro_read(struct vnode *vp, struct vfscore_file *fp __unused, struct uio *uio, int ioflag __unused)
{
	struct fatro_mount *m = vp->v_mount->m_data;
	struct fatro_node *np = vp->v_data;
	__u32 c, idx, k;
	int rc = 0;

	if (vp->v_type == VDIR)
		return EISDIR;
	if (uio->uio_offset < 0)
		return EINVAL;
	if (uio->uio_resid == 0 || uio->uio_offset >= np->size)
		return 0;
	uk_mutex_lock(&m->lock);
	c = np->clus;
	idx = uio->uio_offset / m->clus_bytes;
	for (k = 0; k < idx && !rc; k++)
		rc = next_clus(m, c, &c);
	while (!rc && uio->uio_resid > 0 && uio->uio_offset < np->size) {
		__u32 in = uio->uio_offset % m->clus_bytes;
		__u64 want = (__u64)in + uio->uio_resid;
		__u32 nmax, n = 1, last = c, nx, len;
		__u8 *src;

		if (want > (__u64)in + (np->size - uio->uio_offset))
			want = (__u64)in + (np->size - uio->uio_offset);
		nmax = (want + m->clus_bytes - 1) / m->clus_bytes;
		if (nmax > RUN_BYTES / m->clus_bytes)
			nmax = RUN_BYTES / m->clus_bytes;
		/* clusters that follow each other on the disk are read with one request (the Pi's boot partition has
		 * 512-byte clusters: one request per cluster made a 10 MB file take 9.8 s, README §2) */
		while (n < nmax && !(rc = next_clus(m, last, &nx)) && nx == last + 1) {
			last = nx;
			n++;
		}
		if (rc)
			break;
		if (n == 1) {
			if ((rc = read_clus(m, c)))
				break;
			src = m->clus_buf;
		} else {
			if ((rc = blk_read(m->bd, m->data_lba + (__u64)(c - 2) * m->spc, n * m->spc, m->run_buf)))
				break;
			src = m->run_buf;
		}
		len = n * m->clus_bytes - in;
		if (len > np->size - uio->uio_offset)
			len = np->size - uio->uio_offset;
		if (len > uio->uio_resid)
			len = uio->uio_resid;
		if ((rc = vfscore_uiomove(src + in, len, uio)))
			break;
		if (uio->uio_offset >= np->size)
			break;
		if (in + len < n * m->clus_bytes)	/* stopped inside the run: continue in the cluster reached */
			c += (in + len) / m->clus_bytes;
		else
			rc = next_clus(m, last, &c);
	}
	uk_mutex_unlock(&m->lock);
	return rc;
}

struct readdir_arg { long want, seen; struct dirent64 *d; int found; };

static int readdir_cb(void *arg, const char *name, const __u8 *e, __u64 ino)
{
	struct readdir_arg *a = arg;

	if (a->seen++ < a->want)
		return 0;
	a->d->d_type = (e[11] & ATTR_DIR) ? DT_DIR : DT_REG;
	a->d->d_fileno = ino;
	strlcpy(a->d->d_name, name, sizeof(a->d->d_name));
	a->found = 1;
	return 1;
}

static int fatro_readdir(struct vnode *vp, struct vfscore_file *fp, struct dirent64 *dir)
{
	struct fatro_mount *m = vp->v_mount->m_data;
	struct fatro_node *np = vp->v_data;
	struct readdir_arg a = { .want = fp->f_offset, .d = dir };
	int rc;

	uk_mutex_lock(&m->lock);
	rc = dir_walk(m, np->clus, readdir_cb, &a);
	uk_mutex_unlock(&m->lock);
	if (rc)
		return rc;
	if (!a.found)
		return ENOENT;
	fp->f_offset++;
	return 0;
}

static int fatro_getattr(struct vnode *vp, struct vattr *attr)
{
	memset(attr, 0, sizeof(*attr));
	attr->va_nodeid = vp->v_ino;
	attr->va_type = vp->v_type;
	attr->va_mode = vp->v_type == VDIR ? 0555 : 0444;
	attr->va_size = vp->v_size;
	attr->va_nlink = 1;
	return 0;
}

static int fatro_inactive(struct vnode *vp)
{
	struct fatro_mount *m = vp->v_mount->m_data;

	if (vp->v_data && vp != vp->v_mount->m_root->d_vnode)
		free(vp->v_data);
	vp->v_data = NULL;
	(void)m;
	return 0;
}

#define fatro_open	((vnop_open_t)vfscore_vop_nullop)
#define fatro_close	((vnop_close_t)vfscore_vop_nullop)
#define fatro_seek	((vnop_seek_t)vfscore_vop_nullop)
#define fatro_fsync	((vnop_fsync_t)vfscore_vop_nullop)
#define fatro_ioctl	((vnop_ioctl_t)vfscore_vop_einval)
#define fatro_write	((vnop_write_t)vfscore_vop_erofs)
#define fatro_create	((vnop_create_t)vfscore_vop_erofs)
#define fatro_remove	((vnop_remove_t)vfscore_vop_erofs)
#define fatro_rename	((vnop_rename_t)vfscore_vop_erofs)
#define fatro_mkdir	((vnop_mkdir_t)vfscore_vop_erofs)
#define fatro_rmdir	((vnop_rmdir_t)vfscore_vop_erofs)
#define fatro_setattr	((vnop_setattr_t)vfscore_vop_erofs)
#define fatro_truncate	((vnop_truncate_t)vfscore_vop_erofs)
#define fatro_link	((vnop_link_t)vfscore_vop_erofs)
#define fatro_fallocate	((vnop_fallocate_t)vfscore_vop_erofs)
#define fatro_readlink	((vnop_readlink_t)vfscore_vop_einval)
#define fatro_symlink	((vnop_symlink_t)vfscore_vop_erofs)
#define fatro_poll	((vnop_poll_t)vfscore_vop_einval)

static struct vnops fatro_vnops = {
	fatro_open, fatro_close, fatro_read, fatro_write, fatro_seek, fatro_ioctl, fatro_fsync, fatro_readdir,
	fatro_lookup, fatro_create, fatro_remove, fatro_rename, fatro_mkdir, fatro_rmdir, fatro_getattr,
	fatro_setattr, fatro_inactive, fatro_truncate, fatro_link, (vnop_cache_t)NULL, fatro_fallocate,
	fatro_readlink, fatro_symlink, fatro_poll,
};

/* mount operations */
static int fatro_mount(struct mount *mp, const char *dev __unused, int flags __unused, const void *data)
{
	const char *part = data ? data : "1";
	struct fatro_mount *m;
	struct fatro_node *root;
	__u8 *b;
	__u32 rsvd, nfats, fatsz, totsec;
	int rc = EINVAL;

	if (uk_blkdev_count() < 1)
		return ENODEV;
	m = calloc(1, sizeof(*m));
	root = calloc(1, sizeof(*root));
	b = uk_memalign(uk_alloc_get_default(), 64, SECTOR);
	if (!m || !root || !b) {
		rc = ENOMEM;
		goto fail;
	}
	m->bd = uk_blkdev_get(0);
	if (blk_ready(m->bd) || uk_blkdev_ssize(m->bd) != SECTOR) {
		rc = EIO;
		goto fail;
	}
	if (part[0] >= '1' && part[0] <= '4') {
		if ((rc = blk_read(m->bd, 0, 1, b)))
			goto fail;
		if (b[510] != 0x55 || b[511] != 0xaa) {
			rc = EINVAL;
			goto fail;
		}
		m->part_lba = le32(b + 446 + 16 * (part[0] - '1') + 8);
	}
	if ((rc = blk_read(m->bd, m->part_lba, 1, b)))
		goto fail;
	if (le16(b + 11) != SECTOR || le16(b + 22) != 0 || memcmp(b + 82, "FAT32   ", 8) || !b[13] || !b[16]) {
		uk_pr_err("fatro: no FAT32 file system at sector %lu\n", (unsigned long)m->part_lba);
		rc = EINVAL;
		goto fail;
	}
	m->spc = b[13];
	rsvd = le16(b + 14);
	nfats = b[16];
	fatsz = le32(b + 36);
	totsec = le16(b + 19) ? le16(b + 19) : le32(b + 32);
	m->root_clus = le32(b + 44);
	m->clus_bytes = m->spc * SECTOR;
	m->fat_lba = m->part_lba + rsvd;
	m->data_lba = m->fat_lba + (__u64)nfats * fatsz;
	m->nclus = (totsec - (rsvd + nfats * fatsz)) / m->spc;
	m->clus_buf = uk_memalign(uk_alloc_get_default(), 64, m->clus_bytes);
	m->run_buf = m->clus_bytes <= RUN_BYTES ? uk_memalign(uk_alloc_get_default(), 64, RUN_BYTES) : NULL;
	m->fat_buf = b;
	m->fat_cached = (__u64)-1;
	if (!m->clus_buf || !m->run_buf) {	/* clusters over RUN_BYTES (FAT32 allows 32 KiB at most) are refused */
		rc = ENOMEM;
		goto fail;
	}
	uk_mutex_init(&m->lock);
	root->clus = m->root_clus;
	root->dir = 1;
	mp->m_data = m;
	mp->m_root->d_vnode->v_data = root;
	mp->m_flags |= MNT_RDONLY;
	uk_pr_info("fatro: FAT32 at sector %lu, %u-byte clusters, %u clusters\n", (unsigned long)m->part_lba,
		   m->clus_bytes, m->nclus);
	return 0;
fail:
	free(root);
	free(m);
	if (b)
		uk_free(uk_alloc_get_default(), b);
	return rc;
}

static int fatro_unmount(struct mount *mp, int flags __unused)
{
	struct fatro_mount *m = mp->m_data;

	vfscore_release_mp_dentries(mp);
	free(mp->m_root->d_vnode->v_data);
	uk_free(uk_alloc_get_default(), m->clus_buf);
	uk_free(uk_alloc_get_default(), m->run_buf);
	uk_free(uk_alloc_get_default(), m->fat_buf);
	free(m);
	return 0;
}

#define fatro_sync	((vfsop_sync_t)vfscore_nullop)
#define fatro_vget	((vfsop_vget_t)vfscore_nullop)
#define fatro_statfs	((vfsop_statfs_t)vfscore_nullop)

static struct vfsops fatro_vfsops = {
	fatro_mount, fatro_unmount, fatro_sync, fatro_vget, fatro_statfs, &fatro_vnops,
};

static struct vfscore_fs_type fs_fatro = {
	.vs_name = "fatro",
	.vs_init = NULL,
	.vs_op = &fatro_vfsops,
};

UK_FS_REGISTER(fs_fatro);
