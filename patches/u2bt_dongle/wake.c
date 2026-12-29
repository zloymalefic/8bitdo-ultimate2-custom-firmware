/*
 * 8BitDo Ultimate 2 Bluetooth 2.4G Receiver (JieLi BR22, stock public v1.03)
 * USB remote wakeup: turning the controller on wakes a sleeping PC.
 *
 * Stock never notices that the PC sleeps and never signals resume. When a controller connects
 * while the receiver is idle (2dc8:3109), stock re-enumerates at once, which drops the PC's
 * permission to wake it. This hook first signals resume, waits until the PC runs the USB bus
 * again, and only then lets stock switch to the gamepad mode.
 *
 * Without the PC's permission, or while the PC is awake, it behaves exactly like stock.
 * Not covered: the PC went to sleep while the controller was still on.
 *
 * Placed in verified-zero flash cave at 0x1e32700 (compiled with pi32v2 clang -Os).
 */

#include <stdint.h>

#ifdef HOST_TEST
#include "host_test_env.h"
#undef T0_TICK_2MS
#define T0_TICK_2MS wake_tick()
#else
#define USB_MODE        (*(volatile uint32_t *)(0x69b0u + 0x0ccu))
#define LINK_STATE      (*(volatile uint32_t *)(0x69b0u + 0x0d0u)) /* 2 = connected, 3 = disconnected */
#define T0_TICK_2MS     (*(volatile uint32_t *)0x6568u) /* Priority-6 Timer0 tick (0..499) */
#define USB_HDL_PTR     (*(volatile uint32_t *)0x6b04u)
#define USB_CON0_REG    (*(volatile uint32_t *)0x1e1800u)
#define USB_STATE_BYTE(hdl) (*(volatile uint8_t *)((hdl) + 0x214u))
#define USB_WAKE_BYTE(hdl)  (*(volatile uint8_t *)((hdl) + 0x215u)) /* 2 = host allowed remote wakeup */

/* Boot-zeroed RAM right after EP_BUSY_MASK (flash 0x1e32fa4..0x1e32faf) */
#define WAKE_WAIT       (*(volatile uint8_t  *)0x4c08u) /* mode switch postponed; written by the event task only */
#define WAKE_TIMER      (*(volatile uint8_t  *)0x4c09u) /* a poll timer is pending */
#define WAKE_GOOD       (*(volatile uint8_t  *)0x4c0au) /* polls in a row with a running USB bus */
#define WAKE_FRAME      (*(volatile uint16_t *)0x4c0cu) /* USB frame number at the last poll */
#define WAKE_POLLS      (*(volatile uint16_t *)0x4c0eu) /* polls since the wake signal */

#define usb_reg_write   ((void (*)(uint32_t, uint32_t))0x1e0029au)
#define usb_reg_read    ((uint32_t (*)(uint32_t))0x1e002ecu)
#define irq_lock        ((void (*)(void))0x200106au)
#define irq_unlock      ((void (*)(void))0x2001086u)
#define timeout_add     ((uint32_t (*)(void (*)(void *), uint32_t))0x1e25ea6u) /* one-shot, ms; 0 = failed */
#define post_key        ((void (*)(uint32_t))0x1e0076au)
#define orig_usb_switch ((void (*)(uint32_t, uint32_t))0x1e006c4u)
#endif

/* USB controller registers (MUSB layout) */
#define REG_POWER        1u
#define REG_FRAME_L      12u
#define REG_FRAME_H      13u
#define POWER_EN_SUSPEND 0x01u
#define POWER_SUSPENDED  0x02u
#define POWER_RESUME     0x04u

#define MODE_IDLE        7u
#define EV_CONNECT       20u
#define SUSPEND_TICKS    4u   /* 6-8 ms without a new USB frame (1 ms each) = PC sleeps */
#define RESUME_TICKS     6u   /* 10-12 ms resume signal; USB allows 1-15 ms */
#define POLL_MS          50u
#define GOOD_POLLS       10u  /* bus running for 0.5 s */
#define MAX_POLLS        300u /* give up after 15 s and switch like stock */
#define SPIN_LIMIT       400000u

static void wait_ticks(uint32_t ticks)
{
    uint32_t start = T0_TICK_2MS;
    for (uint32_t spins = 0u; spins < SPIN_LIMIT; ++spins) {
        uint32_t now = T0_TICK_2MS;
        if ((now >= start ? now - start : now + 500u - start) >= ticks)
            return;
    }
}

static uint32_t usb_frame(void)
{
    irq_lock();
    uint32_t f = usb_reg_read(REG_FRAME_L);
    f |= usb_reg_read(REG_FRAME_H) << 8;
    irq_unlock();
    return f;
}

static void set_power(uint32_t val)
{
    irq_lock();
    usb_reg_write(REG_POWER, val);
    irq_unlock();
}

static int usb_configured(void)
{
    uint32_t hdl = USB_HDL_PTR;
    return (USB_CON0_REG & 4u) != 0u && hdl != 0u && USB_STATE_BYTE(hdl) == 4u;
}

/* Signals resume if the PC sleeps and allowed this receiver to wake it. Returns 1 if it did. */
static int wake_pc(void)
{
    if (!usb_configured() || USB_WAKE_BYTE(USB_HDL_PTR) != 2u)
        return 0;

    uint32_t frame = usb_frame();
    wait_ticks(SUSPEND_TICKS);
    if (usb_frame() != frame)
        return 0;

    irq_lock();
    uint32_t power = usb_reg_read(REG_POWER) & ~(POWER_SUSPENDED | POWER_RESUME);
    irq_unlock();

    /* The controller only drives resume from its suspend state, which stock leaves disabled */
    set_power(power | POWER_EN_SUSPEND);
    wait_ticks(SUSPEND_TICKS);
    int asleep = usb_frame() == frame;
    if (asleep) {
        set_power(power | POWER_EN_SUSPEND | POWER_RESUME);
        wait_ticks(RESUME_TICKS);
    }
    set_power(power);

    WAKE_FRAME = (uint16_t)frame;
    WAKE_POLLS = 0u;
    WAKE_GOOD = 0u;
    return asleep;
}

/* Returns 1 once the PC has run the bus for a while, or did not answer in time. */
static int pc_awake_or_timeout(void)
{
    uint32_t frame = usb_frame();
    if (usb_configured() && frame != WAKE_FRAME)
        WAKE_GOOD = (uint8_t)(WAKE_GOOD + 1u);
    else
        WAKE_GOOD = 0u;
    WAKE_FRAME = (uint16_t)frame;
    WAKE_POLLS = (uint16_t)(WAKE_POLLS + 1u);
    return WAKE_GOOD >= GOOD_POLLS || WAKE_POLLS >= MAX_POLLS;
}

/* Timer task: only re-posts the connect event, so all the work stays in the event task. */
static void wake_poll_cb(void *priv)
{
    (void)priv;
    WAKE_TIMER = 0u;
    if (WAKE_WAIT != 0u && LINK_STATE != 3u)
        post_key(EV_CONNECT);
}

/* Hooked at 0x1e06eb2, the USB mode switch for connect (ev 20) and disconnect (ev 21, mode 7). */
void usb_switch_hook(uint32_t mode, uint32_t force)
{
    if (mode != MODE_IDLE && USB_MODE == MODE_IDLE) {
        int wait = WAKE_WAIT != 0u ? !pc_awake_or_timeout() : wake_pc();
        if (wait) {
            WAKE_WAIT = 1u;
            if (WAKE_TIMER != 0u)
                return;
            WAKE_TIMER = 1u;
            if (timeout_add(wake_poll_cb, POLL_MS) != 0u)
                return;
            WAKE_TIMER = 0u;
        }
    }
    WAKE_WAIT = 0u;
    orig_usb_switch(mode, force);
}
