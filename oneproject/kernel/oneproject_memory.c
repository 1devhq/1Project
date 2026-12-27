// SPDX-License-Identifier: GPL-2.0-only
/*
 * Experimental computation-on-demand memory; read-only fixed u64 recipes (ID24 v0.5.3.1).
 * No changes to the normal kernel allocators, scheduler, or existing file ABI.
 */
#include <linux/atomic.h>
#include <linux/compat.h>
#include <linux/fs.h>
#include <linux/highmem.h>
#include <linux/kref.h>
#include <linux/ktime.h>
#include <linux/miscdevice.h>
#include <linux/mm.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/slab.h>
#include <linux/sched.h>
#include <linux/string.h>
#include <linux/spinlock.h>
#include <linux/uaccess.h>
#include <linux/xarray.h>
#include "../include/recipe_v5.h"

/* Load-time controls keep measurement and policy separately selectable. */
static bool adaptive = true;
module_param(adaptive, bool, 0444);
MODULE_PARM_DESC(adaptive, "Use sparse direct directory and adaptive fault batching");

static bool profile;
module_param(profile, bool, 0444);
MODULE_PARM_DESC(profile, "Collect fault stage timing (adds overhead)");

static unsigned int batch_pages = 8;
module_param(batch_pages, uint, 0444);
MODULE_PARM_DESC(batch_pages, "Maximum sequential fault batch (1-8, clamped)");

static bool prepopulate;
module_param(prepopulate, bool, 0444);
MODULE_PARM_DESC(prepopulate, "Opt-in install complete eligible mappings at mmap time");
static unsigned int prepopulate_limit_mib = 128;
module_param(prepopulate_limit_mib, uint, 0444);
MODULE_PARM_DESC(prepopulate_limit_mib, "Maximum mapping size eligible for prepopulation (MiB, <=1024)");
static unsigned int prepopulate_fail_after;
module_param(prepopulate_fail_after, uint, 0444);
MODULE_PARM_DESC(prepopulate_fail_after, "VM test only: fail eligible mmap after this many PTEs (0 disables)");

#define OP_PREPOP_BATCH 64
#define OP_LEAF_SHIFT 9
#define OP_LEAF_SLOTS (1UL << OP_LEAF_SHIFT)
#define OP_BATCH_MAX 8

struct op_leaf {
	struct page *pages[OP_LEAF_SLOTS];
};

enum op_stage { OP_LOOKUP, OP_ALLOC, OP_FILL, OP_PUBLISH, OP_PTE, OP_TOTAL, OP_PREPOP, OP_STAGES };
static const char * const op_stage_names[OP_STAGES] = {
	"lookup", "allocation", "evaluation", "publication", "pte", "fault", "prepopulate"
};
static atomic64_t op_stage_calls[OP_STAGES];
static atomic64_t op_stage_ns[OP_STAGES];
static atomic64_t op_generated, op_reused, op_races, op_prefetched;
static atomic64_t op_batch_candidates, op_batch_faults;
static atomic64_t op_prepop_pages, op_prepop_mappings;
/* Global logical mapping reservation, including unpublished mappings. */
static atomic64_t op_reserved_bytes = ATOMIC64_INIT(0);

static inline u64 op_clock(void)
{
	return profile ? ktime_get_ns() : 0;
}

static inline void op_measure(enum op_stage stage, u64 start)
{
	if (profile) {
		atomic64_add(ktime_get_ns() - start, &op_stage_ns[stage]);
		atomic64_inc(&op_stage_calls[stage]);
	}
}

static int op_stats_get(char *buffer, const struct kernel_param *kp)
{
	int n = 0, i;

	n += scnprintf(buffer + n, PAGE_SIZE - n,
		       "generated=%lld reused=%lld races=%lld prefetched=%lld batch_candidates=%lld batch_faults=%lld prepop_pages=%lld prepop_mappings=%lld reserved_bytes=%lld\n",
		       (long long)atomic64_read(&op_generated),
		       (long long)atomic64_read(&op_reused),
		       (long long)atomic64_read(&op_races),
		       (long long)atomic64_read(&op_prefetched),
		       (long long)atomic64_read(&op_batch_candidates),
		       (long long)atomic64_read(&op_batch_faults),
		       (long long)atomic64_read(&op_prepop_pages),
		       (long long)atomic64_read(&op_prepop_mappings),
		       (long long)atomic64_read(&op_reserved_bytes));
	for (i = 0; i < OP_STAGES; i++)
		n += scnprintf(buffer + n, PAGE_SIZE - n, "%s calls=%lld ns=%lld\n",
			       op_stage_names[i],
			       (long long)atomic64_read(&op_stage_calls[i]),
			       (long long)atomic64_read(&op_stage_ns[i]));
	return n;
}

static const struct kernel_param_ops op_stats_ops = { .get = op_stats_get };
module_param_cb(profile_stats, &op_stats_ops, NULL, 0444);
MODULE_PARM_DESC(profile_stats, "Aggregate timings since module load (enable profile=1)");

struct op_file {
	struct mutex lock;
	struct oneproject_recipe_v5 config;
};

struct op_mapping {
	struct kref ref;
	struct oneproject_recipe_v5 config;
	struct xarray pages;
	struct op_leaf **directory;
	unsigned long nr_leaves;
	spinlock_t predictor_lock;
	unsigned long next_page;
	unsigned int consecutive;
	bool seen;

	unsigned long first_page;
	unsigned long nr_pages;
	u64 reserved_bytes;
};

static bool op_reserve(u64 bytes)
{
	s64 old, new;

	do {
		old = atomic64_read(&op_reserved_bytes);
		if (bytes > ONEPROJECT_MAX_BYTES - (u64)old)
			return false;
		new = old + bytes;
	} while (atomic64_cmpxchg(&op_reserved_bytes, old, new) != old);
	return true;
}

static void op_mapping_free(struct kref *ref)
{
	struct op_mapping *m = container_of(ref, struct op_mapping, ref);
	unsigned long index;
	struct page *page;

	/* Entries are immutable and no fault can outlive the last VMA ref. */
	if (m->directory) {
		unsigned long i, j;
		for (i = 0; i < m->nr_leaves; i++) {
			struct op_leaf *leaf = m->directory[i];
			if (!leaf)
				continue;
			for (j = 0; j < OP_LEAF_SLOTS; j++)
				if (leaf->pages[j])
					put_page(leaf->pages[j]);
			kfree(leaf);
		}
		kfree(m->directory);
	} else {
		xa_for_each(&m->pages, index, page)
			put_page(page);
	}
	xa_destroy(&m->pages);
	atomic64_sub(m->reserved_bytes, &op_reserved_bytes);
	kfree(m);
}

static void op_vma_open(struct vm_area_struct *vma)
{
	struct op_mapping *m = vma->vm_private_data;

	kref_get(&m->ref);
}

static void op_vma_close(struct vm_area_struct *vma)
{
	struct op_mapping *m = vma->vm_private_data;

	/* Failed mmap may already have detached and released its private state. */
	if (m)
		kref_put(&m->ref, op_mapping_free);
}

static vm_fault_t op_fault_v51(struct vm_fault *vmf)
{
	struct op_mapping *m = vmf->vma->vm_private_data;
	const __u64 per_page = PAGE_SIZE / sizeof(__u64);
	struct page *page;
	void *data, *old;
	__u64 filled;

	if (vmf->pgoff < m->first_page ||
	    vmf->pgoff - m->first_page >= m->nr_pages)
		return VM_FAULT_SIGBUS;

	/*
	 * A mapping and its inherited/split VMAs share immutable pages.
	 * Entries are never evicted while a VMA reference exists. This makes
	 * the lookup safe without an additional page reference or mutex.
	 */
	page = xa_load(&m->pages, vmf->pgoff);
	if (page)
		return vmf_insert_page(vmf->vma, vmf->address, page);

	page = alloc_page(GFP_KERNEL_ACCOUNT);
	if (!page)
		return VM_FAULT_OOM;
	data = kmap_local_page(page);
	filled = oneproject_fill_v5(&m->config.recipe,
				    (__u64)vmf->pgoff * per_page,
				    data, per_page, m->config.rounds);
	/*
	 * Every byte is initialized before publication, including partial
	 * final pages. Full pages need no separate explicit zero pass.
	 */
	memset((__u64 *)data + filled, 0,
	       PAGE_SIZE - filled * sizeof(__u64));
	kunmap_local(data);

	/*
	 * Publish only completely initialized pages. A racing loser drops
	 * its candidate and uses the already published immutable page.
	 */
	old = xa_cmpxchg(&m->pages, vmf->pgoff, NULL, page,
			 GFP_KERNEL_ACCOUNT);
	if (xa_is_err(old)) {
		put_page(page);
		return VM_FAULT_OOM;
	}
	if (old) {
		put_page(page);
		page = old;
	}
	/* The XArray owns the allocation ref; the PTE gets its own ref. */
	return vmf_insert_page(vmf->vma, vmf->address, page);
}

/* Directory leaves and entries are installed once and live until the
 * final VMA reference is dropped. Acquire pairs with cmpxchg publication.
 */
static struct page **op_slot(struct op_mapping *m, unsigned long index)
{
	unsigned long relative = index - m->first_page;
	unsigned long bucket = relative >> OP_LEAF_SHIFT;
	struct op_leaf *leaf, *other;

	leaf = smp_load_acquire(&m->directory[bucket]);
	if (!leaf) {
		leaf = kzalloc(sizeof(*leaf), GFP_KERNEL_ACCOUNT);
		if (!leaf)
			return NULL;
		other = cmpxchg(&m->directory[bucket], NULL, leaf);
		if (other) {
			kfree(leaf);
			leaf = other;
		}
	}
	return &leaf->pages[relative & (OP_LEAF_SLOTS - 1)];
}

/* Return a fully initialized backing page, retaining one mapping-owned ref.
 * No page can be removed while the current VMA is alive.
 */
static struct page *op_backing(struct op_mapping *m, unsigned long index)
{
	const __u64 per_page = PAGE_SIZE / sizeof(__u64);
	struct page *page, **slot = NULL;
	void *old, *data;
	__u64 filled;
	u64 t = op_clock();

	if (m->directory) {
		slot = op_slot(m, index);
		if (!slot) {
			op_measure(OP_LOOKUP, t);
			return NULL;
		}
		page = smp_load_acquire(slot);
	} else {
		page = xa_load(&m->pages, index);
	}
	op_measure(OP_LOOKUP, t);
	if (page) {
		if (profile)
			atomic64_inc(&op_reused);
		return page;
	}

	t = op_clock();
	page = alloc_page(GFP_KERNEL_ACCOUNT);
	op_measure(OP_ALLOC, t);
	if (!page)
		return NULL;
	t = op_clock();
	data = kmap_local_page(page);
	filled = oneproject_fill_v5(&m->config.recipe, (__u64)index * per_page,
				    data, per_page, m->config.rounds);
	memset((__u64 *)data + filled, 0,
	       PAGE_SIZE - filled * sizeof(__u64));
	kunmap_local(data);
	op_measure(OP_FILL, t);

	t = op_clock();
	if (slot)
		old = cmpxchg(slot, NULL, page);
	else
		old = xa_cmpxchg(&m->pages, index, NULL, page, GFP_KERNEL_ACCOUNT);
	op_measure(OP_PUBLISH, t);
	if (!slot && xa_is_err(old)) {
		put_page(page);
		return NULL;
	}
	if (old) {
		put_page(page);
		page = old;
		if (profile)
			atomic64_inc(&op_races);
	} else if (profile) {
		atomic64_inc(&op_generated);
	}
	return page;
}

/* Unpublished mapping: no competing faults can access these slots. Keep the
 * previous v0.5.2 demand helper unchanged for the baseline and fallback.
 */
static struct page *op_backing_eager(struct op_mapping *m, unsigned long index)
{
	const __u64 per_page = PAGE_SIZE / sizeof(__u64);
	unsigned long relative = index - m->first_page;
	unsigned long bucket = relative >> OP_LEAF_SHIFT;
	struct op_leaf *leaf;
	struct page *page;
	__u64 filled;
	void *data;
	u64 t;

	if (!m->directory)
		return op_backing(m, index);
	t = op_clock();
	leaf = m->directory[bucket];
	if (!leaf) {
		leaf = kzalloc(sizeof(*leaf), GFP_KERNEL_ACCOUNT);
		if (!leaf) {
			op_measure(OP_LOOKUP, t);
			return NULL;
		}
		smp_store_release(&m->directory[bucket], leaf);
	}
	op_measure(OP_LOOKUP, t);
	t = op_clock();
	page = alloc_page(GFP_KERNEL_ACCOUNT);
	op_measure(OP_ALLOC, t);
	if (!page)
		return NULL;
	t = op_clock();
	data = kmap_local_page(page);
	filled = oneproject_fill_v5(&m->config.recipe, (__u64)index * per_page,
				    data, per_page, m->config.rounds);
	memset((__u64 *)data + filled, 0, PAGE_SIZE - filled * sizeof(__u64));
	kunmap_local(data);
	op_measure(OP_FILL, t);
	t = op_clock();
	smp_store_release(&leaf->pages[relative & (OP_LEAF_SLOTS - 1)], page);
	op_measure(OP_PUBLISH, t);
	if (profile)
		atomic64_inc(&op_generated);
	return page;
}

/* A consecutive fault stream is evidence of locality, not of individual
 * loads. Bound speculative work to this VMA and this mapping. Random
 * accesses and expensive recipes stay demand-only.
 */
static unsigned int op_choose_batch(struct op_mapping *m, struct vm_fault *vmf)
{
	unsigned int cap = clamp_t(unsigned int, batch_pages, 1, OP_BATCH_MAX);
	unsigned int n = 1;
	unsigned long remaining;

	if (!adaptive || m->config.rounds > 16 || cap == 1)
		return 1;
	remaining = min(m->nr_pages - (vmf->pgoff - m->first_page),
			(vmf->vma->vm_end - vmf->address) >> PAGE_SHIFT);
	spin_lock(&m->predictor_lock);
	if (m->seen && vmf->pgoff == m->next_page)
		m->consecutive = min(m->consecutive + 1, 4U);
	else
		m->consecutive = 0;
	if (m->consecutive >= 2)
		n = min(cap, m->consecutive >= 4 ? 8U : 4U);
	n = min_t(unsigned int, n, remaining);
	m->next_page = vmf->pgoff + n;
	m->seen = true;
	spin_unlock(&m->predictor_lock);
	return n;
}

static vm_fault_t op_fault(struct vm_fault *vmf)
{
	struct op_mapping *m = vmf->vma->vm_private_data;
	struct page *page;
	vm_fault_t result, speculative;
	unsigned int n, i;
	u64 start, t;

	/* Exact previously validated fault path, for uninstrumented A/B. */
	if (!adaptive && !profile)
		return op_fault_v51(vmf);
	if (vmf->pgoff < m->first_page ||
	    vmf->pgoff - m->first_page >= m->nr_pages)
		return VM_FAULT_SIGBUS;
	start = op_clock();
	page = op_backing(m, vmf->pgoff);
	if (!page) {
		result = VM_FAULT_OOM;
		goto done;
	}
	t = op_clock();
	result = vmf_insert_page(vmf->vma, vmf->address, page);
	op_measure(OP_PTE, t);
	if (result & VM_FAULT_ERROR)
		goto done;

	n = op_choose_batch(m, vmf);
	if (profile && n > 1) {
		atomic64_inc(&op_batch_faults);
		atomic64_add(n - 1, &op_batch_candidates);
	}
	for (i = 1; i < n; i++) {
		/* Speculation must never turn a successful main fault into failure. */
		page = op_backing(m, vmf->pgoff + i);
		if (!page)
			break;
		t = op_clock();
		speculative = vmf_insert_page(vmf->vma,
				vmf->address + (unsigned long)i * PAGE_SIZE, page);
		op_measure(OP_PTE, t);
		if (speculative & VM_FAULT_ERROR)
			break;
		if (profile)
			atomic64_inc(&op_prefetched);
	}
done:
	op_measure(OP_TOTAL, start);
	return result;
}

static const struct vm_operations_struct op_vm_ops = {
	.open = op_vma_open,
	.close = op_vma_close,
	.fault = op_fault,
};

static int op_open(struct inode *inode, struct file *file)
{
	struct op_file *f = kzalloc(sizeof(*f), GFP_KERNEL_ACCOUNT);

	if (!f)
		return -ENOMEM;
	mutex_init(&f->lock);
	file->private_data = f;
	return 0;
}

static int op_release(struct inode *inode, struct file *file)
{
	kfree(file->private_data);
	return 0;
}

static long op_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct op_file *f = file->private_data;
	struct oneproject_recipe_v5 config = { 0 };

	switch (cmd) {
	case ONEPROJECT_SET_RECIPE:
		if (copy_from_user(&config.recipe, (void __user *)arg,
				   sizeof(config.recipe)))
			return -EFAULT;
		break;
	case ONEPROJECT_SET_RECIPE_V5:
		if (copy_from_user(&config, (void __user *)arg, sizeof(config)))
			return -EFAULT;
		break;
	default:
		return -ENOTTY;
	}
	if (!config.recipe.count ||
	    config.recipe.count > ONEPROJECT_MAX_BYTES / sizeof(__u64) ||
	    config.rounds > ONEPROJECT_V5_MAX_ROUNDS || config.reserved)
		return -EINVAL;

	mutex_lock(&f->lock);
	f->config = config;
	mutex_unlock(&f->lock);
	return 0;
}

/* Called with mmap write lock, before the mapping is returned to userspace.
 * vm_insert_pages() gives each PTE its own ref and batches page-table
 * locking. The mapping retains backing refs for fork or later re-faults.
 * On error, op_mmap releases the mapping-owned refs and reservation.
 * The core mmap error path tears down partially installed PTEs; those
 * PTEs own independent page refs until that teardown.
 */
static int op_prepopulate(struct op_mapping *m, struct vm_area_struct *vma)
{
	struct page *batch[OP_PREPOP_BATCH];
	unsigned long done = 0, n, remain, i;
	u64 start = op_clock(), t;
	int ret = 0;

	while (done < m->nr_pages) {
		n = min_t(unsigned long, OP_PREPOP_BATCH, m->nr_pages - done);
		if (prepopulate_fail_after) {
			if (done >= prepopulate_fail_after) {
				ret = -ENOMEM;
				break;
			}
			n = min_t(unsigned long, n, prepopulate_fail_after - done);
		}
		for (i = 0; i < n; i++) {
			batch[i] = op_backing_eager(m, m->first_page + done + i);
			if (!batch[i]) {
				ret = -ENOMEM;
				goto out;
			}
		}
		remain = n;
		t = op_clock();
		ret = vm_insert_pages(vma, vma->vm_start + done * PAGE_SIZE,
				      batch, &remain);
		op_measure(OP_PTE, t);
		if (profile)
			atomic64_add(n - remain, &op_prepop_pages);
		if (ret || remain) {
			if (!ret)
				ret = -EFAULT;
			break;
		}
		done += n;
		cond_resched();
	}
out:
	if (!ret && profile)
		atomic64_inc(&op_prepop_mappings);
	op_measure(OP_PREPOP, start);
	return ret;
}

static int op_mmap(struct file *file, struct vm_area_struct *vma)
{
	struct op_file *f = file->private_data;
	struct op_mapping *m;
	unsigned long length = (vma->vm_end - vma->vm_start) >> PAGE_SHIFT;
	__u64 pages;
	int ret;

	if (!(vma->vm_flags & VM_SHARED) ||
	    (vma->vm_flags & (VM_WRITE | VM_EXEC)))
		return -EACCES;

	m = kzalloc(sizeof(*m), GFP_KERNEL_ACCOUNT);
	if (!m)
		return -ENOMEM;
	mutex_lock(&f->lock);
	m->config = f->config;
	mutex_unlock(&f->lock);

	pages = DIV_ROUND_UP_ULL(m->config.recipe.count, PAGE_SIZE / sizeof(__u64));
	if (!length || vma->vm_pgoff >= pages ||
	    length > pages - vma->vm_pgoff) {
		kfree(m);
		return -EINVAL;
	}

	m->first_page = vma->vm_pgoff;
	m->nr_pages = length;
	m->reserved_bytes = (u64)length << PAGE_SHIFT;
	if (!op_reserve(m->reserved_bytes)) {
		kfree(m);
		return -ENOMEM;
	}
	xa_init(&m->pages);
	spin_lock_init(&m->predictor_lock);
	if (adaptive) {
		m->nr_leaves = DIV_ROUND_UP(length, OP_LEAF_SLOTS);
		/* On allocation failure retain the XArray fallback. */
		m->directory = kcalloc(m->nr_leaves, sizeof(*m->directory),
				       GFP_KERNEL_ACCOUNT);
	}
	kref_init(&m->ref);
	vm_flags_clear(vma, VM_MAYWRITE | VM_MAYEXEC);
	vm_flags_set(vma, VM_MIXEDMAP | VM_DONTEXPAND | VM_DONTDUMP);
	vma->vm_ops = &op_vm_ops;
	vma->vm_private_data = m;
	if (prepopulate && (vma->vm_flags & VM_READ) &&
	    m->reserved_bytes <= ((u64)min(prepopulate_limit_mib, 1024U) << 20)) {
		ret = op_prepopulate(m, vma);
		if (ret) {
			/*
			 * A failed mmap never publishes this VMA. Do not rely
			 * on the core invoking our close callback on failure.
			 * Detach first so a subsequent close cannot double-put.
			 * Inserted PTEs retain their own refs until core teardown.
			 */
			vma->vm_private_data = NULL;
			kref_put(&m->ref, op_mapping_free);
			return ret;
		}
	}
	return 0;
}

static const struct file_operations op_fops = {
	.owner = THIS_MODULE,
	.open = op_open,
	.release = op_release,
	.unlocked_ioctl = op_ioctl,
#ifdef CONFIG_COMPAT
	.compat_ioctl = compat_ptr_ioctl,
#endif
	.mmap = op_mmap,
};

static struct miscdevice op_device = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "oneproject-memory",
	.fops = &op_fops,
	.mode = 0600,
};

module_misc_device(op_device);
MODULE_LICENSE("GPL");
MODULE_VERSION("0.5.3.1");
MODULE_DESCRIPTION("The 1Project ID24 v0.5.3.1 experimental computation-on-demand memory");

