#include <linux/fdtable.h>
#include <linux/file.h>
#include <linux/fs.h>
#include <linux/fs_struct.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/net.h>
#include <linux/sched/signal.h>
#include <linux/semaphore.h>
#include <linux/shmem_fs.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/umh.h>
#include <net/net_namespace.h>

#include "worker_protocol.h"

extern const unsigned char cointoss_worker_start[], cointoss_worker_end[];
extern const unsigned char cointoss_launcher_start[], cointoss_launcher_end[];

/* Readable by unprivileged users; limit how many open files may hold helpers. */
static DEFINE_SEMAPHORE(worker_slots, 32);
static struct file *launcher_image;
static struct file *worker_image;
static struct file *install_root;
static struct miscdevice video_device;

struct toss_request {
	struct file *channel;
	char executable[32];
	char root_fd[12];
	char worker_fd[12];
	char channel_fd[12];
};

struct toss_reader {
	struct mutex lock;
	struct socket *channel;
	bool video;
	bool awaiting_reply;
	bool disconnected;
};

static int prepare_worker(struct subprocess_info *info, struct cred *cred)
{
	struct toss_request *request = info->data;
	struct file *files[] = { launcher_image, install_root, worker_image, request->channel };
	int fd[ARRAY_SIZE(files)];
	size_t i;

	for (i = 0; i < ARRAY_SIZE(files); i++) {
		fd[i] = get_unused_fd_flags(i == 0 ? O_CLOEXEC : 0);
		if (fd[i] < 0) {
			int error = fd[i];

			while (i)
				put_unused_fd(fd[--i]);
			return error;
		}
	}
	for (i = 0; i < ARRAY_SIZE(files); i++)
		fd_install(fd[i], get_file(files[i]));

	snprintf(request->executable, sizeof(request->executable),
		 "/proc/self/fd/%d", fd[0]);
	snprintf(request->root_fd, sizeof(request->root_fd), "%d", fd[1]);
	snprintf(request->worker_fd, sizeof(request->worker_fd), "%d", fd[2]);
	snprintf(request->channel_fd, sizeof(request->channel_fd), "%d", fd[3]);
	return 0;
}

static int start_worker(struct toss_reader *reader)
{
	struct toss_request request = { .executable = "/proc/self/fd/0" };
	char *argv[] = { "cointoss-launcher", reader->video ? "1" : "0",
			 request.root_fd, request.worker_fd, request.channel_fd, NULL };
	char *envp[] = { "PATH=/usr/bin:/bin", "LANG=C", NULL };
	struct subprocess_info *helper;
	struct socket *local, *peer;
	int error;

	if (down_trylock(&worker_slots))
		return -EBUSY;
	error = sock_create_kern(&init_net, AF_UNIX, SOCK_SEQPACKET, 0, &local);
	if (error)
		goto release_slot;
	error = sock_create_kern(&init_net, AF_UNIX, SOCK_SEQPACKET, 0, &peer);
	if (error)
		goto close_local;
	error = local->ops->socketpair(local, peer);
	if (error) {
		sock_release(peer);
		goto close_local;
	}
	request.channel = sock_alloc_file(peer, 0, NULL);
	if (IS_ERR(request.channel)) {
		error = PTR_ERR(request.channel);
		goto close_local;
	}
	helper = call_usermodehelper_setup(request.executable, argv, envp, GFP_KERNEL,
					  prepare_worker, NULL, &request);
	error = helper ? call_usermodehelper_exec(helper, UMH_WAIT_EXEC) : -ENOMEM;
	/* Close the peer before receiving, even if the worker already exited. */
	__fput_sync(request.channel);
	if (!error) {
		reader->channel = local;
		return 0;
	}

close_local:
	sock_release(local);
release_slot:
	up(&worker_slots);
	return error;
}

static int read_toss_byte(struct toss_reader *reader)
{
	unsigned char request = COINTOSS_REQUEST;
	struct cointoss_reply reply;
	struct msghdr message = { .msg_flags = MSG_NOSIGNAL };
	struct kvec vector;
	int length;

	if (!reader->awaiting_reply) {
		vector = (struct kvec){ .iov_base = &request, .iov_len = sizeof(request) };
		length = kernel_sendmsg(reader->channel, &message, &vector, 1, sizeof(request));
		if (length == -ERESTARTSYS || length == -EINTR)
			return length;
		if (length != sizeof(request))
			goto disconnected;
		reader->awaiting_reply = true;
	}

	/* A signal can interrupt read without canceling the submitted request. */
	message = (struct msghdr){};
	vector = (struct kvec){ .iov_base = &reply, .iov_len = sizeof(reply) };
	length = kernel_recvmsg(reader->channel, &message, &vector, 1, sizeof(reply), 0);
	if (length == -ERESTARTSYS || length == -EINTR)
		return length;
	reader->awaiting_reply = false;
	if (length != sizeof(reply) || (message.msg_flags & MSG_TRUNC))
		goto disconnected;
	if (reply.status == COINTOSS_OK)
		return reply.value;
	if (reply.status == COINTOSS_FAILED)
		return -EIO;

disconnected:
	sock_release(reader->channel);
	reader->channel = NULL;
	reader->disconnected = true;
	up(&worker_slots);
	return -EIO;
}

static int toss_open(struct inode *inode, struct file *file)
{
	struct toss_reader *reader = kzalloc(sizeof(*reader), GFP_KERNEL);
	int error;

	if (!reader)
		return -ENOMEM;
	error = stream_open(inode, file);
	if (error) {
		kfree(reader);
		return error;
	}
	reader->video = file->private_data == &video_device;
	mutex_init(&reader->lock);
	file->private_data = reader;
	return 0;
}

static int toss_release(struct inode *inode, struct file *file)
{
	struct toss_reader *reader = file->private_data;

	if (reader->channel) {
		sock_release(reader->channel);
		up(&worker_slots);
	}
	kfree(reader);
	return 0;
}

static int ensure_worker(struct toss_reader *reader)
{
	int error;

	if (reader->disconnected)
		return -EIO;
	if (reader->channel)
		return 0;
	error = start_worker(reader);
	/* A busy reader may retry when another file closes. */
	if (error && error != -EBUSY)
		reader->disconnected = true;
	return error;
}

static ssize_t toss_read(struct file *file, char __user *buffer, size_t count,
			 loff_t *offset)
{
	struct toss_reader *reader = file->private_data;
	size_t done = 0;
	int error;

	if (!count)
		return 0;
	if (file->f_flags & O_NONBLOCK)
		return -EAGAIN;

	error = mutex_lock_interruptible(&reader->lock);
	if (error)
		return error;
	error = ensure_worker(reader);
	if (error)
		goto unlock;

	while (done < count) {
		int value;

		if (signal_pending(current)) {
			error = -ERESTARTSYS;
			break;
		}
		value = read_toss_byte(reader);
		if (value < 0) {
			error = value;
			break;
		}
		if (put_user((unsigned char)value, buffer + done)) {
			error = -EFAULT;
			break;
		}
		done++;
	}
unlock:
	mutex_unlock(&reader->lock);
	return done ? (ssize_t)done : error;
}

static const struct file_operations toss_fops = {
	.owner = THIS_MODULE,
	.open = toss_open,
	.release = toss_release,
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

static struct file *__init load_image(const char *name, const unsigned char *image,
				      size_t size)
{
	struct file *writable, *executable;
	loff_t offset = 0;
	ssize_t length;
	writable = shmem_file_setup(name, 0, 0);
	if (IS_ERR(writable))
		return writable;
	length = kernel_write(writable, image, size, &offset);
	if (length == size)
		executable = dentry_open(&writable->f_path, O_RDONLY, current_cred());
	else
		executable = ERR_PTR(length < 0 ? length : -EIO);
	__fput_sync(writable);
	return executable;
}

static int __init cointoss_init(void)
{
	struct path root;
	int error;

	launcher_image = load_image("cointoss-launcher", cointoss_launcher_start,
				    cointoss_launcher_end - cointoss_launcher_start);
	if (IS_ERR(launcher_image))
		return PTR_ERR(launcher_image);
	worker_image = load_image("cointoss-worker", cointoss_worker_start,
				  cointoss_worker_end - cointoss_worker_start);
	if (IS_ERR(worker_image)) {
		error = PTR_ERR(worker_image);
		goto close_launcher;
	}

	/* Resolve shared libraries and video logs in the loader's filesystem. */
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
close_launcher:
	fput(launcher_image);
	return error;
}

static void __exit cointoss_exit(void)
{
	misc_deregister(&video_device);
	misc_deregister(&toss_device);
	fput(install_root);
	fput(worker_image);
	fput(launcher_image);
}

module_init(cointoss_init);
module_exit(cointoss_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Coin toss devices with an embedded on-demand physics worker");
