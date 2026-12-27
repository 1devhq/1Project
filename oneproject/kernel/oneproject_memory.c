// SPDX-License-Identifier: GPL-2.0-only
/*
 * Experimental computation-on-demand memory; read-only fixed u64 recipes (ID24 v0.5).
 * No changes to the normal kernel allocators, scheduler, or existing file ABI.
 */
#include <linux/fs.h>
#include <linux/highmem.h>
#include <linux/kref.h>
#include <linux/miscdevice.h>
#include <linux/mm.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include "../include/recipe_v5.h"

struct op_file {
	struct mutex lock;
	struct oneproject_recipe_v5 config;
};

struct op_mapping {
	struct kref ref;
	struct oneproject_recipe_v5 config;
};

static void op_mapping_free(struct kref *ref)
{
	struct op_mapping *m = container_of(ref, struct op_mapping, ref);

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

	kref_put(&m->ref, op_mapping_free);
}

static vm_fault_t op_fault(struct vm_fault *vmf)
{
	struct op_mapping *m = vmf->vma->vm_private_data;
	const __u64 per_page = PAGE_SIZE / sizeof(__u64);
	__u64 pages = DIV_ROUND_UP_ULL(m->config.recipe.count, per_page);
	struct page *page;
	void *data;
	vm_fault_t ret;

	if (vmf->pgoff >= pages)
		return VM_FAULT_SIGBUS;
	page = alloc_page(GFP_KERNEL_ACCOUNT | __GFP_ZERO);
	if (!page)
		return VM_FAULT_OOM;
	data = kmap_local_page(page);
	oneproject_fill_v5(&m->config.recipe, (__u64)vmf->pgoff * per_page,
			   data, per_page, m->config.rounds);
	kunmap_local(data);
	ret = vmf_insert_page(vmf->vma, vmf->address, page);
	put_page(page);
	return ret;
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

static int op_mmap(struct file *file, struct vm_area_struct *vma)
{
	struct op_file *f = file->private_data;
	struct op_mapping *m;
	unsigned long length = (vma->vm_end - vma->vm_start) >> PAGE_SHIFT;
	__u64 pages;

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

	kref_init(&m->ref);
	vm_flags_clear(vma, VM_MAYWRITE | VM_MAYEXEC);
	vm_flags_set(vma, VM_MIXEDMAP | VM_DONTEXPAND | VM_DONTDUMP);
	vma->vm_ops = &op_vm_ops;
	vma->vm_private_data = m;
	return 0;
}

static const struct file_operations op_fops = {
	.owner = THIS_MODULE,
	.open = op_open,
	.release = op_release,
	.unlocked_ioctl = op_ioctl,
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
MODULE_DESCRIPTION("The 1Project ID24 v0.5 experimental computation-on-demand memory");

