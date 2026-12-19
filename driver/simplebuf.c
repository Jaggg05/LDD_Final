// SPDX-License-Identifier: GPL-2.0
/*
 * Bai 5.3 - Hai thiet bi voi bo dem doc lap.
 *   Moi thiet bi la mot struct simplebuf_device rieng (cdev, dev_t,
 *   buffer[128], data_size). Ca hai cdev dung chung bang simplebuf_fops;
 *   open() tim dung thiet bi tu inode->i_cdev bang container_of().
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

#define DEVICE_NAME "simplebuf"
#define NUM_DEVICES 2
#define BUFFER_SIZE 128

struct simplebuf_device {
    struct cdev cdev;
    dev_t devt;
    char buffer[BUFFER_SIZE];
    size_t data_size;
};

static dev_t devt_base;                      /* (major, 0) */
static struct simplebuf_device sbdevs[NUM_DEVICES];
static struct class *sbclass;

static int simplebuf_open(struct inode *inode, struct file *filp)
{
    struct simplebuf_device *dev;

    dev = container_of(inode->i_cdev, struct simplebuf_device, cdev);
    filp->private_data = dev;
    pr_info("simplebuf: opened minor=%u, data_size=%zu\n",
            MINOR(dev->devt), dev->data_size);
    return 0;
}

static int simplebuf_release(struct inode *inode, struct file *filp)
{
    pr_info("simplebuf: released minor=%u\n", iminor(inode));
    return 0;
}

static ssize_t simplebuf_read(struct file *filp, char __user *buf,
                              size_t count, loff_t *ppos)
{
    struct simplebuf_device *dev = filp->private_data;
    size_t available, not_copied, copied;

    if (count == 0)
        return 0;
    if (*ppos < 0 || *ppos > (loff_t)BUFFER_SIZE)
        return -EINVAL;
    if (*ppos >= (loff_t)dev->data_size)
        return 0; /* EOF */

    available = dev->data_size - (size_t)*ppos;
    if (count > available)
        count = available;

    not_copied = copy_to_user(buf, dev->buffer + (size_t)*ppos, count);
    copied = count - not_copied;
    if (copied == 0)
        return -EFAULT;

    *ppos += copied;
    return copied;
}

static ssize_t simplebuf_write(struct file *filp, const char __user *buf,
                               size_t count, loff_t *ppos)
{
    struct simplebuf_device *dev = filp->private_data;
    size_t available, not_copied, copied;

    if (count == 0)
        return 0;
    if (*ppos < 0 || *ppos > (loff_t)BUFFER_SIZE)
        return -EINVAL;
    if (*ppos == (loff_t)BUFFER_SIZE)
        return -ENOSPC;

    available = BUFFER_SIZE - (size_t)*ppos;
    if (count > available)
        count = available;

    not_copied = copy_from_user(dev->buffer + (size_t)*ppos, buf, count);
    copied = count - not_copied;
    if (copied == 0)
        return -EFAULT;

    *ppos += copied;
    if (*ppos > (loff_t)dev->data_size)
        dev->data_size = (size_t)*ppos;
    return copied;
}

static loff_t simplebuf_llseek(struct file *filp,
                               loff_t offset, int whence)
{
    struct simplebuf_device *dev = filp->private_data;
    loff_t base, new_pos;

    switch (whence) {
    case SEEK_SET:
        base = 0;
        break;
    case SEEK_CUR:
        base = filp->f_pos;
        break;
    case SEEK_END:
        base = (loff_t)dev->data_size;
        break;
    default:
        return -EINVAL;
    }

    if (offset < -base || offset > (loff_t)dev->data_size - base)
        return -EINVAL;

    new_pos = base + offset;
    filp->f_pos = new_pos;
    return new_pos;
}

static const struct file_operations simplebuf_fops = {
    .owner   = THIS_MODULE,
    .open    = simplebuf_open,
    .release = simplebuf_release,
    .read    = simplebuf_read,
    .write   = simplebuf_write,
    .llseek = simplebuf_llseek,
};

/* Go bo n thiet bi dau tien (dung khi loi va khi go module) */
static void simplebuf_remove_devices(int n)
{
    int i;

    for (i = n - 1; i >= 0; i--) {
        device_destroy(sbclass, sbdevs[i].devt);
        cdev_del(&sbdevs[i].cdev);
    }
}

static int __init simplebuf_init(void)
{
    struct device *dev;
    int ret, i;

    ret = alloc_chrdev_region(&devt_base, 0, NUM_DEVICES, DEVICE_NAME);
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
        struct simplebuf_device *sb = &sbdevs[i];

        sb->devt = MKDEV(MAJOR(devt_base), MINOR(devt_base) + i);
        sb->data_size = 0;

        /* Moi thiet bi mot cdev rieng, cung tro toi simplebuf_fops */
        cdev_init(&sb->cdev, &simplebuf_fops);
        sb->cdev.owner = THIS_MODULE;
        ret = cdev_add(&sb->cdev, sb->devt, 1);
        if (ret < 0)
            goto err_devices;

        dev = device_create(sbclass, NULL, sb->devt, NULL, DEVICE_NAME "%d", i);
        if (IS_ERR(dev)) {
            ret = PTR_ERR(dev);
            cdev_del(&sb->cdev);
            goto err_devices;
        }
    }

    pr_info("simplebuf: registered simplebuf0..simplebuf1 (major=%u, minor=%u..%u)\n",
            MAJOR(devt_base), MINOR(devt_base), MINOR(devt_base) + NUM_DEVICES - 1);
    return 0;

err_devices:
    simplebuf_remove_devices(i);    /* thiet bi 0..i-1 da tao xong */
    class_destroy(sbclass);
err_region:
    unregister_chrdev_region(devt_base, NUM_DEVICES);
    return ret;
}

static void __exit simplebuf_exit(void)
{
    simplebuf_remove_devices(NUM_DEVICES);
    class_destroy(sbclass);
    unregister_chrdev_region(devt_base, NUM_DEVICES);
    pr_info("simplebuf: unregistered\n");
}

module_init(simplebuf_init);
module_exit(simplebuf_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Nguyen Truong Giang");
MODULE_DESCRIPTION("Modern simplebuf character driver (two devices, independent buffers)");
