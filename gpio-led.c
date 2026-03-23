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

#define GPIO_PIN 25

MODULE_LICENSE("GPL");

struct led_dev {
    struct device *dev;
    struct gpio_desc *led_gpiod;
    struct timer_list mytimer;
    int power;
    int time;
};

static ssize_t powering_show(struct device *dev, struct device_attribute *attr, char *buf)
{
    struct led_dev *ldev = dev_get_drvdata(dev);
    return sysfs_emit(buf, "%d\n", ldev->power);
}

static ssize_t powering_store(struct device *dev, struct device_attribute *attr, const char *buf, size_t count)
{
    struct led_dev *ldev = dev_get_drvdata(dev);
    int num;
    char term;
    if(sscanf(buf, "%d%c", &num, &term) != 2 || term != '\n')
        return -1;
    else if(num > 1 || num < 0)
        return -2;
    ldev->power = num;
    gpiod_set_value(ldev->led_gpiod, ldev->power);
    return count;
}

static ssize_t timing_show(struct device *dev, struct device_attribute *attr, char *buf)
{
    struct led_dev *ldev = dev_get_drvdata(dev);
    return sysfs_emit(buf, "%d\n", ldev->time);
}
static ssize_t timing_store(struct device *dev, struct device_attribute *attr, const char *buf, size_t count)
{
    struct led_dev *ldev = dev_get_drvdata(dev);
    int num;
    char term;
    if(sscanf(buf, "%d%c", &num, &term) != 2 || term != '\n')
        return -1;
    else if(num < 0)
        return -2;
    ldev->time = num;
    mod_timer(&ldev->mytimer, jiffies + msecs_to_jiffies(ldev->time*1000));
    return count;
}

static DEVICE_ATTR_RW(powering);
static DEVICE_ATTR_RW(timing);


static struct attribute *led_attrs[] = {
    &dev_attr_powering.attr,
    &dev_attr_timing.attr,
    NULL,
};

static const struct attribute_group led_attr_group = {
    .attrs = led_attrs,
};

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

static int led_probe(struct platform_device *pdev)
{
    struct led_dev *ldev;
    struct device *dev = &pdev->dev;
    int ret;
    pr_info("Hello World from hell\n");
    printk(KERN_INFO "HellO Hell\n");
    dev_info(dev, "Starting extra GPIO driver");
    ldev = devm_kzalloc(dev, sizeof(*ldev), GFP_KERNEL);
    if(!ldev){
        dev_err(dev, "Failled to get GPIO");
        return -ENOMEM;
    }
    
    ldev->dev = dev;
    platform_set_drvdata(pdev, ldev);

    ldev->led_gpiod = gpiod_get(dev, "led", GPIOD_OUT_HIGH);
    if(!ldev->led_gpiod){
        dev_err(dev, "Failed to get GPIO descriptor\n");
        return -EINVAL;
    }
    gpiod_direction_output(ldev->led_gpiod, 0);
    gpiod_set_value(ldev->led_gpiod, 1);
    dev_info(dev, "Led is on\n");
    ldev->power = 1;
    ldev->time = 0;

    ret = sysfs_create_group(&dev->kobj, &led_attr_group);
    if(ret){
        dev_err(dev, "Failed to create sysfs group");
        return ret;
    }
    dev_info(dev, "Made sysfs group");

    timer_setup(&ldev->mytimer, timer_callback, 0);

    return 0;
}

static int led_remove(struct platform_device *pdev)
{
    sysfs_remove_group(&pdev->dev.kobj, &led_attr_group);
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
