#include <linux/timer.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/sysfs.h>
#include <linux/gpio.h>
#include <linux/platform_device.h>
#include <linux/device.h>
#include <linux/of.h>
#include <linux/gpio/consumer.h>
#include <linux/kobject.h>
#include <linux/init.h>
#include <linux/string.h>
#include <linux/uaccess.h>
#include <linux/kdev_t.h>
#include <linux/fs.h>
#include <linux/cdev.h>
#include <linux/mutex.h>

#define BUF_SIZE 1024

MODULE_LICENSE("GPL");

struct led_dev {
    char *buffer;
    struct cdev cdev;
    struct class *dev_class;
    struct device *dev;
    struct gpio_desc *led_gpiod;
    struct timer_list mytimer;
    dev_t chdev;
    int power;
    int time;
    struct mutex lock;
};

static int led_open(struct inode *inode , struct file *flip)
{
    struct led_dev *ldev;
    ldev = container_of(inode->i_cdev, struct led_dev, cdev);
    flip->private_data = ldev;
    return 0;
}

static int led_release(struct inode *inode, struct file *flip)
{
    return 0;
}

static ssize_t led_read(struct file *flip, char __user *user_buffer, size_t size, loff_t *offset)
{
    if(*offset > 0){
        return 0;
    }
    struct led_dev *ldev = (struct led_dev *)flip->private_data;
    int len;

    mutex_lock(&ldev->lock);

    len = scnprintf(ldev->buffer, BUF_SIZE, "Power:%d, Timer:%d\n", ldev->power, ldev->time);
    if(copy_to_user(user_buffer, ldev->buffer, len)){
        dev_err(ldev->dev, "Failed to send data to userspace\n");
        return -EFAULT;
    }
    mutex_unlock(&ldev->lock);

    *offset += len;
    return len;
}

static ssize_t led_write(struct file *flip, const char __user *user_buffer, size_t size, loff_t *offset)
{
    struct led_dev *ldev;
    ldev = (struct led_dev *)flip->private_data;
    if(size > BUF_SIZE-1){
        dev_err(ldev->dev, "User sent more data than buffer can hold\n");
        return -EFAULT;
    }

    mutex_lock(&ldev->lock);

    if(copy_from_user(ldev->buffer, user_buffer, size)){
        dev_err(ldev->dev, "Failed to copy data from user buffer\n");
        return -EFAULT;
    }

    char *temp = kzalloc(sizeof(char)*1024, GFP_KERNEL);
    char *orig = temp;
    memcpy(temp, ldev->buffer, size);

    char *text;
    char *num_text;
    int num;
    text = strsep(&temp, ":");
    num_text = strsep(&temp, ":");
    if(sscanf(num_text, "%d", &num) != 1){
        goto r_bad;
    }

    if(!strcmp(text, "Power")){
        if(num < 0 || num > 1){
            goto r_bad;
        }
        ldev->power = num;
        gpiod_set_value(ldev->led_gpiod, ldev->power);
        goto r_good;
    }
    if(!strcmp(text,"Timer")){
        if(num < 0)
            goto r_bad;
        if(num == 0){
            del_timer(&ldev->mytimer);
            ldev->time = num;
            ldev->power = 1;
            gpiod_set_value(ldev->led_gpiod, ldev->power);
            goto r_good;
        }
        ldev->time = num;
        mod_timer(&ldev->mytimer, jiffies + msecs_to_jiffies(ldev->time*1000));
        goto r_good;
    }
    dev_err(ldev->dev, "Invalid command format\n");
r_bad:
    mutex_unlock(&ldev->lock);
    kfree(orig);
    return -EINVAL;
r_good:
    mutex_unlock(&ldev->lock);
    kfree(orig);
    return size;
}

void timer_callback(struct timer_list *data)
{
    struct led_dev *ldev = from_timer(ldev, data, mytimer);

    mutex_lock(&ldev->lock);

    if(ldev->power == 1)
        ldev->power = 0;
    else
        ldev->power = 1;
    gpiod_set_value(ldev->led_gpiod, ldev->power);
    mod_timer(&ldev->mytimer, jiffies + msecs_to_jiffies(ldev->time*1000));

    mutex_unlock(&ldev->lock);
}

static struct file_operations fops = {
    .owner = THIS_MODULE,
    .read = led_read,
    .write =led_write,
    .open = led_open,
    .release = led_release,
};

static int led_probe(struct platform_device *pdev)
{
    struct led_dev *ldev;
    struct device *dev = &pdev->dev;
    dev_info(dev, "Starting extra GPIO driver");
    ldev = devm_kzalloc(dev, sizeof(*ldev), GFP_KERNEL);
    if(!ldev){
        dev_err(dev, "Failled to get GPIO");
        return -ENOMEM;
    }
    
    mutex_init(&ldev->lock);
    ldev->dev = dev;
    ldev->power = 1;
    ldev->time = 0;
    ldev->buffer = devm_kzalloc(dev, sizeof(char)*1024, GFP_KERNEL);
    platform_set_drvdata(pdev, ldev);


    if(alloc_chrdev_region(&ldev->chdev, 0, 1, "led_dev") < 0){
        dev_err(dev, "Cannont alloc a major number\n");
        goto r_unreg;
    }

    cdev_init(&ldev->cdev, &fops);

    if(cdev_add(&ldev->cdev, ldev->chdev, 1) < 0){
        dev_err(dev, "Cannot add device\n");
        goto r_del;
    }

    if(IS_ERR(ldev->dev_class = class_create(THIS_MODULE, "led_class"))){
        dev_err(dev, "Cannot create struct class\n");
        goto r_class;
    }


    if(IS_ERR(device_create(ldev->dev_class, NULL, ldev->chdev, NULL, "led_device"))){
        dev_err(dev, "Cannot create device\n");
        goto r_device;
    }

    if(IS_ERR(ldev->led_gpiod = gpiod_get(dev, "led", GPIOD_OUT_HIGH))){
        dev_err(dev, "Failed to get GPIO descriptor\n");
        goto r_device;
    }
    gpiod_direction_output(ldev->led_gpiod, 0);
    gpiod_set_value(ldev->led_gpiod, 1);
    dev_info(dev, "Led is on\n");

    timer_setup(&ldev->mytimer, timer_callback, 0);

    return 0;

r_device:
    device_destroy(ldev->dev_class, ldev->chdev);
r_class:
    class_destroy(ldev->dev_class);
r_del:
    cdev_del(&ldev->cdev);
r_unreg:
    unregister_chrdev_region(ldev->chdev, 1);
    return -EINVAL;
}

static int led_remove(struct platform_device *pdev)
{
    struct led_dev *ldev = dev_get_drvdata(&pdev->dev);
    device_destroy(ldev->dev_class, ldev->chdev);
    class_destroy(ldev->dev_class);
    cdev_del(&ldev->cdev);
    unregister_chrdev_region(ldev->chdev, 1);
    return 0;
}

static const struct of_device_id led_of_match[] = {
    {.compatible = "tel,led-control"},
    {}
};
MODULE_DEVICE_TABLE(of, led_of_match);

static struct platform_driver led_driver = {
    .probe = led_probe,
    .remove = led_remove,
    .driver = {
        .name = "led-gip",
        .of_match_table = led_of_match,
    },
};

module_platform_driver(led_driver);