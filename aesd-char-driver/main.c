/**
 * @file aesdchar.c
 * @brief Functions and data related to the AESD char driver implementation
 *
 * Based on the implementation of the "scull" device driver, found in
 * Linux Device Drivers example code.
 *
 * @author Dan Walkes
 * @date 2019-10-22
 * @copyright Copyright (c) 2019
 *
 */

#include <linux/module.h>
#include <linux/init.h>
#include <linux/printk.h>
#include <linux/types.h>
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/fs.h> // file_operations
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/uaccess.h>
#include "aesdchar.h"
#include "aesd_ioctl.h"
static int aesd_major =   0; // use dynamic major
static int aesd_minor =   0;

MODULE_AUTHOR("Handres Povidaiko");
MODULE_LICENSE("Dual BSD/GPL");

static struct aesd_dev aesd_device;

/* Lets udev/devtmpfs create /dev/aesdchar whenever the module is loaded */
static struct class *aesd_class;

static int aesd_open(struct inode *inode, struct file *filp)
{
    PDEBUG("open");
    filp->private_data = container_of(inode->i_cdev, struct aesd_dev, cdev);
    return 0;
}

static int aesd_release(struct inode *inode, struct file *filp)
{
    PDEBUG("release");
    return 0;
}

/*
 * Return bytes starting at *f_pos, treating the saved commands as one
 * concatenated stream. Each call returns at most the rest of one command,
 * and 0 once *f_pos is past the end of the saved data.
 */
static ssize_t aesd_read(struct file *filp, char __user *buf, size_t count,
                loff_t *f_pos)
{
    struct aesd_dev *dev = filp->private_data;
    struct aesd_buffer_entry *entry;
    size_t entry_offset;
    size_t n;
    ssize_t retval = 0;

    PDEBUG("read %zu bytes with offset %lld",count,*f_pos);

    if (*f_pos < 0)
        return -EINVAL;
    if (mutex_lock_interruptible(&dev->lock))
        return -ERESTARTSYS;

    entry = aesd_circular_buffer_find_entry_offset_for_fpos(&dev->buffer,
                (size_t)*f_pos, &entry_offset);
    if (entry == NULL)
        goto out; /* end of data */

    n = min(count, entry->size - entry_offset);
    if (copy_to_user(buf, entry->buffptr + entry_offset, n)) {
        retval = -EFAULT;
        goto out;
    }
    *f_pos += n;
    retval = n;

out:
    mutex_unlock(&dev->lock);
    return retval;
}

/* Save one newline-terminated command, freeing the one it displaces */
static void aesd_add_command(struct aesd_dev *dev, char *cmd, size_t size)
{
    struct aesd_buffer_entry entry = { .buffptr = cmd, .size = size };
    const char *displaced = NULL;

    if (dev->buffer.full)
        displaced = dev->buffer.entry[dev->buffer.in_offs].buffptr;
    aesd_circular_buffer_add_entry(&dev->buffer, &entry);
    kfree(displaced);
}

/*
 * Append the written bytes to any unterminated command, then move every
 * newline-terminated command into the circular buffer. The lock is held for
 * the whole write, so a write completes before the next one is accepted.
 */
static ssize_t aesd_write(struct file *filp, const char __user *buf, size_t count,
                loff_t *f_pos)
{
    struct aesd_dev *dev = filp->private_data;
    ssize_t retval = -ENOMEM;
    char *data;
    char *nl;

    PDEBUG("write %zu bytes with offset %lld",count,*f_pos);

    if (count == 0)
        return 0;
    if (mutex_lock_interruptible(&dev->lock))
        return -ERESTARTSYS;

    data = krealloc(dev->pending, dev->pending_size + count, GFP_KERNEL);
    if (data == NULL)
        goto out; /* the old pending data is still intact */
    dev->pending = data;

    if (copy_from_user(dev->pending + dev->pending_size, buf, count)) {
        retval = -EFAULT;
        goto out;
    }
    dev->pending_size += count;

    while ((nl = memchr(dev->pending, '\n', dev->pending_size)) != NULL) {
        size_t cmd_size = nl - dev->pending + 1;
        size_t rest = dev->pending_size - cmd_size;
        char *cmd;

        if (rest == 0) {
            /* The common case: hand the whole pending buffer over */
            cmd = dev->pending;
            dev->pending = NULL;
        } else {
            cmd = kmemdup(dev->pending, cmd_size, GFP_KERNEL);
            if (cmd == NULL)
                goto out;
            memmove(dev->pending, dev->pending + cmd_size, rest);
        }
        dev->pending_size = rest;
        aesd_add_command(dev, cmd, cmd_size);
    }
    /* Writes always append, but advance the position like a regular file */
    *f_pos += count;
    retval = count;

out:
    mutex_unlock(&dev->lock);
    return retval;
}
/* Number of saved commands and, through total_size, their combined length */
static uint8_t aesd_saved_commands(struct aesd_dev *dev, size_t *total_size)
{
    uint8_t used;
    uint8_t i;

    if (dev->buffer.full)
        used = AESDCHAR_MAX_WRITE_OPERATIONS_SUPPORTED;
    else
        used = (dev->buffer.in_offs + AESDCHAR_MAX_WRITE_OPERATIONS_SUPPORTED
                - dev->buffer.out_offs) % AESDCHAR_MAX_WRITE_OPERATIONS_SUPPORTED;

    *total_size = 0;
    for (i = 0; i < used; i++)
        *total_size += dev->buffer.entry[(dev->buffer.out_offs + i)
                                         % AESDCHAR_MAX_WRITE_OPERATIONS_SUPPORTED].size;
    return used;
}

/* SEEK_SET, SEEK_CUR and SEEK_END over the concatenated saved commands */
static loff_t aesd_llseek(struct file *filp, loff_t offset, int whence)
{
    struct aesd_dev *dev = filp->private_data;
    size_t total_size;
    loff_t retval;

    if (mutex_lock_interruptible(&dev->lock))
        return -ERESTARTSYS;
    aesd_saved_commands(dev, &total_size);
    retval = fixed_size_llseek(filp, offset, whence, total_size);
    mutex_unlock(&dev->lock);
    return retval;
}

/*
 * Move the file position to byte write_cmd_offset of saved command write_cmd
 * (both zero referenced, command 0 being the oldest still saved).
 */
static long aesd_adjust_file_offset(struct file *filp, uint32_t write_cmd,
                                    uint32_t write_cmd_offset)
{
    struct aesd_dev *dev = filp->private_data;
    struct aesd_buffer_entry *entry;
    size_t total_size;
    loff_t pos = 0;
    uint32_t i;
    long retval = 0;

    if (mutex_lock_interruptible(&dev->lock))
        return -ERESTARTSYS;

    if (write_cmd >= aesd_saved_commands(dev, &total_size)) {
        retval = -EINVAL;
        goto out;
    }
    for (i = 0; i < write_cmd; i++)
        pos += dev->buffer.entry[(dev->buffer.out_offs + i)
                                 % AESDCHAR_MAX_WRITE_OPERATIONS_SUPPORTED].size;
    entry = &dev->buffer.entry[(dev->buffer.out_offs + write_cmd)
                               % AESDCHAR_MAX_WRITE_OPERATIONS_SUPPORTED];
    if (write_cmd_offset >= entry->size) {
        retval = -EINVAL;
        goto out;
    }
    filp->f_pos = pos + write_cmd_offset;

out:
    mutex_unlock(&dev->lock);
    return retval;
}

static long aesd_ioctl(struct file *filp, unsigned int cmd, unsigned long arg)
{
    struct aesd_seekto seekto;

    if (_IOC_TYPE(cmd) != AESD_IOC_MAGIC || _IOC_NR(cmd) > AESDCHAR_IOC_MAXNR)
        return -ENOTTY;

    switch (cmd) {
    case AESDCHAR_IOCSEEKTO:
        if (copy_from_user(&seekto, (const void __user *)arg, sizeof(seekto)))
            return -EFAULT;
        return aesd_adjust_file_offset(filp, seekto.write_cmd, seekto.write_cmd_offset);
    default:
        return -ENOTTY;
    }
}

static const struct file_operations aesd_fops = {
    .owner =          THIS_MODULE,
    .llseek =         aesd_llseek,
    .read =           aesd_read,
    .write =          aesd_write,
    .unlocked_ioctl = aesd_ioctl,
    .compat_ioctl =   compat_ptr_ioctl,
    .open =           aesd_open,
    .release =        aesd_release,
};

static int aesd_setup_cdev(struct aesd_dev *dev)
{
    int err, devno = MKDEV(aesd_major, aesd_minor);

    cdev_init(&dev->cdev, &aesd_fops);
    dev->cdev.owner = THIS_MODULE;
    dev->cdev.ops = &aesd_fops;
    err = cdev_add (&dev->cdev, devno, 1);
    if (err) {
        printk(KERN_ERR "Error %d adding aesd cdev", err);
    }
    return err;
}



static int __init aesd_init_module(void)
{
    dev_t dev = 0;
    int result;
    struct device *device;

    result = alloc_chrdev_region(&dev, aesd_minor, 1,
            "aesdchar");
    aesd_major = MAJOR(dev);
    if (result < 0) {
        printk(KERN_WARNING "Can't get major %d\n", aesd_major);
        return result;
    }
    memset(&aesd_device,0,sizeof(struct aesd_dev));

    aesd_circular_buffer_init(&aesd_device.buffer);
    mutex_init(&aesd_device.lock);

    result = aesd_setup_cdev(&aesd_device);
    if (result)
        goto fail_cdev;

    aesd_class = class_create("aesdchar");
    if (IS_ERR(aesd_class)) {
        result = PTR_ERR(aesd_class);
        goto fail_class;
    }
    device = device_create(aesd_class, NULL, dev, NULL, "aesdchar");
    if (IS_ERR(device)) {
        result = PTR_ERR(device);
        goto fail_device;
    }
    return 0;

fail_device:
    class_destroy(aesd_class);
fail_class:
    cdev_del(&aesd_device.cdev);
fail_cdev:
    mutex_destroy(&aesd_device.lock);
    unregister_chrdev_region(dev, 1);
    return result;
}

static void __exit aesd_cleanup_module(void)
{
    dev_t devno = MKDEV(aesd_major, aesd_minor);
    struct aesd_buffer_entry *entry;
    uint8_t index;

    device_destroy(aesd_class, devno);
    class_destroy(aesd_class);
    cdev_del(&aesd_device.cdev);

    AESD_CIRCULAR_BUFFER_FOREACH(entry, &aesd_device.buffer, index) {
        kfree(entry->buffptr);
    }
    kfree(aesd_device.pending);
    mutex_destroy(&aesd_device.lock);

    unregister_chrdev_region(devno, 1);
}



module_init(aesd_init_module);
module_exit(aesd_cleanup_module);
