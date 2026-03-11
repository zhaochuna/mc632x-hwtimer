#include <stdio.h>
#include <unistd.h>
#include <fcntl.h>
#include <pthread.h>
#include <sys/prctl.h>
#include <sys/ioctl.h>
#include <rttshell.h>
#include <sys/time.h>  /* 用于gettimeofday */

/* 添加GPIO控制头文件 */
#include "gpio.h"

#define TMR_REG_BASE        0x40180000  /* 示例地址，请查阅数据手册 */
#define TIMER_LOAD_COUNT    0x00        /* 加载计数值寄存器偏移 */
#define TIMER_CURRENT_VALUE 0x04        /* 当前值寄存器偏移 */
#define TIMER_CTRL_REG      0x08        /* 控制寄存器偏移 */
#define TIMER_EOI           0x0C        /* 中断结束寄存器偏移 */
#define TIMER_INT_STATUS    0x10        /* 中断状态寄存器偏移 */

/* 控制寄存器位定义 */
#define TIMER_CTRL_ENABLE   (1 << 0)    /* 定时器使能 */
#define TIMER_CTRL_MODE     (1 << 1)    /* 模式：0=单次，1=周期 */
#define TIMER_CTRL_INTMASK  (1 << 2)    /* 中断屏蔽：0=使能，1=屏蔽 */

/* 定时器中断号 - 请根据实际硬件修改 */
#define TMR0_IRQn           32

/* 定时器频率 - 请根据实际时钟修改 */
#define TIMER_CLOCK         24000000  /* 24MHz */

/* 寄存器访问宏 */
#define REG32(addr)         (*(volatile unsigned int *)(addr))
#define TIMER_REG(offset)   REG32(TMR_REG_BASE + offset)

/* LED GPIO配置 - 根据您的gpio_demo代码使用GPIO23 */
#define LED_GPIO_NUM        23          /* GPIO23用于控制LED */

/* 定时器中断计数和LED控制变量 */
static volatile unsigned int timer_int_count = 0;
static volatile unsigned int timer_oneshot_count = 0;
static volatile int timer_timeout_flag = 0;
static volatile int led_blink_enable = 0;  /* LED闪烁使能标志 */

/* ==================== LED控制函数 ==================== */

/* LED闪烁线程 - 使用软件延时实现 */
static void *led_blink_thread(void *parameter) 
{ 
    prctl(PR_SET_NAME, "led_blink");
    
    int status;
    int toggle = 0;
    
    printf("[HWTimer_LED] Testing GPIO %d for LED output\n", LED_GPIO_NUM);
    
    /* 申请GPIO */
    status = gpio_request(LED_GPIO_NUM);
    if (status < 0)
    {
        printf("[HWTimer_LED] ERROR: Cannot open GPIO %d\n", LED_GPIO_NUM);
        return NULL;
    }
    
    /* 配置为输出模式，初始状态为0（LED熄灭） */
    gpio_direction_output(LED_GPIO_NUM, 0);
    
    toggle = gpio_get_value(LED_GPIO_NUM);
    printf("[HWTimer_LED] Initial LED state: %d\n", toggle);
    
    while (1)
    {
        if (led_blink_enable)
        {
            toggle = !toggle;
            gpio_set_value(LED_GPIO_NUM, toggle);
            
            /* 验证设置是否成功 */
            if (gpio_get_value(LED_GPIO_NUM) != toggle)
            {
                printf("[HWTimer_LED] ERROR: GPIO set failed!\n");
                break;
            }
        }
        
        usleep(500000);  /* 500ms延时，控制闪烁频率 */
    }
    
    return NULL;
}

/* LED硬件定时器闪烁控制函数 */
static void hwtimer_led_control(void)
{
    static int led_toggle = 0;
    
    if (led_blink_enable)
    {
        /* 翻转LED状态 */
        led_toggle = !led_toggle;
        
        /* 设置GPIO值 */
        gpio_set_value(LED_GPIO_NUM, led_toggle);
        
        /* 每10次翻转打印一次状态 */
        if (timer_int_count % 1000 == 0)
        {
            printf("[HWTimer_LED] LED state: %s (Timer count: %d)\n", 
                   led_toggle ? "ON" : "OFF", timer_int_count);
        }
    }
}

/* ==================== 原有的定时器函数 ==================== */

/* 模拟定时器中断处理函数 - 添加LED控制 */
void timer_isr(void)
{
    unsigned int int_status;
    
    /* 读取中断状态 */
    int_status = TIMER_REG(TIMER_INT_STATUS);
    
    if (int_status & 0x01) {
        /* 清除中断 */
        TIMER_REG(TIMER_EOI) = 0;
        
        timer_int_count++;
        
        /* 每100次中断（1秒）控制LED闪烁 */
        if (timer_int_count % 100 == 0) {
            hwtimer_led_control();  /* 调用LED控制函数 */
            // printf("[HWTimer] Periodic interrupt count: %d\n", timer_int_count);
        }
    }
}

/* 模拟单次定时器中断处理 */
void timer_oneshot_isr(void)
{
    unsigned int int_status;
    
    int_status = TIMER_REG(TIMER_INT_STATUS);
    
    if (int_status & 0x01) {
        TIMER_REG(TIMER_EOI) = 0;
        
        timer_oneshot_count++;
        timer_timeout_flag = 1;
        // printf("[HWTimer] Oneshot timeout! count: %d\n", timer_oneshot_count);
        
        /* 单次定时器超时时切换LED闪烁状态 */
        led_blink_enable = !led_blink_enable;
        printf("[HWTimer_LED] LED blink %s\n", 
               led_blink_enable ? "ENABLED" : "DISABLED");
    }
}

/* 初始化定时器 */
void timer_hw_init(void)
{
    /* 关闭定时器 */
    TIMER_REG(TIMER_CTRL_REG) = 0;
    
    printf("[HWTimer] Hardware initialized at base 0x%08x\n", TMR_REG_BASE);
}

/* 设置定时器为周期性模式 */
void timer_set_periodic(unsigned int period_ms)
{
    unsigned int load_value;
    
    /* 计算加载值：period_ms * (TIMER_CLOCK / 1000) */
    load_value = (TIMER_CLOCK / 1000) * period_ms;
    
    /* 设置加载值 */
    TIMER_REG(TIMER_LOAD_COUNT) = load_value;
    
    /* 设置为周期性模式 */
    TIMER_REG(TIMER_CTRL_REG) = TIMER_CTRL_MODE;  /* 周期模式 */
    
    printf("[HWTimer] Set periodic mode, period: %d ms (load: %d)\n", 
           period_ms, load_value);
}

/* 设置定时器为单次模式 */
void timer_set_oneshot(unsigned int timeout_ms)
{
    unsigned int load_value;
    
    load_value = (TIMER_CLOCK / 1000) * timeout_ms;
    TIMER_REG(TIMER_LOAD_COUNT) = load_value;
    
    /* 清除MODE位为单次模式 */
    TIMER_REG(TIMER_CTRL_REG) = 0;  /* 单次模式 */
    
    printf("[HWTimer] Set oneshot mode, timeout: %d ms (load: %d)\n", 
           timeout_ms, load_value);
}

/* 启动定时器 */
void timer_start(void)
{
    unsigned int ctrl = TIMER_REG(TIMER_CTRL_REG);
    ctrl |= TIMER_CTRL_ENABLE;
    ctrl &= ~TIMER_CTRL_INTMASK;  /* 使能中断 */
    TIMER_REG(TIMER_CTRL_REG) = ctrl;
    printf("[HWTimer] Timer started\n");
}

/* 停止定时器 */
void timer_stop(void)
{
    unsigned int ctrl = TIMER_REG(TIMER_CTRL_REG);
    ctrl &= ~TIMER_CTRL_ENABLE;
    TIMER_REG(TIMER_CTRL_REG) = ctrl;
    printf("[HWTimer] Timer stopped\n");
}

/* 获取定时器当前值 */
unsigned int timer_get_current(void)
{
    return TIMER_REG(TIMER_CURRENT_VALUE);
}

/* ==================== LED硬件定时器演示 ==================== */

/* LED硬件定时器演示 - 使用硬件定时器中断控制LED */
void hwtimer_led_demo(void)
{
    printf("\n========== Hardware Timer LED Demo ==========\n");
    
    /* 1. 初始化GPIO */
    printf("[HWTimer_LED] Initializing GPIO %d...\n", LED_GPIO_NUM);
    int status = gpio_request(LED_GPIO_NUM);
    if (status < 0)
    {
        printf("[HWTimer_LED] ERROR: Cannot open GPIO %d\n", LED_GPIO_NUM);
        return;
    }
    gpio_direction_output(LED_GPIO_NUM, 0);
    printf("[HWTimer_LED] GPIO initialized successfully\n");
    
    /* 2. 初始化硬件定时器 */
    timer_hw_init();
    timer_set_periodic(10);  /* 10ms周期性中断 */
    
    /* 3. 启用LED闪烁 */
    led_blink_enable = 1;
    printf("[HWTimer_LED] LED blink enabled\n");
    
    /* 4. 启动定时器 */
    timer_start();
    
    /* 5. 运行演示10秒 */
    printf("[HWTimer_LED] Demo running for 10 seconds...\n");
    timer_int_count = 0;
    
    for (int i = 0; i < 10; i++) {
        sleep(1);
        printf("[HWTimer_LED] Elapsed: %d sec, Interrupts: %d\n", 
               i + 1, timer_int_count);
    }
    
    /* 6. 停止演示 */
    led_blink_enable = 0;
    timer_stop();
    printf("[HWTimer_LED] Demo completed. Total interrupts: %d\n", timer_int_count);
}

/* ==================== 原有的演示函数 ==================== */

/* 使用系统时间模拟定时器（如果无法直接操作硬件） */
void timer_simulate_demo(void)
{
    struct timeval start, now;
    int elapsed_ms;
    int count = 0;
    
    printf("\n========== Timer Simulation Demo ==========\n");
    printf("Using gettimeofday() to simulate timer\n\n");
    
    gettimeofday(&start, NULL);
    
    while (count < 50) {
        usleep(10000);  /* 10ms */
        gettimeofday(&now, NULL);
        elapsed_ms = (now.tv_sec - start.tv_sec) * 1000 + 
                     (now.tv_usec - start.tv_usec) / 1000;
        
        count++;
        if (count % 10 == 0) {
            printf("[SimTimer] Count: %d, Elapsed: %d ms\n", count, elapsed_ms);
        }
    }
}

/* 演示1：周期性定时器 - 更新为带LED控制 */
void periodic_timer_demo(void)
{
    printf("\n========== Periodic Timer Demo (with LED) ==========\n");
    
    timer_hw_init();
    timer_set_periodic(10);  /* 10ms */
    timer_start();
    
    /* 运行3秒 */
    timer_int_count = 0;
    sleep(3);
    
    timer_stop();
    printf("Periodic timer stopped, interrupt count: %d (expected ~300)\n", 
           timer_int_count);
}

/* 演示2：单次定时器 - 更新为带LED控制 */
void oneshot_timer_demo(void)
{
    printf("\n========== Oneshot Timer Demo (with LED) ==========\n");
    
    timer_hw_init();
    timer_set_oneshot(1000);  /* 1秒 */
    timer_start();
    
    /* 等待超时 */
    timer_timeout_flag = 0;
    int wait = 0;
    while (!timer_timeout_flag && wait < 20) {
        usleep(100000);
        wait++;
    }
    
    if (timer_timeout_flag) {
        printf("Oneshot timer triggered!\n");
    } else {
        printf("Oneshot timer timeout!\n");
    }
    
    timer_stop();
}

/* 演示3：使用系统时间的高精度计时 */
void highres_time_demo(void)
{
    struct timeval start, end;
    long long elapsed_us;
    int i;
    
    printf("\n========== High Resolution Time Demo ==========\n");
    
    gettimeofday(&start, NULL);
    
    /* 做一些工作 */
    for (i = 0; i < 1000000; i++) {
        asm volatile("nop");
    }
    
    gettimeofday(&end, NULL);
    
    elapsed_us = (end.tv_sec - start.tv_sec) * 1000000LL +
                 (end.tv_usec - start.tv_usec);
    
    printf("Elapsed time: %lld us\n", elapsed_us);
}

/* 演示4：定时器精度测试 */
void timer_precision_demo(void)
{
    struct timeval start, end;
    int expected_ms = 100;  /* 100ms */
    int actual_ms;
    int i;
    
    printf("\n========== Timer Precision Demo ==========\n");
    
    for (i = 0; i < 5; i++) {
        gettimeofday(&start, NULL);
        usleep(expected_ms * 1000);
        gettimeofday(&end, NULL);
        
        actual_ms = (end.tv_sec - start.tv_sec) * 1000 +
                    (end.tv_usec - start.tv_usec) / 1000;
        
        printf("Sleep %d ms, actual: %d ms, error: %d ms\n",
               expected_ms, actual_ms, actual_ms - expected_ms);
    }
}

/* 主测试线程 - 现在包含6个演示（新增LED硬件定时器演示） */
void *hwtimer_demo_main(void *para)
{
    prctl(PR_SET_NAME, "hwtimer demo");
    
    printf("\n============================================\n");
    printf("     HWTimer Practice Demo Start (6 Tests)  ");
    printf("\n============================================\n");
    
    /* 运行6个演示 */
    printf("\n--- Test 1/6: Timer Simulation ---\n");
    timer_simulate_demo();
    
    printf("\n--- Test 2/6: High Resolution Time ---\n");
    highres_time_demo();
    
    printf("\n--- Test 3/6: Timer Precision ---\n");
    timer_precision_demo();
    
    printf("\n--- Test 4/6: Hardware Timer (Periodic with LED) ---\n");
    periodic_timer_demo();
    
    printf("\n--- Test 5/6: Hardware Timer (Oneshot with LED) ---\n");
    oneshot_timer_demo();
    
    printf("\n--- Test 6/6: Hardware Timer LED Control Demo ---\n");
    hwtimer_led_demo();
    
    printf("\n============================================\n");
    printf("     HWTimer Practice Demo Completed (6/6)  ");
    printf("\n============================================\n");
    
    return NULL;
}

/* 初始化函数 - 启动所有测试 */
int hwtimer_demo_init(void)
{
    int ret;
    pthread_t hwtimer_thread;
    pthread_attr_t attr;
    
    printf("[HWTimer Demo] Initializing...\n");
    printf("[HWTimer Demo] This will run 6 tests including LED control\n");
    
    /* 创建LED闪烁线程（独立于硬件定时器） */
    pthread_t led_thread;
    pthread_attr_t led_attr;
    pthread_attr_init(&led_attr);
    pthread_attr_setdetachstate(&led_attr, PTHREAD_CREATE_DETACHED);
    pthread_create(&led_thread, &led_attr, led_blink_thread, NULL);
    
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&attr, 10 * 1024);
    
    ret = pthread_create(&hwtimer_thread, &attr, hwtimer_demo_main, NULL);
    if(ret) {
        printf("[HWTimer Demo] Error: Create thread failed!\n");
        return -1;
    }
    
    printf("[HWTimer Demo] Started successfully - running 6 tests\n");
    return 0;
}

/* 硬件信息探测函数 */
void hwtimer_probe(void)
{
    printf("\n===== HWTimer Probe =====\n");
    printf("Timer base address: 0x%08x\n", TMR_REG_BASE);
    printf("Timer clock: %d Hz\n", TIMER_CLOCK);
    
    /* 尝试读取寄存器 */
    printf("\nRegister values:\n");
    printf("  CTRL: 0x%08x\n", TIMER_REG(TIMER_CTRL_REG));
    printf("  LOAD: 0x%08x\n", TIMER_REG(TIMER_LOAD_COUNT));
    printf("  CUR:  0x%08x\n", TIMER_REG(TIMER_CURRENT_VALUE));
    printf("========================\n");
}

/* LED控制测试函数 */
int led_test_demo(void)
{
    printf("\n========== LED Test Demo ==========\n");
    printf("Testing LED control via hardware timer interrupts\n");
    
    /* 初始化GPIO */
    int status = gpio_request(LED_GPIO_NUM);
    if (status < 0)
    {
        printf("[LED Test] ERROR: Cannot open GPIO %d\n", LED_GPIO_NUM);
        return -1;
    }
    
    gpio_direction_output(LED_GPIO_NUM, 0);
    printf("[LED Test] GPIO %d initialized as output\n", LED_GPIO_NUM);
    
    /* 初始化硬件定时器 */
    timer_hw_init();
    timer_set_periodic(10);  /* 10ms中断 */
    
    /* 启用LED闪烁 */
    led_blink_enable = 1;
    printf("[LED Test] LED blinking enabled via hardware timer\n");
    
    /* 启动定时器 */
    timer_start();
    
    /* 运行测试5秒 */
    printf("[LED Test] Test running for 5 seconds...\n");
    timer_int_count = 0;
    
    for (int i = 0; i < 5; i++) {
        sleep(1);
        int led_state = gpio_get_value(LED_GPIO_NUM);
        printf("[LED Test] Second %d: LED state = %s, Interrupts = %d\n",
               i + 1, led_state ? "ON" : "OFF", timer_int_count);
    }
    
    /* 停止测试 */
    led_blink_enable = 0;
    timer_stop();
    printf("[LED Test] Test completed. LED should now be OFF\n");
    
    return 0;
}

#ifdef RT_USING_FINSH
#include <finsh.h>
/* 导出命令到FINSH */
FINSH_FUNCTION_EXPORT(hwtimer_demo_init, Run all 6 HWTimer tests (incl. LED));
FINSH_FUNCTION_EXPORT(led_test_demo, Run only LED hardware timer test);
FINSH_FUNCTION_EXPORT(hwtimer_probe, Probe HWTimer hardware);
#endif
