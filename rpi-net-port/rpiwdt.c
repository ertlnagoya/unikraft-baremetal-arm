/* rpiwdt.c — return a stalled bare-metal system to Linux with the Raspberry Pi 5 watchdog (BCM2712 PM) (P4)
 *
 * CONFIG_APPRPINET_RPIWDT. Bare metal (KVM_VMM_RPI) only. In the Pi 5 DT it is soc@107c000000/watchdog@7d200000
 * (compatible "brcm,bcm2712-pm", CPU address 0x107d200000). Registers follow Linux bcm2835_wdt.c:
 * put the remaining time in PM_WDOG (0x24) (units of 1/65536 s, 20 bits, max about 16 seconds) and set WRCFG of PM_RSTC (0x1c) to
 * FULL_RESET, and on timeout the whole system is reset. Writes need the key 0x5a in the upper 8 bits.
 * Armed for RPIWDT_SECONDS seconds early in boot (platform init stage), and extended by calling rpiwdt_kick()
 * in the main loop (every second). If anything stalls (driver setup, interrupt storm, etc.) it is reset on timeout, and
 * since tryboot is one-shot, the firmware boots Linux normally. Nobody has to power-cycle it
 */
#include <uk/init.h>
#include <uk/print.h>

#define PM_BASE			0x107d200000UL
#define PM_RSTC			0x1c
#define PM_WDOG			0x24
#define PM_PASSWORD		0x5a000000U
#define PM_WDOG_TIME_SET	0x000fffffU
#define PM_RSTC_WRCFG_CLR	0xffffffcfU
#define PM_RSTC_WRCFG_FULL_RESET 0x00000020U
#define RPIWDT_SECONDS		15
#define WDOG_TICKS(s)		((unsigned int)(s) << 16)

static volatile unsigned int *const pm = (volatile unsigned int *)PM_BASE;
static int rpiwdt_on;

void rpiwdt_kick(void)
{
	if (rpiwdt_on)
		pm[PM_WDOG / 4] = PM_PASSWORD | (WDOG_TICKS(RPIWDT_SECONDS) & PM_WDOG_TIME_SET);
}

/* Remaining time (units of 1/65536 s. For diagnosis) */
unsigned int rpiwdt_left(void)
{
	return pm[PM_WDOG / 4] & PM_WDOG_TIME_SET;
}

static int rpiwdt_init(struct uk_init_ctx *ictx __unused)
{
	unsigned int cur;

	rpiwdt_on = 1;
	rpiwdt_kick();
	cur = pm[PM_RSTC / 4];
	pm[PM_RSTC / 4] = PM_PASSWORD | (cur & PM_RSTC_WRCFG_CLR) | PM_RSTC_WRCFG_FULL_RESET;
	__asm__ __volatile__("dsb sy" ::: "memory");
	uk_pr_info("rpiwdt: armed, %d s\n", RPIWDT_SECONDS);
	return 0;
}

/* Before rpirng.c and rp1gem.c (so we can return even if rp1gem.c setup stalls) */
uk_plat_initcall_prio(rpiwdt_init, 0, UK_PRIO_EARLIEST);
