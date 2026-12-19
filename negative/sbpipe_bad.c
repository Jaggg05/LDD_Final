// SPDX-License-Identifier: GPL-2.0
/*
 * LDD Final Project - SBPipe
 * Author: Nguyen Truong Giang
 *
 * Character device driver with two independent
 * ring buffers, blocking and non-blocking I/O.
 */
#include <linux/module.h>
#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/fs.h>
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/err.h>
#include <linux/uaccess.h>
#include <linux/errno.h>
#include <linux/version.h>
#include <linux/mutex.h>
#include <linux/wait.h>
#include <linux/poll.h>
#include <linux/slab.h>
#include <linux/mm.h>
#include <linux/moduleparam.h>

#define DEVICE_NAME "sbpipe"
#define NUM_DEVICES 2
#define ATOMIC_WRITE_SIZE 64

static unsigned int capacity = 4096;
module_param(capacity, uint, 0444);
MODULE_PARM_DESC(capacity, "Ring buffer capacity in bytes");

struct sbpipe_device {
    struct cdev cdev;
    dev_t devt;

    /* Ring buffer */
    char *buffer;
    size_t head;
    size_t tail;
    size_t used;

    /* Synchronization */
    struct mutex lock;
    wait_queue_head_t read_queue;
    wait_queue_head_t write_queue;

    /* Open readers and writers */
    unsigned int readers;
    unsigned int writers;
};

static dev_t devt_base;
static struct sbpipe_device sbdevs[NUM_DEVICES];
static struct class *sbclass;

/* Open device */
static int sbpipe_open(struct inode *inode, struct file *filp)
{
    struct sbpipe_device *dev;
    int ret;

    ret = stream_open(inode, filp);
    if (ret)
        return ret;

    dev = container_of(inode->i_cdev,
                       struct sbpipe_device, cdev);

    filp->private_data = dev;

    mutex_lock(&dev->lock);

    if (filp->f_mode & FMODE_READ)
        dev->readers++;

    if (filp->f_mode & FMODE_WRITE)
        WRITE_ONCE(dev->writers, dev->writers + 1);

    mutex_unlock(&dev->lock);

    return 0;
}

/* Close device */
static int sbpipe_release(struct inode *inode,
                          struct file *filp)
{
    struct sbpipe_device *dev = filp->private_data;

    mutex_lock(&dev->lock);

    if (filp->f_mode & FMODE_READ)
        dev->readers--;

    if (filp->f_mode & FMODE_WRITE)
        WRITE_ONCE(dev->writers, dev->writers - 1);

    mutex_unlock(&dev->lock);

    wake_up_interruptible(&dev->read_queue);
    wake_up_interruptible(&dev->write_queue);

    return 0;
}

/* Read from ring buffer */
static ssize_t sbpipe_read(struct file *filp,
                            char __user *buf,
                            size_t count,
                            loff_t *ppos)
{
    struct sbpipe_device *dev = filp->private_data;
    size_t n, first;
    int ret;

    if (count == 0)
        return 0;

    for (;;) {
        if (mutex_lock_interruptible(&dev->lock))
            return -ERESTARTSYS;

        if (dev->used > 0)
            break;

        /* Empty buffer and no writers */
        if (dev->writers == 0) {
            mutex_unlock(&dev->lock);
            return 0;
        }

        /* Non-blocking read */
        if (filp->f_flags & O_NONBLOCK) {
            mutex_unlock(&dev->lock);
            return -EAGAIN;
        }

        /*
         * Negative test:
         * Intentionally hold mutex while waiting.
         * Writer cannot acquire the mutex.
         * Timeout prevents permanent deadlock.
         */
        ret = wait_event_interruptible_timeout(
            dev->read_queue,
            READ_ONCE(dev->used) > 0 ||
            READ_ONCE(dev->writers) == 0,
            4 * HZ
        );

        mutex_unlock(&dev->lock);

        if (ret == 0)
            return -ETIMEDOUT;

        if (ret < 0)
            return -ERESTARTSYS;
    }

    n = min(count, dev->used);
    first = min(n, capacity - dev->tail);

    if (copy_to_user(buf,
                     dev->buffer + dev->tail,
                     first)) {
        mutex_unlock(&dev->lock);
        return -EFAULT;
    }

    /* Wrap around */
    if (n > first) {
        if (copy_to_user(buf + first,
                         dev->buffer,
                         n - first)) {
            mutex_unlock(&dev->lock);
            return -EFAULT;
        }
    }

    dev->tail = (dev->tail + n) % capacity;
    WRITE_ONCE(dev->used, dev->used - n);

    mutex_unlock(&dev->lock);

    wake_up_interruptible(&dev->write_queue);

    return n;
}

/* Write to ring buffer */
static ssize_t sbpipe_write(struct file *filp,
                             const char __user *buf,
                             size_t count,
                             loff_t *ppos)
{
    struct sbpipe_device *dev = filp->private_data;
    size_t n, first, need;
    char local[ATOMIC_WRITE_SIZE];
    char *tmp = local;
    int ret;

    if (count == 0)
        return 0;

    /* Atomic write for requests up to 64 bytes */
    need = count <= ATOMIC_WRITE_SIZE ? count : 1;

    if (need > capacity)
        return -EMSGSIZE;

    for (;;) {
        if (mutex_lock_interruptible(&dev->lock))
            return -ERESTARTSYS;

        if (capacity - dev->used >= need)
            break;

        mutex_unlock(&dev->lock);

        if (filp->f_flags & O_NONBLOCK)
            return -EAGAIN;

        ret = wait_event_interruptible(
            dev->write_queue,
            capacity - READ_ONCE(dev->used) >= need
        );

        if (ret)
            return -ERESTARTSYS;
    }

    n = min(count, capacity - dev->used);

    /* Temporary buffer for safe user copy */
    if (n > sizeof(local)) {
        tmp = kvmalloc(n, GFP_KERNEL);

        if (!tmp) {
            mutex_unlock(&dev->lock);
            return -ENOMEM;
        }
    }

    if (copy_from_user(tmp, buf, n)) {
        if (tmp != local)
            kvfree(tmp);

        mutex_unlock(&dev->lock);
        return -EFAULT;
    }

    first = min(n, capacity - dev->head);

    memcpy(dev->buffer + dev->head,
           tmp, first);

    /* Wrap around */
    if (n > first)
        memcpy(dev->buffer,
               tmp + first,
               n - first);

    if (tmp != local)
        kvfree(tmp);

    dev->head = (dev->head + n) % capacity;
    WRITE_ONCE(dev->used, dev->used + n);

    mutex_unlock(&dev->lock);

    wake_up_interruptible(&dev->read_queue);

    return n;
}

/* Poll support */
static __poll_t sbpipe_poll(struct file *filp,
                            poll_table *wait)
{
    struct sbpipe_device *dev = filp->private_data;
    __poll_t mask = 0;

    poll_wait(filp, &dev->read_queue, wait);
    poll_wait(filp, &dev->write_queue, wait);

    mutex_lock(&dev->lock);

    if (dev->used > 0)
        mask |= EPOLLIN | EPOLLRDNORM;

    if (dev->used < capacity)
        mask |= EPOLLOUT | EPOLLWRNORM;

    if (dev->writers == 0)
        mask |= EPOLLHUP;

    mutex_unlock(&dev->lock);

    return mask;
}

/* File operations */
static const struct file_operations sbpipe_fops = {
    .owner   = THIS_MODULE,
    .open    = sbpipe_open,
    .release = sbpipe_release,
    .read    = sbpipe_read,
    .write   = sbpipe_write,
    .poll    = sbpipe_poll,
};

/* Remove registered devices */
static void sbpipe_remove_devices(int n)
{
    int i;

    for (i = n - 1; i >= 0; i--) {
        device_destroy(sbclass, sbdevs[i].devt);
        cdev_del(&sbdevs[i].cdev);
        kvfree(sbdevs[i].buffer);
    }
}

/* Initialize module */
static int __init sbpipe_init(void)
{
    int ret, i;
    struct device *device;

    if (capacity == 0)
        return -EINVAL;

    ret = alloc_chrdev_region(&devt_base,
                              0,
                              NUM_DEVICES,
                              DEVICE_NAME);

    if (ret < 0)
        return ret;

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 4, 0)
    sbclass = class_create(DEVICE_NAME);
#else
    sbclass = class_create(THIS_MODULE, DEVICE_NAME);
#endif

    if (IS_ERR(sbclass)) {
        ret = PTR_ERR(sbclass);
        goto err_region;
    }

    for (i = 0; i < NUM_DEVICES; i++) {
        struct sbpipe_device *dev = &sbdevs[i];

        dev->devt = MKDEV(MAJOR(devt_base),
                          MINOR(devt_base) + i);

        dev->buffer = kvzalloc(capacity, GFP_KERNEL);

        if (!dev->buffer) {
            ret = -ENOMEM;
            goto err_devices;
        }

        dev->head = 0;
        dev->tail = 0;
        dev->used = 0;
        dev->readers = 0;
        dev->writers = 0;

        mutex_init(&dev->lock);

        init_waitqueue_head(&dev->read_queue);
        init_waitqueue_head(&dev->write_queue);

        cdev_init(&dev->cdev, &sbpipe_fops);
        dev->cdev.owner = THIS_MODULE;

        ret = cdev_add(&dev->cdev, dev->devt, 1);

        if (ret < 0) {
            kvfree(dev->buffer);
            goto err_devices;
        }

        device = device_create(sbclass,
                               NULL,
                               dev->devt,
                               NULL,
                               DEVICE_NAME "%d",
                               i);

        if (IS_ERR(device)) {
            ret = PTR_ERR(device);
            cdev_del(&dev->cdev);
            kvfree(dev->buffer);
            goto err_devices;
        }
    }

    pr_info("sbpipe: registered major=%u, devices=%d, capacity=%u\n",
            MAJOR(devt_base), NUM_DEVICES, capacity);

    return 0;

err_devices:
    sbpipe_remove_devices(i);
    class_destroy(sbclass);

err_region:
    unregister_chrdev_region(devt_base, NUM_DEVICES);
    return ret;
}

/* Exit module */
static void __exit sbpipe_exit(void)
{
    sbpipe_remove_devices(NUM_DEVICES);

    class_destroy(sbclass);

    unregister_chrdev_region(devt_base,
                             NUM_DEVICES);

    pr_info("sbpipe: unregistered\n");
}

module_init(sbpipe_init);
module_exit(sbpipe_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Nguyen Truong Giang");
MODULE_DESCRIPTION("SBPipe - FIFO character device driver");
