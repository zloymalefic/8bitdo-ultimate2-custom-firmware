/*
 * 8BitDo Ultimate 2 Bluetooth 2.4G Receiver (JieLi BR22, stock public v1.03)
 * USB remote wakeup: turning the controller on wakes a sleeping PC.
 *
 * Stock never notices that the PC sleeps and never signals resume. It re-enumerates whenever the
 * controller connects or disconnects, and if the PC sleeps, its permission to wake it is lost.
 *
 * While the PC sleeps and has given that permission, this hook postpones the change of the USB
 * mode until the PC has run the USB bus for a while. When the controller connects, it signals
 * resume first. Then the gamepad always re-enumerates, even if USB was kept in its mode, so that
 * the controller goes through the same start as after a normal connect.
 *
 * Without permission it behaves exactly like stock. That matters while the PC is awake, too:
 * Windows suspends an idle receiver to save power, which looks the same from here.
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
#define WAKE_WAIT       (*(volatile uint8_t  *)0x4c08u) /* WAIT_*, the postponed mode switch; written by the event task only */
#define WAKE_TIMER      (*(volatile uint8_t  *)0x4c09u) /* a poll timer is pending */
#define WAKE_GOOD       (*(volatile uint8_t  *)0x4c0au) /* polls in a row with a running USB bus */
#define WAKE_FRAME      (*(volatile uint16_t *)0x4c0cu) /* USB frame number at the last poll */
#define WAKE_POLLS      (*(volatile uint16_t *)0x4c0eu) /* polls so far, see pc_awake() */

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
#define EV_DISCONNECT    21u
#define LINK_OFF         3u
#define WAIT_NONE        0u
#define WAIT_ON          1u   /* the controller is on, still to switch to its mode */
#define WAIT_OFF         2u   /* the controller is off, still to switch to idle */
#define SUSPEND_TICKS    4u   /* 6-8 ms without a new USB frame (1 ms each) = PC sleeps */
#define RESUME_TICKS     6u   /* 10-12 ms resume signal; USB allows 1-15 ms */
#define POLL_MS          50u
#define GOOD_POLLS       10u  /* bus running for 0.5 s */
#define MAX_POLLS        300u /* 15 s: switch anyway */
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

/* The USB frame number stands still. */
static int pc_asleep(void)
{
    if (!usb_configured())
        return 0;
    uint32_t frame = usb_frame();
    wait_ticks(SUSPEND_TICKS);
    return usb_frame() == frame;
}

static int wake_allowed(void)
{
    return USB_WAKE_BYTE(USB_HDL_PTR) == 2u;
}

/* Call only while the PC sleeps and allows it */
static void signal_resume(void)
{
    irq_lock();
    uint32_t power = usb_reg_read(REG_POWER) & ~(POWER_SUSPENDED | POWER_RESUME);
    irq_unlock();

    /* The controller only drives resume from its suspend state, which stock leaves disabled */
    set_power(power | POWER_EN_SUSPEND);
    if (pc_asleep()) {
        set_power(power | POWER_EN_SUSPEND | POWER_RESUME);
        wait_ticks(RESUME_TICKS);
    }
    set_power(power);
}

/* Returns 1 once the PC has run the bus for a while, or did not manage to in time. With the
 * controller off, the time only counts while the bus runs: the PC may sleep for days. */
static int pc_awake(uint8_t wait)
{
    uint32_t frame = usb_frame();
    int running = frame != WAKE_FRAME;
    WAKE_FRAME = (uint16_t)frame;
    WAKE_GOOD = running && usb_configured() ? (uint8_t)(WAKE_GOOD + 1u) : 0u;
    if (running || wait == WAIT_ON)
        WAKE_POLLS = (uint16_t)(WAKE_POLLS + 1u);
    return WAKE_GOOD >= GOOD_POLLS || WAKE_POLLS >= MAX_POLLS;
}

/* Timer task: only re-posts the event, so all the work stays in the event task. */
static void wake_poll_cb(void *priv)
{
    (void)priv;
    WAKE_TIMER = 0u;
    if (WAKE_WAIT == WAIT_ON && LINK_STATE != LINK_OFF)
        post_key(EV_CONNECT);
    else if (WAKE_WAIT == WAIT_OFF && LINK_STATE == LINK_OFF)
        post_key(EV_DISCONNECT);
}

/* Returns 0 if there is no timer. Then the switch cannot be postponed. */
static int postpone(uint8_t wait)
{
    WAKE_WAIT = wait;
    if (WAKE_TIMER != 0u)
        return 1;
    WAKE_TIMER = 1u;
    if (timeout_add(wake_poll_cb, POLL_MS) != 0u)
        return 1;
    WAKE_TIMER = 0u;
    return 0;
}

/* Hooked at 0x1e06eb2, the USB mode switch for connect (ev 20) and disconnect (ev 21, mode 7). */
void usb_switch_hook(uint32_t mode, uint32_t force)
{
    uint8_t wait = mode == MODE_IDLE ? WAIT_OFF : WAIT_ON;
    uint8_t before = WAKE_WAIT;
    int now;

    if (before == wait) {
        now = pc_awake(wait);
    } else if (mode == USB_MODE && (before == WAIT_NONE || wait == WAIT_OFF)) {
        now = 1; /* nothing to switch */
    } else {
        int asleep = pc_asleep() && wake_allowed();
        now = before == WAIT_NONE && !asleep;
        if (!now) {
            if (asleep && wait == WAIT_ON)
                signal_resume();
            WAKE_FRAME = (uint16_t)usb_frame();
            WAKE_GOOD = 0u;
            WAKE_POLLS = 0u;
        }
    }
    if (!now && postpone(wait))
        return;

    WAKE_WAIT = WAIT_NONE;
    if (before != WAIT_NONE && wait == WAIT_ON && mode == USB_MODE)
        force = 1u;
    orig_usb_switch(mode, force);
}
