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

#define GPIO_PIN 25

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
    struct led_dev *ldev;
    ldev = (struct led_dev *)flip->private_data;
    int len;
    len = sprintf(ldev->buffer, "Power:%d, Timer:%d\n", ldev->power, ldev->time);
    copy_to_user(user_buffer, ldev->buffer, len);
    return len;
}

static ssize_t led_write(struct file *flip, const char __user *user_buffer, size_t size, loff_t *offset)
{
    struct led_dev *ldev;
    ldev = (struct led_dev *)flip->private_data;
    copy_from_user(ldev->buffer, user_buffer, size);

    char *temp = kzalloc(sizeof(char)*1024, GFP_KERNEL);
    memcpy(temp, ldev->buffer, size);

    char *text;
    char *num_text;
    int num;
    int ret;
    text = strsep(&temp, ":");
    num_text = strsep(&temp, ":");
    sscanf(num_text, "%d", &num);

    ret = strcmp(text, "Power");
    if(ret == 0){
        if(num < 0 || num > 1){
            goto r_bad;
        }
        ldev->power = num;
        gpiod_set_value(ldev->led_gpiod, ldev->power);
        goto r_good;
    }
    ret = strcmp(text,"Timer");
    if(ret == 0){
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
    kfree(temp);
    return -3;
r_good:
    kfree(temp);
    return size;
r_bad:
    kfree(temp);
    return -1;
}

void timer_callback(struct timer_list *data)
{
    struct led_dev *ldev = from_timer(ldev, data, mytimer);
    if(ldev->power == 1)
        ldev->power = 0;
    else
        ldev->power = 1;
    gpiod_set_value(ldev->led_gpiod, ldev->power);
    mod_timer(&ldev->mytimer, jiffies + msecs_to_jiffies(ldev->time*1000));
}

static struct file_operations fops = {
    .owner = THIS_MODULE,
    .read = led_read,
    .write = led_write,
    .open = led_open,
    .release = led_release,
};

static int led_probe(struct platform_device *pdev)
{
    struct led_dev *ldev;
    struct device *dev = &pdev->dev;
    int ret;
    dev_info(dev, "Starting extra GPIO driver");
    ldev = devm_kzalloc(dev, sizeof(*ldev), GFP_KERNEL);
    if(!ldev){
        dev_err(dev, "Failled to get GPIO");
        return -ENOMEM;
    }
    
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

    ldev->led_gpiod = gpiod_get(dev, "led", GPIOD_OUT_HIGH);
    if(!ldev->led_gpiod){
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
    return -1;
}

static int led_remove(struct platform_device *pdev)
{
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
