// SPDX-License-Identifier: GPL-2.0-only
/*
 * orange2green v3 - syscall-table read hook.
 *
 * Instead of a kretprobe on the hot vfs_read() path (kretprobe handlers run
 * with preemption disabled and are fragile on Android kernels), replace the
 * sys_call_table[__NR_read] entry with our own wrapper:
 *
 *   ours(regs) -> orig___arm64_sys_read(regs) -> patch returned user buffer
 *
 * Runs in ordinary syscall context, so copy_from_user()/copy_to_user() and
 * kmalloc(GFP_KERNEL) are all safe.
 */

#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/kprobes.h>
#include <linux/slab.h>
#include <linux/sched.h>
#include <linux/string.h>
#include <linux/uaccess.h>
#include <linux/vmalloc.h>
#include <linux/io.h>
#include <asm/unistd.h>
#include <asm/ptrace.h>

#define REPLACE_FROM "orange"
#define REPLACE_TO   "green"
#define REPLACE_FROM_LEN 6
#define REPLACE_TO_LEN   5
#define MAX_INSPECT      (64U << 10)

static char *target_comm = "chunqiu";
module_param(target_comm, charp, 0644);
MODULE_PARM_DESC(target_comm, "Only rewrite reads from tasks whose comm contains this string");

typedef long (*syscall_fn_t)(const struct pt_regs *);
typedef unsigned long (*kallsyms_lookup_name_fn_t)(const char *);

static syscall_fn_t *sys_call_table_ptr;
static syscall_fn_t orig_sys_read;

static unsigned long kallsyms_lookup_name_addr;

static unsigned long lookup_symbol(const char *name)
{
	struct kprobe kp;
	int ret;

	if (kallsyms_lookup_name_addr == 0) {
		memset(&kp, 0, sizeof(kp));
		kp.symbol_name = "kallsyms_lookup_name";
		ret = register_kprobe(&kp);
		if (ret < 0) {
			pr_err("orange2green: kprobe(kallsyms_lookup_name) failed: %d\n", ret);
			return 0;
		}
		kallsyms_lookup_name_addr = (unsigned long)kp.addr;
		unregister_kprobe(&kp);
	}
	return ((kallsyms_lookup_name_fn_t)kallsyms_lookup_name_addr)(name);
}

static long orange2green_sys_read(const struct pt_regs *regs)
{
	unsigned long buf = regs->regs[1];
	long ret = orig_sys_read(regs);
	char *kbuf;
	size_t i, out;
	bool changed = false;

	if (ret <= 0 || (size_t)ret > MAX_INSPECT || buf == 0)
		return ret;
	if (!current->mm)
		return ret;
	if (target_comm[0] != '\0' && strstr(current->comm, target_comm) == NULL)
		return ret;

	kbuf = kmalloc((size_t)ret, GFP_KERNEL);
	if (!kbuf)
		return ret;
	if (copy_from_user(kbuf, (void __user *)buf, (size_t)ret)) {
		kfree(kbuf);
		return ret;
	}

	out = 0;
	for (i = 0; i < (size_t)ret; ) {
		if (i + REPLACE_FROM_LEN <= (size_t)ret &&
		    memcmp(kbuf + i, REPLACE_FROM, REPLACE_FROM_LEN) == 0) {
			memcpy(kbuf + out, REPLACE_TO, REPLACE_TO_LEN);
			out += REPLACE_TO_LEN;
			i += REPLACE_FROM_LEN;
			changed = true;
		} else {
			kbuf[out++] = kbuf[i++];
		}
	}

	if (changed && copy_to_user((void __user *)buf, kbuf, out) == 0)
		ret = (long)out;

	kfree(kbuf);
	return ret;
}

static syscall_fn_t *syscall_slot_alias;

static int __init orange2green_init(void)
{
	unsigned long slot_addr;
	struct page *page;
	void *alias;

	sys_call_table_ptr = (syscall_fn_t *)lookup_symbol("sys_call_table");
	if (!sys_call_table_ptr) {
		pr_err("orange2green: sys_call_table not found\n");
		return -ENOENT;
	}

	slot_addr = (unsigned long)&sys_call_table_ptr[__NR_read];
	page = virt_to_page(__va(virt_to_phys((void *)slot_addr)));
	alias = vmap(&page, 1, VM_MAP, PAGE_KERNEL);
	if (!alias) {
		pr_err("orange2green: vmap of sys_call_table page failed\n");
		return -ENOMEM;
	}
	syscall_slot_alias = (syscall_fn_t *)((char *)alias + (slot_addr & ~PAGE_MASK));
	orig_sys_read = *syscall_slot_alias;
	*syscall_slot_alias = orange2green_sys_read;

	pr_info("orange2green: sys_call_table[__NR_read] hooked (%px -> %px)\n",
		(void *)orig_sys_read, (void *)orange2green_sys_read);
	return 0;
}

static void __exit orange2green_exit(void)
{
	if (syscall_slot_alias) {
		if (*syscall_slot_alias == orange2green_sys_read)
			*syscall_slot_alias = orig_sys_read;
		vunmap((void *)((unsigned long)syscall_slot_alias & PAGE_MASK));
		syscall_slot_alias = NULL;
	}
	pr_info("orange2green: sys_call_table[__NR_read] restored\n");
}

module_init(orange2green_init);
module_exit(orange2green_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Intercept read syscall return buffer and replace orange with green");
MODULE_AUTHOR("dsh");
