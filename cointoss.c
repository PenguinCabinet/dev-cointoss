#include <linux/fs.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/uaccess.h>
#include <linux/wait.h>

/* Native-endian u32 pair: request ID and mode, or result byte (256 on failure). */
struct toss_packet {
	u32 id;
	u32 value;
};

enum toss_state { IDLE, QUEUED, RUNNING, COMPLETE };

static DEFINE_MUTEX(state_lock);
static DEFINE_MUTEX(reader_lock);
static DECLARE_WAIT_QUEUE_HEAD(worker_wait);
static DECLARE_WAIT_QUEUE_HEAD(reader_wait);
static enum toss_state state;
static bool worker_online;
static struct toss_packet request;
static int result;
static struct miscdevice video_device;

static int read_toss_byte(bool video)
{
	int error;

	error = mutex_lock_interruptible(&reader_lock);
	if (error)
		return error;

	mutex_lock(&state_lock);
	if (!worker_online) {
		error = -ENODEV;
		goto unlock;
	}

	request.id++;
	request.value = video;
	WRITE_ONCE(state, QUEUED);
	wake_up_interruptible(&worker_wait);
	mutex_unlock(&state_lock);

	error = wait_event_interruptible(reader_wait, READ_ONCE(state) == COMPLETE);
	mutex_lock(&state_lock);
	if (!error)
		error = result;
	WRITE_ONCE(state, IDLE);
unlock:
	mutex_unlock(&state_lock);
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
		int value = read_toss_byte(video);

		if (value < 0)
			return done ? (ssize_t)done : value;
		if (put_user((unsigned char)value, buffer + done))
			return done ? (ssize_t)done : -EFAULT;
		done++;
	}
	return done;
}

static int worker_open(struct inode *inode, struct file *file)
{
	int error = stream_open(inode, file);

	if (error)
		return error;
	mutex_lock(&state_lock);
	if (worker_online)
		error = -EBUSY;
	else
		worker_online = true;
	mutex_unlock(&state_lock);
	return error;
}

static int worker_release(struct inode *inode, struct file *file)
{
	mutex_lock(&state_lock);
	worker_online = false;
	if (state == QUEUED || state == RUNNING) {
		result = -EPIPE;
		WRITE_ONCE(state, COMPLETE);
		wake_up_interruptible(&reader_wait);
	}
	mutex_unlock(&state_lock);
	return 0;
}

static ssize_t worker_read(struct file *file, char __user *buffer, size_t count,
			   loff_t *offset)
{
	int error;

	if (!count)
		return 0;
	if (count < sizeof(request))
		return -EINVAL;

	for (;;) {
		mutex_lock(&state_lock);
		if (state == QUEUED)
			break;
		mutex_unlock(&state_lock);
		if (file->f_flags & O_NONBLOCK)
			return -EAGAIN;
		error = wait_event_interruptible(worker_wait, READ_ONCE(state) == QUEUED);
		if (error)
			return error;
	}
	if (copy_to_user(buffer, &request, sizeof(request))) {
		error = -EFAULT;
	} else {
		WRITE_ONCE(state, RUNNING);
		error = sizeof(request);
	}
	mutex_unlock(&state_lock);
	return error;
}

static ssize_t worker_write(struct file *file, const char __user *buffer,
			    size_t count, loff_t *offset)
{
	struct toss_packet reply;

	if (count != sizeof(reply))
		return -EINVAL;
	if (copy_from_user(&reply, buffer, sizeof(reply)))
		return -EFAULT;
	if (reply.value > 256)
		return -EINVAL;

	mutex_lock(&state_lock);
	if (state == RUNNING && reply.id == request.id) {
		result = reply.value == 256 ? -EIO : (int)reply.value;
		WRITE_ONCE(state, COMPLETE);
		wake_up_interruptible(&reader_wait);
	}
	mutex_unlock(&state_lock);
	return count;
}

static const struct file_operations toss_fops = {
	.owner = THIS_MODULE,
	.open = stream_open,
	.read = toss_read,
};

static const struct file_operations worker_fops = {
	.owner = THIS_MODULE,
	.open = worker_open,
	.release = worker_release,
	.read = worker_read,
	.write = worker_write,
};

static struct miscdevice toss_device = {
	.minor = MISC_DYNAMIC_MINOR, .name = "cointoss",
	.fops = &toss_fops, .mode = 0444,
};
static struct miscdevice video_device = {
	.minor = MISC_DYNAMIC_MINOR, .name = "cointoss-with-video",
	.fops = &toss_fops, .mode = 0400,
};
static struct miscdevice worker_device = {
	.minor = MISC_DYNAMIC_MINOR, .name = "cointoss-worker",
	.fops = &worker_fops, .mode = 0600,
};

static int __init cointoss_init(void)
{
	int error = misc_register(&worker_device);

	if (error)
		return error;
	error = misc_register(&toss_device);
	if (error)
		goto remove_worker;
	error = misc_register(&video_device);
	if (!error)
		return 0;
	misc_deregister(&toss_device);
remove_worker:
	misc_deregister(&worker_device);
	return error;
}

static void __exit cointoss_exit(void)
{
	misc_deregister(&video_device);
	misc_deregister(&toss_device);
	misc_deregister(&worker_device);
}

module_init(cointoss_init);
module_exit(cointoss_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Coin toss simulation character devices");
