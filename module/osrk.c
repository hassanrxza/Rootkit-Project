// SPDX-License-Identifier: GPL-2.0
/* Controlled enumeration demonstration for a disposable teaching VM. */
#include <linux/capability.h>
#include <linux/ctype.h>
#include <linux/dcache.h>
#include <linux/file.h>
#include <linux/ftrace.h>
#include <linux/fs.h>
#include <linux/kprobes.h>
#include <linux/mm.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/namei.h>
#include <linux/pid.h>
#include <linux/proc_fs.h>
#include <linux/rcupdate.h>
#include <linux/sched.h>
#include <linux/seq_file.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <generated/utsrelease.h>

#define OSRK_MAX_TARGETS 32
#define OSRK_MAX_COMMAND 320
#define OSRK_MAX_READ (1024U * 1024U)
#define OSRK_MAX_SKIP 64

struct osrk_dirent64 {
	u64 ino;
	s64 off;
	unsigned short reclen;
	unsigned char type;
	char name[];
};

struct osrk_pid_target {
	int number;
	struct pid *identity;
};

struct osrk_file_target {
	char name[NAME_MAX + 1];
	struct path path;
	unsigned long ino;
};

static char *lab_dir;
module_param(lab_dir, charp, 0400);
MODULE_PARM_DESC(lab_dir, "Absolute path to the dedicated test directory");

static DEFINE_MUTEX(state_lock);
static struct osrk_pid_target pid_targets[OSRK_MAX_TARGETS];
static struct osrk_file_target file_targets[OSRK_MAX_TARGETS];
static struct path proc_root;
static struct path lab_root;
static struct proc_dir_entry *control_entry;
static atomic64_t hidden_entries = ATOMIC64_INIT(0);
static atomic64_t changes = ATOMIC64_INIT(0);
static atomic_t last_error = ATOMIC_INIT(0);
static bool enabled;
static bool stopping;
static unsigned long getdents64_ip;
static asmlinkage long (*original_getdents64)(const struct pt_regs *);

static bool target_process(const char *name)
{
	int number, i;
	bool found = false;

	if (kstrtoint(name, 10, &number) || number <= 0)
		return false;

	mutex_lock(&state_lock);
	for (i = 0; i < OSRK_MAX_TARGETS; i++) {
		if (pid_targets[i].identity && pid_targets[i].number == number) {
			/* The pointer check prevents a reused numeric PID matching. */
			rcu_read_lock();
			found = find_vpid(number) == pid_targets[i].identity &&
				pid_task(pid_targets[i].identity, PIDTYPE_PID);
			rcu_read_unlock();
			break;
		}
	}
	mutex_unlock(&state_lock);
	return found;
}

static bool target_file(const char *name, u64 ino)
{
	int i;
	bool found = false;

	mutex_lock(&state_lock);
	for (i = 0; i < OSRK_MAX_TARGETS; i++) {
		if (file_targets[i].path.dentry &&
		    file_targets[i].ino == ino &&
		    !strcmp(file_targets[i].name, name)) {
			found = true;
			break;
		}
	}
	mutex_unlock(&state_lock);
	return found;
}

enum osrk_view { OSRK_OTHER, OSRK_PROC, OSRK_LAB };

static enum osrk_view view_for_fd(int fd)
{
	struct file *file;
	enum osrk_view view = OSRK_OTHER;

	file = fget(fd);
	if (!file)
		return view;
	if (file->f_path.mnt == proc_root.mnt &&
	    file_inode(file) == d_inode(proc_root.dentry))
		view = OSRK_PROC;
	else if (file->f_path.mnt == lab_root.mnt &&
		 file_inode(file) == d_inode(lab_root.dentry))
		view = OSRK_LAB;
	fput(file);
	return view;
}

static long filter_dirents(char *buf, long length, enum osrk_view view)
{
	long at = 0;

	while (at < length) {
		struct osrk_dirent64 *entry = (void *)(buf + at);
		const size_t minlen = offsetof(struct osrk_dirent64, name) + 1;
		unsigned short reclen;
		bool hide;

		if (length - at < minlen || entry->reclen < minlen ||
		    entry->reclen > length - at ||
		    !memchr(entry->name, '\0', entry->reclen -
				      offsetof(struct osrk_dirent64, name)))
			return -EIO;
		reclen = entry->reclen;
		hide = view == OSRK_PROC ? target_process(entry->name) :
			target_file(entry->name, entry->ino);
		if (hide) {
			memmove(buf + at, buf + at + reclen,
				length - at - reclen);
			length -= reclen;
			atomic64_inc(&hidden_entries);
		} else {
			at += reclen;
		}
	}
	return length;
}

static asmlinkage long hooked_getdents64(const struct pt_regs *regs)
{
	char __user *user_buf = (char __user *)regs->si;
	unsigned int count = (unsigned int)regs->dx;
	enum osrk_view view;
	char *buf = NULL;
	long result, filtered;
	int tries;

	view = view_for_fd((int)regs->di);
	if (view == OSRK_OTHER) {
		result = original_getdents64(regs);
		goto out;
	}
	if (count > OSRK_MAX_READ) {
		result = -E2BIG;
		goto out;
	}
	buf = kvmalloc(count ? count : 1, GFP_KERNEL);
	if (!buf) {
		result = -ENOMEM;
		goto out;
	}
	for (tries = 0; tries < OSRK_MAX_SKIP; tries++) {
		result = original_getdents64(regs);
		if (result <= 0)
			goto out;
		if (result > count || copy_from_user(buf, user_buf, result)) {
			result = -EFAULT;
			goto out;
		}
		filtered = filter_dirents(buf, result, view);
		if (filtered < 0) {
			result = filtered;
			goto out;
		}
		if (copy_to_user(user_buf, buf, filtered) ||
		    clear_user(user_buf + filtered, result - filtered)) {
			result = -EFAULT;
			goto out;
		}
		if (filtered) {
			result = filtered;
			goto out;
		}
	}
	result = -EAGAIN;
out:
	kvfree(buf);
	module_put(THIS_MODULE);
	return result;
}

static void notrace getdents64_callback(unsigned long ip, unsigned long parent_ip,
					struct ftrace_ops *ops,
					struct ftrace_regs *fregs)
{
	(void)ip;
	(void)ops;
	if (!READ_ONCE(enabled) || READ_ONCE(stopping) ||
	    within_module(parent_ip, THIS_MODULE))
		return;
	if (!try_module_get(THIS_MODULE))
		return;
	ftrace_regs_set_instruction_pointer(fregs, (unsigned long)hooked_getdents64);
}

static struct ftrace_ops getdents64_ops = {
	.func = getdents64_callback,
	.flags = FTRACE_OPS_FL_SAVE_REGS | FTRACE_OPS_FL_IPMODIFY,
};

static void clear_targets(void)
{
	int i;

	for (i = 0; i < OSRK_MAX_TARGETS; i++) {
		if (pid_targets[i].identity) {
			put_pid(pid_targets[i].identity);
			pid_targets[i].identity = NULL;
			pid_targets[i].number = 0;
		}
		if (file_targets[i].path.dentry) {
			path_put(&file_targets[i].path);
			memset(&file_targets[i], 0, sizeof(file_targets[i]));
		}
	}
}

static int edit_pid(bool add, const char *text)
{
	struct pid *identity = NULL;
	struct task_struct *task;
	char comm[TASK_COMM_LEN];
	int number, i, free_slot = -1;
	int error = -ENOENT;
	bool alive;

	if (kstrtoint(text, 10, &number) || number <= 0)
		return -EINVAL;
	if (add) {
		identity = find_get_pid(number);
		if (!identity)
			return -ESRCH;
		rcu_read_lock();
		task = pid_task(identity, PIDTYPE_PID);
		alive = task != NULL;
		if (task)
			get_task_comm(comm, task);
		rcu_read_unlock();
		if (!alive) {
			put_pid(identity);
			return -ESRCH;
		}
		if (strcmp(comm, "osrk_workload")) {
			put_pid(identity);
			return -EPERM;
		}
	}
	mutex_lock(&state_lock);
	for (i = 0; i < OSRK_MAX_TARGETS; i++) {
		if (!pid_targets[i].identity && free_slot < 0)
			free_slot = i;
		if (pid_targets[i].identity && pid_targets[i].number == number) {
			if (add) {
				error = -EEXIST;
			} else {
				put_pid(pid_targets[i].identity);
				pid_targets[i].identity = NULL;
				pid_targets[i].number = 0;
				error = 0;
			}
			goto unlock;
		}
	}
	if (add) {
		if (free_slot < 0) {
			error = -ENOSPC;
		} else {
			pid_targets[free_slot].identity = identity;
			pid_targets[free_slot].number = number;
			identity = NULL;
			error = 0;
		}
	}
unlock:
	if (!error)
		atomic64_inc(&changes);
	mutex_unlock(&state_lock);
	if (identity)
		put_pid(identity);
	return error;
}

static int edit_file(bool add, const char *name)
{
	struct path path = { };
	char *full_path;
	int i, free_slot = -1, error = -ENOENT;

	if (!*name || strlen(name) > NAME_MAX || strchr(name, '/') ||
	    !strcmp(name, ".") || !strcmp(name, ".."))
		return -EINVAL;
	if (add) {
		full_path = kasprintf(GFP_KERNEL, "%s/%s", lab_dir, name);
		if (!full_path)
			return -ENOMEM;
		error = kern_path(full_path, 0, &path);
		kfree(full_path);
		if (error)
			return error;
		if (!S_ISREG(d_inode(path.dentry)->i_mode) ||
		    path.dentry->d_parent != lab_root.dentry ||
		    path.mnt != lab_root.mnt) {
			path_put(&path);
			return -EINVAL;
		}
	}
	mutex_lock(&state_lock);
	for (i = 0; i < OSRK_MAX_TARGETS; i++) {
		if (!file_targets[i].path.dentry && free_slot < 0)
			free_slot = i;
		if (file_targets[i].path.dentry &&
		    !strcmp(file_targets[i].name, name)) {
			if (add) {
				error = -EEXIST;
			} else {
				path_put(&file_targets[i].path);
				memset(&file_targets[i], 0, sizeof(file_targets[i]));
				error = 0;
			}
			goto unlock;
		}
	}
	if (add) {
		if (free_slot < 0) {
			error = -ENOSPC;
		} else {
			strscpy(file_targets[free_slot].name, name,
				sizeof(file_targets[free_slot].name));
			file_targets[free_slot].ino = d_inode(path.dentry)->i_ino;
			file_targets[free_slot].path = path;
			path.dentry = NULL;
			error = 0;
		}
	}
unlock:
	if (!error)
		atomic64_inc(&changes);
	mutex_unlock(&state_lock);
	if (path.dentry)
		path_put(&path);
	return error;
}

static char *next_token(char **cursor)
{
	char *start;

	while (**cursor && isspace(**cursor))
		(*cursor)++;
	if (!**cursor)
		return NULL;
	start = *cursor;
	while (**cursor && !isspace(**cursor))
		(*cursor)++;
	if (**cursor)
		*(*cursor)++ = '\0';
	return start;
}

static int control_command(char *command)
{
	char *cursor = command;
	char *verb = next_token(&cursor);
	char *object = next_token(&cursor);
	char *value = next_token(&cursor);
	bool add;
	int error;

	if (!verb)
		return -EINVAL;
	if (!strcmp(verb, "enable") || !strcmp(verb, "disable") ||
	    !strcmp(verb, "reset")) {
		if (object)
			return -EINVAL;
		mutex_lock(&state_lock);
		if (!strcmp(verb, "enable") && READ_ONCE(enabled)) {
			mutex_unlock(&state_lock);
			return -EALREADY;
		}
		if (!strcmp(verb, "disable") && !READ_ONCE(enabled)) {
			mutex_unlock(&state_lock);
			return -EALREADY;
		}
		WRITE_ONCE(enabled, !strcmp(verb, "enable"));
		if (!strcmp(verb, "reset"))
			clear_targets();
		atomic64_inc(&changes);
		mutex_unlock(&state_lock);
		return 0;
	}
	if (!object || !value || next_token(&cursor) ||
	    (strcmp(verb, "add") && strcmp(verb, "del")))
		return -EINVAL;
	add = !strcmp(verb, "add");
	if (!strcmp(object, "pid"))
		error = edit_pid(add, value);
	else if (!strcmp(object, "file"))
		error = edit_file(add, value);
	else
		error = -EINVAL;
	return error;
}

static ssize_t control_write(struct file *file, const char __user *user,
			     size_t length, loff_t *offset)
{
	char command[OSRK_MAX_COMMAND + 1];
	int error;

	(void)file;
	(void)offset;
	if (!capable(CAP_SYS_ADMIN))
		return -EPERM;
	if (!length || length > OSRK_MAX_COMMAND) {
		atomic_set(&last_error, -EMSGSIZE);
		return -EMSGSIZE;
	}
	if (copy_from_user(command, user, length)) {
		atomic_set(&last_error, -EFAULT);
		return -EFAULT;
	}
	if (memchr(command, '\0', length)) {
		atomic_set(&last_error, -EINVAL);
		return -EINVAL;
	}
	command[length] = '\0';
	error = control_command(command);
	atomic_set(&last_error, error);
	return error ? error : length;
}

static int control_show(struct seq_file *seq, void *unused)
{
	int i;

	(void)unused;
	mutex_lock(&state_lock);
	seq_printf(seq, "kernel=%s\nenabled=%u\nlab_dir=%s\nchanges=%lld\nhidden_entries=%lld\nlast_error=%d\n",
		UTS_RELEASE, READ_ONCE(enabled), lab_dir,
		atomic64_read(&changes), atomic64_read(&hidden_entries),
		atomic_read(&last_error));
	for (i = 0; i < OSRK_MAX_TARGETS; i++) {
		if (pid_targets[i].identity)
			seq_printf(seq, "pid=%d\n", pid_targets[i].number);
		if (file_targets[i].path.dentry)
			seq_printf(seq, "file=%s\n", file_targets[i].name);
	}
	mutex_unlock(&state_lock);
	return 0;
}

static int control_open(struct inode *inode, struct file *file)
{
	if (!capable(CAP_SYS_ADMIN))
		return -EPERM;
	return single_open(file, control_show, NULL);
}

static const struct proc_ops control_ops = {
	.proc_open = control_open,
	.proc_read = seq_read,
	.proc_lseek = seq_lseek,
	.proc_release = single_release,
	.proc_write = control_write,
};

static int __init osrk_init(void)
{
	struct kprobe probe = { .symbol_name = "__x64_sys_getdents64" };
	int error;

	if (!lab_dir || lab_dir[0] != '/')
		return -EINVAL;
	error = kern_path("/proc", LOOKUP_FOLLOW, &proc_root);
	if (error)
		return error;
	error = kern_path(lab_dir, LOOKUP_FOLLOW, &lab_root);
	if (error)
		goto put_proc;
	if (!S_ISDIR(d_inode(lab_root.dentry)->i_mode)) {
		error = -ENOTDIR;
		goto put_lab;
	}
	control_entry = proc_create("osrk_ctl", 0600, NULL, &control_ops);
	if (!control_entry) {
		error = -ENOMEM;
		goto put_lab;
	}
	error = register_kprobe(&probe);
	if (error)
		goto remove_proc;
	getdents64_ip = (unsigned long)probe.addr;
	unregister_kprobe(&probe);
	original_getdents64 = (void *)getdents64_ip;
	error = ftrace_set_filter_ip(&getdents64_ops, getdents64_ip, 0, 0);
	if (error)
		goto remove_proc;
	error = register_ftrace_function(&getdents64_ops);
	if (error)
		goto clear_filter;
	pr_info("osrk: ready on %s; lab=%s\n", UTS_RELEASE, lab_dir);
	return 0;
clear_filter:
	ftrace_set_filter_ip(&getdents64_ops, getdents64_ip, 1, 0);
remove_proc:
	proc_remove(control_entry);
put_lab:
	path_put(&lab_root);
put_proc:
	path_put(&proc_root);
	return error;
}

static void __exit osrk_exit(void)
{
	WRITE_ONCE(stopping, true);
	WRITE_ONCE(enabled, false);
	unregister_ftrace_function(&getdents64_ops);
	ftrace_set_filter_ip(&getdents64_ops, getdents64_ip, 1, 0);
	proc_remove(control_entry);
	mutex_lock(&state_lock);
	clear_targets();
	mutex_unlock(&state_lock);
	path_put(&lab_root);
	path_put(&proc_root);
	pr_info("osrk: unloaded\n");
}

module_init(osrk_init);
module_exit(osrk_exit);
MODULE_LICENSE("GPL");
MODULE_AUTHOR("CS2006 Operating Systems project");
MODULE_DESCRIPTION("Reversible, lab-scoped enumeration demonstration");
MODULE_INFO(project_ids, "24K-2034,24K-2000,24K-2039");
