#include <linux/fdtable.h>
#include <linux/file.h>
#include <linux/fs.h>
#include <linux/fs_struct.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/sched/signal.h>
#include <linux/shmem_fs.h>
#include <linux/uaccess.h>
#include <linux/umh.h>

extern const unsigned char cointoss_worker_start[], cointoss_worker_end[];

static DEFINE_MUTEX(reader_lock);
static struct file *worker_image;
static struct file *install_root;
static struct miscdevice video_device;

struct toss_request {
	struct file *result;
	char executable[32];
	char root_fd[12];
	char result_fd[12];
};

static int prepare_worker(struct subprocess_info *info, struct cred *cred)
{
	struct toss_request *request = info->data;
	int image_fd, root_fd, result_fd;

	image_fd = get_unused_fd_flags(O_CLOEXEC);
	if (image_fd < 0)
		return image_fd;
	root_fd = get_unused_fd_flags(0);
	if (root_fd < 0) {
		put_unused_fd(image_fd);
		return root_fd;
	}
	result_fd = get_unused_fd_flags(0);
	if (result_fd < 0) {
		put_unused_fd(root_fd);
		put_unused_fd(image_fd);
		return result_fd;
	}

	fd_install(image_fd, get_file(worker_image));
	fd_install(root_fd, get_file(install_root));
	fd_install(result_fd, get_file(request->result));
	snprintf(request->executable, sizeof(request->executable),
		 "/proc/self/fd/%d", image_fd);
	snprintf(request->root_fd, sizeof(request->root_fd), "%d", root_fd);
	snprintf(request->result_fd, sizeof(request->result_fd), "%d", result_fd);
	return 0;
}

static int read_toss_byte(bool video)
{
	struct toss_request request = { .executable = "/proc/self/fd/0" };
	char *argv[] = { "cointoss-worker", video ? "1" : "0",
			 request.root_fd, request.result_fd, NULL };
	char *envp[] = { "PATH=/usr/bin:/bin", "LANG=C", NULL };
	struct subprocess_info *helper;
	loff_t offset = 0;
	unsigned char byte;
	int error;

	error = mutex_lock_interruptible(&reader_lock);
	if (error)
		return error;

	request.result = shmem_file_setup("cointoss-result", 0, 0);
	if (IS_ERR(request.result)) {
		error = PTR_ERR(request.result);
		goto unlock;
	}
	helper = call_usermodehelper_setup(request.executable, argv, envp, GFP_KERNEL,
					  prepare_worker, NULL, &request);
	if (!helper) {
		error = -ENOMEM;
		goto close_result;
	}

	/* The helper owns the request until it exits; it never runs between reads. */
	error = call_usermodehelper_exec(helper, UMH_WAIT_PROC);
	if (!error) {
		ssize_t length = kernel_read(request.result, &byte, sizeof(byte), &offset);

		error = length == sizeof(byte) ? byte : length < 0 ? (int)length : -EIO;
	} else if (error > 0) {
		error = -EIO;
	}

close_result:
	fput(request.result);
unlock:
	mutex_unlock(&reader_lock);
	return error;
}

static ssize_t toss_read(struct file *file, char __user *buffer, size_t count,
			 loff_t *offset)
{
	bool video = file->private_data == &video_device;
	size_t done = 0;

	if (count && (file->f_flags & O_NONBLOCK))
		return -EAGAIN;

	while (done < count) {
		int value;

		if (signal_pending(current))
			return done ? (ssize_t)done : -ERESTARTSYS;
		value = read_toss_byte(video);
		if (value < 0)
			return done ? (ssize_t)done : value;
		if (put_user((unsigned char)value, buffer + done))
			return done ? (ssize_t)done : -EFAULT;
		done++;
	}
	return done;
}

static const struct file_operations toss_fops = {
	.owner = THIS_MODULE,
	.open = stream_open,
	.read = toss_read,
};

static struct miscdevice toss_device = {
	.minor = MISC_DYNAMIC_MINOR, .name = "cointoss",
	.fops = &toss_fops, .mode = 0444,
};

static struct miscdevice video_device = {
	.minor = MISC_DYNAMIC_MINOR, .name = "cointoss-with-video",
	.fops = &toss_fops, .mode = 0400,
};

static int __init load_worker_image(void)
{
	struct file *writable;
	loff_t offset = 0;
	ssize_t length;
	size_t size = cointoss_worker_end - cointoss_worker_start;

	writable = shmem_file_setup("cointoss-worker", 0, 0);
	if (IS_ERR(writable))
		return PTR_ERR(writable);
	length = kernel_write(writable, cointoss_worker_start, size, &offset);
	if (length == size)
		worker_image = dentry_open(&writable->f_path, O_RDONLY, current_cred());
	fput(writable);

	if (length < 0)
		return length;
	if (length != size)
		return -EIO;
	return PTR_ERR_OR_ZERO(worker_image);
}

static int __init cointoss_init(void)
{
	struct path root;
	int error = load_worker_image();

	if (error)
		return error;

	/* The loader's filesystem is the destination for the optional video logs. */
	get_fs_root(current->fs, &root);
	install_root = dentry_open(&root, O_PATH | O_DIRECTORY, current_cred());
	path_put(&root);
	if (IS_ERR(install_root)) {
		error = PTR_ERR(install_root);
		goto close_worker;
	}

	error = misc_register(&toss_device);
	if (error)
		goto close_root;
	error = misc_register(&video_device);
	if (!error)
		return 0;
	misc_deregister(&toss_device);
close_root:
	fput(install_root);
close_worker:
	fput(worker_image);
	return error;
}

static void __exit cointoss_exit(void)
{
	misc_deregister(&video_device);
	misc_deregister(&toss_device);
	fput(install_root);
	fput(worker_image);
}

module_init(cointoss_init);
module_exit(cointoss_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Coin toss devices with an embedded on-demand physics worker");
