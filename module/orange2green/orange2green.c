// SPDX-License-Identifier: GPL-2.0-only
/*
 * orange2green - capture reads at the VFS layer and rewrite "orange" to
 * "green" in the userspace buffer before the read() caller sees it.
 *
 * The hook is a kretprobe on vfs_read(). The entry handler remembers the
 * caller's buffer; the return handler inspects the bytes the read produced
 * and, when the literal "orange" is present, shifts the buffer left to
 * replace it with "green" and updates the syscall return count accordingly.
 */

#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/kprobes.h>
#include <linux/sched.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/uaccess.h>

#define REPLACE_FROM "orange"
#define REPLACE_TO   "green"
#define REPLACE_FROM_LEN 6
#define REPLACE_TO_LEN   5
#define MAX_INSPECT      (64U << 10)

/*
 * The Android device has thousands of vfs_read calls from every process.
 * Only touch reads from the target app (comm substring). Empty = all tasks.
 * Default matches "com.chunqiunativecheck" (comm is truncated to 15 chars:
 * "com.chunqiunati"). Override with: insmod ... target_comm=<substr>
 */
static char *target_comm = "chunqiu";
module_param(target_comm, charp, 0644);
MODULE_PARM_DESC(target_comm, "Only rewrite reads from tasks whose comm contains this string");

struct read_ctx {
	char __user *buf;
	size_t count;
};

static struct kretprobe orange2green_krp;

/*
 * copy_from_user()/copy_to_user() call might_sleep(), which is not allowed
 * from a kretprobe handler (preempt disabled). Use the raw uaccess helpers
 * with pagefault_disable() instead -- this never sleeps and never faults.
 */
static unsigned long orange2green_copy_from_user(void *to,
						 const void __user *from,
						 unsigned long n)
{
	unsigned long ret;

	pagefault_disable();
	ret = raw_copy_from_user(to, from, n);
	pagefault_enable();
	return ret;
}

static unsigned long orange2green_copy_to_user(void __user *to,
					       const void *from,
					       unsigned long n)
{
	unsigned long ret;

	pagefault_disable();
	ret = raw_copy_to_user(to, from, n);
	pagefault_enable();
	return ret;
}

static int orange2green_entry(struct kretprobe_instance *ri, struct pt_regs *regs)
{
	struct read_ctx *ctx = (struct read_ctx *)ri->data;

	/* arm64: x0=file, x1=buf, x2=count, x3=pos */
	ctx->buf = (char __user *)regs->regs[1];
	ctx->count = (size_t)regs->regs[2];
	return 0;
}

static int orange2green_ret(struct kretprobe_instance *ri, struct pt_regs *regs)
{
	struct read_ctx *ctx = (struct read_ctx *)ri->data;
	long ret = (long)regs->regs[0];
	char *kbuf;
	size_t i, out;
	bool changed = false;

	if (ret <= 0 || (size_t)ret > MAX_INSPECT || ctx->buf == NULL)
		return 0;
	if (!current->mm)
		return 0;
	if (target_comm[0] != '\0' && strstr(current->comm, target_comm) == NULL)
		return 0;

	kbuf = kmalloc((size_t)ret, GFP_ATOMIC);
	if (!kbuf)
		return 0;
	if (orange2green_copy_from_user(kbuf, ctx->buf, (size_t)ret))
		goto out;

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

	if (changed && orange2green_copy_to_user(ctx->buf, kbuf, out) == 0)
		regs->regs[0] = (unsigned long)out;

out:
	kfree(kbuf);
	return 0;
}

static int __init orange2green_init(void)
{
	int ret;

	memset(&orange2green_krp, 0, sizeof(orange2green_krp));
	orange2green_krp.kp.symbol_name = "vfs_read";
	orange2green_krp.entry_handler = orange2green_entry;
	orange2green_krp.handler = orange2green_ret;
	orange2green_krp.data_size = sizeof(struct read_ctx);
	orange2green_krp.maxactive = 128;

	ret = register_kretprobe(&orange2green_krp);
	if (ret < 0) {
		pr_err("orange2green: register_kretprobe(vfs_read) failed: %d\n", ret);
		return ret;
	}
	pr_info("orange2green: kretprobe on vfs_read installed (maxactive=%d)\n",
		orange2green_krp.maxactive);
	return 0;
}

static void __exit orange2green_exit(void)
{
	unregister_kretprobe(&orange2green_krp);
	pr_info("orange2green: kretprobe removed\n");
}

module_init(orange2green_init);
module_exit(orange2green_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Intercept reads and replace orange with green");
MODULE_AUTHOR("dsh");
