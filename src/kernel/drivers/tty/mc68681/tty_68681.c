
#include <stdint.h>

#include <errno.h>
#include <fcntl.h>
#include <signal.h>

#include <sys/stat.h>
#include <sys/ioc_tty.h>
#include <bits/macros.h>
#include <attributes.h>

#include <asm/irqs.h>
#include <kernel/time.h>
#include <kernel/printk.h>
#include <kernel/drivers.h>
#include <kernel/syscall.h>
#include <kernel/irq/bh.h>
#include <kernel/irq/action.h>
#include <kernel/fs/vfs.h>
#include <kernel/proc/timer.h>
#include <kernel/proc/signal.h>
#include <kernel/proc/scheduler.h>
#include <kernel/utils/ringbuffer.h>


// Kernel Driver Definition
int tty_68681_init(void);
int tty_68681_open(devminor_t minor, int access);
int tty_68681_close(devminor_t minor);
ssize_t tty_68681_read(devminor_t minor, off_t offset, struct iovec_iter *iter);
ssize_t tty_68681_write(devminor_t minor, off_t offset, struct iovec_iter *iter);
int tty_68681_ioctl(devminor_t minor, unsigned int request, struct iovec_iter *iter, uid_t uid);
int tty_68681_poll(devminor_t minor, int events);
off_t tty_68681_seek(devminor_t minor, off_t position, int whence, off_t offset);

struct driver tty_68681_driver = {
	"mc68681",
	tty_68681_init,
	tty_68681_open,
	tty_68681_close,
	tty_68681_read,
	tty_68681_write,
	tty_68681_ioctl,
	tty_68681_poll,
	tty_68681_seek,
};

void tty_68681_tx_safe_mode(void);

#if defined(CONFIG_TTY_68681_CLOCKSOURCE)

/// The value loaded into the 16-bit counter register
#define TTY_68681_CLOCK_COUNTER_LOAD	0x480	// equals 10 milliseconds
/// Each time the counter hardware counter expires, the cycle count will be
/// incremented, and when that cycle count reaches MAX_CYCLES, it will wrap to 0
/// Since the MC68681 counter cannot be read while running, this value stands in
/// for a timestamp counter value. The `update_time` function must be called more
/// often than this time to avoid losing track of cycles, while also being low
/// enough that we can do 32-bit operations on nanosecond values without overflowing
#define TTY_68681_CLOCK_MAX_CYCLES	60
/// The quality rating of this clock (100 is average/good)
#define TTY_68681_CLOCK_RATING		100

cycles_t tty_68681_read_clock(struct clocksource *clk);
nanos_t tty_68681_cycles_to_nanos(struct clocksource *clk, cycles_t cycles);

struct clocksource tty_68681_clock = {
	"mc68681 timer",
	TTY_68681_CLOCK_RATING,
	TTY_68681_CLOCK_MAX_CYCLES,
	tty_68681_read_clock,
	tty_68681_cycles_to_nanos,
};

#endif

// MC68681 Register Addresses
#define DUART_REG_BASE 	CONFIG_TTY_68681_BASE 
#define MR1A_MR2A_ADDR			((volatile uint8_t *) DUART_REG_BASE + 0x00)
#define SRA_RD_ADDR			((volatile uint8_t *) DUART_REG_BASE + 0x02)
#define CSRA_WR_ADDR			((volatile uint8_t *) DUART_REG_BASE + 0x02)
#define CRA_WR_ADDR			((volatile uint8_t *) DUART_REG_BASE + 0x04)
#define TBA_WR_ADDR			((volatile uint8_t *) DUART_REG_BASE + 0x06)
#define RBA_RD_ADDR			((volatile uint8_t *) DUART_REG_BASE + 0x06)

#define MR1B_MR2B_ADDR			((volatile uint8_t *) DUART_REG_BASE + 0x10)
#define SRB_RD_ADDR			((volatile uint8_t *) DUART_REG_BASE + 0x12)
#define CSRB_WR_ADDR			((volatile uint8_t *) DUART_REG_BASE + 0x12)
#define CRB_WR_ADDR			((volatile uint8_t *) DUART_REG_BASE + 0x14)
#define TBB_WR_ADDR			((volatile uint8_t *) DUART_REG_BASE + 0x16)
#define RBB_RD_ADDR			((volatile uint8_t *) DUART_REG_BASE + 0x16)

#define ACR_WR_ADDR			((volatile uint8_t *) DUART_REG_BASE + 0x08)

#define CTUR_WR_ADDR			((volatile uint8_t *) DUART_REG_BASE + 0x0C)
#define CTLR_WR_ADDR			((volatile uint8_t *) DUART_REG_BASE + 0x0E)
#define START_RD_ADDR			((volatile uint8_t *) DUART_REG_BASE + 0x1C)
#define STOP_RD_ADDR			((volatile uint8_t *) DUART_REG_BASE + 0x1E)

#define IPCR_RD_ADDR			((volatile uint8_t *) DUART_REG_BASE + 0x08)
#define OPCR_WR_ADDR			((volatile uint8_t *) DUART_REG_BASE + 0x1A)
#define INPUT_RD_ADDR			((volatile uint8_t *) DUART_REG_BASE + 0x1A)
#define OUT_SET_ADDR			((volatile uint8_t *) DUART_REG_BASE + 0x1C)
#define OUT_RESET_ADDR			((volatile uint8_t *) DUART_REG_BASE + 0x1E)

#define ISR_RD_ADDR			((volatile uint8_t *) DUART_REG_BASE + 0x0A)
#define IMR_WR_ADDR			((volatile uint8_t *) DUART_REG_BASE + 0x0A)
#define IVR_WR_ADDR			((volatile uint8_t *) DUART_REG_BASE + 0x18)


// MC68681 Command Numbers
#define CMD_RESET_MR			0x10
#define CMD_RESET_RX			0x20
#define CMD_RESET_TX			0x30
#define CMD_RESET_ERROR			0x40
#define CMD_RESET_BREAK			0x50
#define CMD_ENABLE_TX_RX		0x05
#define CMD_ENABLE_RX			0x01
#define CMD_DISABLE_RX			0x02
#define CMD_ENABLE_TX			0x04
#define CMD_DISABLE_TX			0x08
#define CMD_START_BREAK			0x60
#define CMD_STOP_BREAK			0x70


// MC68681 Default Configuration Values
#define MR1A_MODE_A_REG_1_CONFIG	0b10010011	// RxRTS Enabled, 8 bits, No Parity
#define MR2A_MODE_A_REG_2_CONFIG	0b00000111	// Normal mode, CTS Disabled, 1 stop bit
//#define CSRA_CLK_SELECT_REG_A_CONFIG	0b10111011	// 9600 bps @ 3.6864MHz (19200 @ 7.3728 MHz)
//#define ACR_AUX_CONTROL_REG_CONFIG	0b11111000	// Set2, External Clock / 16, IRQs disabled except IP3
#define CSRA_CLK_SELECT_REG_A_CONFIG	0b11001100	// 38400 bps @ 3.6864MHz
#define ACR_AUX_CONTROL_REG_CONFIG	0b01111000	// Set1, External Clock / 16, IRQs disabled except IP3


// Status Register Bits (SRA/SRB)
#define SR_RECEIVED_BREAK		0x80
#define SR_FRAMING_ERROR		0x40
#define SR_PARITY_ERROR			0x20
#define SR_OVERRUN_ERROR		0x10
#define SR_TX_EMPTY			0x08
#define SR_TX_READY			0x04
#define SR_RX_FULL			0x02
#define SR_RX_READY			0x01


// Interrupt Status/Mask Bits (ISR/IVR)
#define ISR_INPUT_CHANGE		0x80
#define ISR_CH_B_BREAK_CHANGE		0x40
#define ISR_CH_B_RX_READY_FULL		0x20
#define ISR_CH_B_TX_READY		0x10
#define ISR_TIMER_CHANGE		0x08
#define ISR_CH_A_BREAK_CHANGE		0x04
#define ISR_CH_A_RX_READY_FULL		0x02
#define ISR_CH_A_TX_READY		0x01

#define ISR_S_BREAK_CHANGE		0x04
#define ISR_S_RX_READY_FULL		0x02
#define ISR_S_TX_READY			0x01


#define TTY_INT_VECTOR			CONFIG_TTY_68681_INTVEC

#define CH_A				0
#define CH_B				1

#define ASSERT_CTS(channel)		(*OUT_SET_ADDR = (channel)->ports->ctsbit)
#define DEASSERT_CTS(channel)		(*OUT_RESET_ADDR = (channel)->ports->ctsbit)


struct channel_ports {
	volatile uint8_t *port_config;
	volatile uint8_t *clock_config;
	volatile uint8_t *status;
	volatile uint8_t *command;
	volatile uint8_t *send;
	volatile uint8_t *recv;
	char ctsbit;
	//char padding[3];
};

const struct channel_ports channel_a_ports = {
	MR1A_MR2A_ADDR,
	CSRA_WR_ADDR,
	SRA_RD_ADDR,
	CRA_WR_ADDR,
	TBA_WR_ADDR,
	RBA_RD_ADDR,
	0x01,
};

const struct channel_ports channel_b_ports = {
	MR1B_MR2B_ADDR,
	CSRB_WR_ADDR,
	SRB_RD_ADDR,
	CRB_WR_ADDR,
	TBB_WR_ADDR,
	RBB_RD_ADDR,
	0x02,
};


struct serial_channel {
	struct ringbuffer rx;
	struct ringbuffer tx;
	const struct channel_ports *ports;
	int opens;
	int open_mode;
	char error;
	char rx_ready;
	char bh_num;
};

static struct serial_channel channels[2];

#if defined(CONFIG_TTY_68681_CLOCKSOURCE)

// NOTE this is forced to a floating point number for the calculation and then back to a 32-bit int,
// which should be able to hold this value comfortably. Without the float conversion, the compiler
// will not generate an accurate number. No floating point operations should be performed at runtime
#define TTY_68681_CYCLES_TO_NANOS		(uint32_t) ((double) TTY_68681_CLOCK_COUNTER_LOAD * 16 * 2 * NANOS_PER_SECOND / 3686400)

static char handle_timer = 0;
static uint16_t clock_cycles = 0;

#endif

static inline void config_serial_channel(struct serial_channel *channel)
{
	channel->opens = 0;
	channel->open_mode = 0;
	channel->error = 0;
	channel->rx_ready = 0;
	channel->bh_num = BH_TTY;

	// Reset channel A serial port
	*channel->ports->command = CMD_RESET_MR;
	NOP();
	*channel->ports->command = CMD_RESET_TX;
	NOP();
	*channel->ports->command = CMD_RESET_RX;
	NOP();

	// Configure serial port
	*channel->ports->port_config = MR1A_MODE_A_REG_1_CONFIG;
	*channel->ports->port_config = MR2A_MODE_A_REG_2_CONFIG;
	*channel->ports->clock_config = CSRA_CLK_SELECT_REG_A_CONFIG;
}

static inline int tty_68681_getchar_buffered(struct serial_channel *channel)
{
	short saved_status;
	LOCK(saved_status);

	// TODO maybe this should return some kind of error, like -1
	while (_buf_is_empty(&channel->rx)) {
		asm volatile("");
	}
	int ch = _buf_get_char(&channel->rx);

	if (_buf_free_space(&channel->rx) >= 100) {
		ASSERT_CTS(channel);
	}

	UNLOCK(saved_status);
	return ch;
}


static inline int tty_68681_putchar_direct(struct serial_channel *channel, int ch)
{
	short saved_status;
	LOCK(saved_status);

	*channel->ports->command = CMD_ENABLE_TX;
	while (!(*channel->ports->status & SR_TX_READY)) {}
	*channel->ports->send = (unsigned char) ch;

	UNLOCK(saved_status);
	return ch;
}

static inline int tty_68681_putchar_buffered(struct serial_channel *channel, int ch)
{
	short saved_status;
	LOCK(saved_status);

	// TODO this timelimit is because of an issue on boot where it will lock up before interrupts are enabled because the buffer is full
	for (int i = 0; _buf_is_full(&channel->tx) && i < 10000; i++) {
		asm volatile("");
	}

	_buf_put_char(&channel->tx, (unsigned char) ch);

	// Enable the transmitter
	*channel->ports->command = CMD_ENABLE_TX;

	UNLOCK(saved_status);
	return ch;
}

static void tty_68681_process_input(__unused void *_unused)
{
	#if defined(CONFIG_TTY_68681_CLOCKSOURCE)
	if (handle_timer) {
		handle_timer = 0;
		update_time();
	}
	#endif

	for (short i = 0; i < 2; i++) {
		if (channels[i].rx_ready) {
			channels[i].rx_ready = 0;
			resume_blocked_procs(VFS_POLL_READ, NULL, DEVNUM(DEVMAJOR_TTY68681, i));

			request_bh_run(channels[i].bh_num);

			// TODO this isn't needed now, since the assert in getchar handles this, but once we have the tty subsystem this might be needed
			//if (_buf_is_empty(&channels[i].rx)) {
			//	ASSERT_CTS(&channels[i]);
			//}
		}

		// Resume any blocked processes once the transmit buffer has been emptied
		if (_buf_is_empty(&channels[i].tx)) {
			// TODO this fixes the bug where processes wouldn't wake up if they blocked on send,
			// but a more generic solution would be nice, or a nicer way of waking up processes
			resume_blocked_procs(VFS_POLL_WRITE, NULL, DEVNUM(DEVMAJOR_TTY68681, i));
			resume_blocked_procs(VFS_POLL_WRITE, NULL, DEVNUM(DEVMAJOR_TTY, i));
		}
	}
}

static inline void handle_channel_io(register char isr, register devminor_t minor)
{
	uint8_t byte;
	int count = 0;

	// The ISR bits for channel A and B are the same but separated by 4 bits in the same register
	if (minor == CH_B) {
		isr >>= 4;
	}

	if (isr & ISR_S_RX_READY_FULL) {
		uint8_t status;
		for (count = 0; count < 100; count++) {
			status = *channels[minor].ports->status;
			if (!(status & SR_RX_READY)) {
				break;
			}
			if (status & (SR_RECEIVED_BREAK | SR_FRAMING_ERROR | SR_PARITY_ERROR | SR_OVERRUN_ERROR)) {
				channels[minor].error = 1;
				*channels[minor].ports->command = CMD_RESET_ERROR;
				if (status & SR_RECEIVED_BREAK) {
					*channels[minor].ports->command = CMD_RESET_BREAK;
				}
				byte = *channels[minor].ports->recv;
			} else {
				// TODO this is kinda bad, but I want to see if the buf full condition is a problem
				byte = *channels[minor].ports->recv;

				if (_buf_is_full(&channels[minor].rx)) {
					#if defined(CONFIG_TTY_68681_GPIO_LEDS)
					*OUT_SET_ADDR = 0x10;
					#endif
					break;
				}
				_buf_put_char(&channels[minor].rx, byte);
			}
		}

		#if defined(CONFIG_TTY_68681_GPIO_LEDS)
		if (count >= 100) {
			*OUT_SET_ADDR = 0x20;
			//printk("failed reading\n");
		}
		#endif

		if (_buf_free_space(&channels[minor].rx) < 10) {
			DEASSERT_CTS(&channels[minor]);
			#if defined(CONFIG_TTY_68681_GPIO_LEDS)
			*OUT_SET_ADDR = 0x40;
			#endif
		}

		channels[minor].rx_ready = 1;
		request_bh_run(BH_TTY68681);
	}


	if (isr & ISR_S_TX_READY) {
		int ch = _buf_get_char(&channels[minor].tx);
		if (ch != -1) {
			*channels[minor].ports->send = (unsigned char) ch;
		} else {
			// Disable the channel A transmitter if empty
			if (*channels[minor].ports->status & SR_TX_EMPTY) {
				*channels[minor].ports->command = CMD_DISABLE_TX;
			}
			// Run the bottom half to wake up any processes blocked on writing
			request_bh_run(BH_TTY68681);
		}
	}
}

void handle_serial_irq(void)
{
	#if defined(CONFIG_TTY_68681_GPIO_LEDS)
	// TODO this is for debugging to tell me when the handler exits
	*OUT_SET_ADDR = 0x08;
	#endif

	register char isr = *ISR_RD_ADDR;

	for (devminor_t i = 0; i < 2; i++) {
		handle_channel_io(isr, i);
	}


	if (isr & ISR_TIMER_CHANGE) {
		// Clear the interrupt bit by reading the stop address
		register volatile uint8_t reset = *STOP_RD_ADDR;
		reset;	// make the compiler happy

		#if defined(CONFIG_TTY_68681_CLOCKSOURCE)
		clock_cycles += 1;
		if (clock_cycles >= TTY_68681_CLOCK_MAX_CYCLES) {
			clock_cycles = 0;
		}

		handle_timer = 1;
		request_bh_run(BH_TTY68681);
		#endif
	}

	if (isr & ISR_INPUT_CHANGE) {
		// Reading from the IPCR register will clear the interrupt
		register volatile uint8_t status = *IPCR_RD_ADDR;
		status;	// make the compiler happy

		/*
		tty_68681_tx_safe_mode();
		asm(
		"move.l	#0, %a0\n"
		"movec	%a0, %vbr\n"
		"move.l	#0x20, %a0\n"
		"jmp	(%a0)\n"
		);

		//if (status & 0x03) {
		//	tty_68681_putchar_buffered('!');
		//	TRACE_ON();
		//}
		//else if (!(status & 0x03)) {
		//	TRACE_OFF();
		//}

		// TODO commenting out because with the context switch, this code doesn't work correctly
		printk("%x\n", status);

		if (*INPUT_RD_ADDR & 0x08) {
			asm(
			"move.w	(%a5), %d0\n"
			"not.w	%d0\n"
			"and.w	#0x8000, %d0\n"
			"or.w	%d0, (%a5)\n"
			);
		}
		//TRACE_ON();
		*/
	}

	#if defined(CONFIG_TTY_68681_GPIO_LEDS)
	// TODO this is for debugging to tell me when the handler exits
	*OUT_RESET_ADDR = 0x08;
	#endif
}

void tty_68681_tx_safe_mode(void)
{
	DISABLE_IRQS();

	*CRA_WR_ADDR = CMD_RESET_MR;

	// Configure channel A serial port
	*MR1A_MR2A_ADDR = MR1A_MODE_A_REG_1_CONFIG;
	*MR1A_MR2A_ADDR = MR2A_MODE_A_REG_2_CONFIG;
	*CSRA_WR_ADDR = CSRA_CLK_SELECT_REG_A_CONFIG;
	*ACR_WR_ADDR = ACR_AUX_CONTROL_REG_CONFIG;

	*IMR_WR_ADDR = 0;
	*CRA_WR_ADDR = CMD_ENABLE_TX_RX;

	*OPCR_WR_ADDR = 0x00;
	#if defined(CONFIG_TTY_68681_GPIO_LEDS)
	*OUT_SET_ADDR = 0xF0;
	#endif

	// This slight delay prevents garbled output being sent during the welcome message
	inline_delay(10);

	ASSERT_CTS(&channels[CH_A]);
}

void tty_68681_normal_mode(void)
{
	// Reset everything
	*CRA_WR_ADDR = CMD_RESET_TX;
	NOP();
	*CRA_WR_ADDR = CMD_RESET_RX;
	NOP();
	*CRA_WR_ADDR = CMD_RESET_ERROR;
	NOP();
	*CRA_WR_ADDR = CMD_RESET_BREAK;
	NOP();

	*CRB_WR_ADDR = CMD_RESET_TX;
	NOP();
	*CRB_WR_ADDR = CMD_RESET_RX;
	NOP();
	*CRB_WR_ADDR = CMD_RESET_ERROR;
	NOP();
	*CRB_WR_ADDR = CMD_RESET_BREAK;
	NOP();

	inline_delay(20);

	// Configure baud rate set and clock source
	*ACR_WR_ADDR = ACR_AUX_CONTROL_REG_CONFIG;

	config_serial_channel(&channels[CH_A]);
	config_serial_channel(&channels[CH_B]);
	channels[CH_B].bh_num = BH_SLIP;

	#if defined(CONFIG_TTY_68681_CLOCKSOURCE)
	// Configure timer
	*CTUR_WR_ADDR = TTY_68681_CLOCK_COUNTER_LOAD >> 8;
	*CTLR_WR_ADDR = (uint8_t) TTY_68681_CLOCK_COUNTER_LOAD;
	clock_cycles = 0;
	#endif

	// Enable interrupts
	*IVR_WR_ADDR = TTY_INT_VECTOR;
	*IMR_WR_ADDR = 0
		#if defined(CONFIG_TTY_68681_CLOCKSOURCE)
		| ISR_TIMER_CHANGE
		#endif
		| ISR_INPUT_CHANGE
		| ISR_CH_A_RX_READY_FULL | ISR_CH_A_TX_READY
		| ISR_CH_B_RX_READY_FULL | ISR_CH_B_TX_READY;

	// Register the interrupt handler with the kernel for the irq number we configured the device for above
	request_irq(TTY_INT_VECTOR, handle_serial_irq, 0);
	enable_irq(TTY_INT_VECTOR);

	#if defined(CONFIG_TTY_68681_GPIO_LEDS)
	// Flash LEDs briefly at boot
	*OPCR_WR_ADDR = 0x00;
	*OUT_SET_ADDR = 0xF0;
	*OUT_RESET_ADDR = 0xF0;
	#endif

	// This slight delay prevents garbled output being sent during the welcome message
	inline_delay(10);

	*CRA_WR_ADDR = CMD_ENABLE_RX;
	ASSERT_CTS(&channels[CH_A]);
	*CRB_WR_ADDR = CMD_ENABLE_RX;
	ASSERT_CTS(&channels[CH_B]);
}


void tty_68681_preinit(void)
{
	_buf_init(&channels[CH_A].rx, 0);
	_buf_init(&channels[CH_A].tx, 0);
	channels[CH_A].ports = &channel_a_ports;

	_buf_init(&channels[CH_B].rx, 0);
	_buf_init(&channels[CH_B].tx, 0);
	channels[CH_B].ports = &channel_b_ports;

	tty_68681_tx_safe_mode();
}

////// Kernel Clock Driver Interface //////

#if defined(CONFIG_TTY_68681_CLOCKSOURCE)

cycles_t tty_68681_read_clock(__unused struct clocksource *clk)
{
	return clock_cycles;
}

nanos_t tty_68681_cycles_to_nanos(__unused struct clocksource *clk, cycles_t cycles)
{
	// NOTE the TTY_68681_CLOCK_MAX_CYCLES value is selected to never overflow a 32-bit number
	// so we can convert the cycles to 32-bit and speed this calculation up
	return (nanos_t) ((uint32_t) cycles * TTY_68681_CYCLES_TO_NANOS);
}

#endif

////// Kernel Character Driver Interface //////

static inline struct serial_channel *from_minor_dev(device_t minor)
{
	switch (minor) {
		case 0:
			return &channels[CH_A];
		case 1:
			return &channels[CH_B];
		default:
			return NULL;
	}
}

int tty_68681_init(void)
{
	int error;

	tty_68681_normal_mode();

	#if defined(CONFIG_TTY_68681_CLOCKSOURCE)
	register_clock(&tty_68681_clock);
	#endif

	error = register_driver(DEVMAJOR_TTY68681, &tty_68681_driver);
	if (error < 0) {
		return error;
	}

	register_bh(BH_TTY68681, tty_68681_process_input, NULL);
	enable_bh(BH_TTY68681);
	return 0;
}

int tty_68681_open(devminor_t minor, int mode)
{
	struct serial_channel *channel = from_minor_dev(minor);

	if (!channel) {
		return -ENODEV;
	}
	if (!mode) {
		return -EBUSY;
	}
	if (channel->opens != 0 && ((channel->open_mode & O_EXCL) || (mode & O_EXCL))) {
		return -EBUSY;
	}
	channel->opens++;
	channel->open_mode = mode;
	return 0;
}

int tty_68681_close(devminor_t minor)
{
	struct serial_channel *channel = from_minor_dev(minor);

	if (!channel) {
		return -ENODEV;
	}
	channel->opens--;
	channel->open_mode = 0;
	return 0;
}

ssize_t tty_68681_read(devminor_t minor, __unused off_t offset, struct iovec_iter *iter)
{
	size_t size = iovec_iter_remaining(iter);
	size_t remain = size;
	struct serial_channel *channel = from_minor_dev(minor);

	if (!channel) {
		return -ENODEV;
	}

	if (channel->error) {
		return -EIO;
	}

	for (; remain > 0; remain--) {
		if (_buf_is_empty(&channel->rx)) {
			// Suspend the process only if we haven't read any data yet
			if (size == remain && !(channel->open_mode & O_NONBLOCK)) {
				suspend_current_syscall(VFS_POLL_READ);
			}
			return size - remain;
		}
		copy_uint8_into_iter(iter, (uint8_t) tty_68681_getchar_buffered(channel));
	}
	return size;
}

ssize_t tty_68681_write(devminor_t minor, __unused off_t offset, struct iovec_iter *iter)
{
	size_t size = iovec_iter_remaining(iter);
	size_t remain = size;
	struct serial_channel *channel = from_minor_dev(minor);

	if (!channel) {
		return -ENODEV;
	}

	// TODO with this method, each write's size must always be smaller than buffer size
	if ((size_t) _buf_free_space(&channel->tx) < size) {
		if (!(channel->open_mode & O_NONBLOCK)) {
			suspend_current_syscall(VFS_POLL_WRITE);
		}
		return 0;
	}

	for (; remain > 0; remain--) {
		tty_68681_putchar_buffered(channel, copy_uint8_out_of_iter(iter));
	}
	return size;
}

int tty_68681_ioctl(devminor_t minor, unsigned int request, struct iovec_iter *iter, __unused uid_t uid)
{
	struct serial_channel *channel = from_minor_dev(minor);

	if (!channel) {
		return -ENODEV;
	}

	switch (request) {
		#if defined(CONFIG_TTY_68681_GPIO_LEDS)
		case TSETLEDS: {
			int leds;
			memcpy_out_of_iter(iter, &leds, sizeof(int));
			leds &= 0x03;
			debug_leds_reset((uint8_t) ~leds);
			debug_leds_set((uint8_t) leds);
			return 0;
		}
		#endif
		default:
			break;
	}
	return -EINVAL;
}

int tty_68681_poll(devminor_t minor, int events)
{
	int revents = 0;
	struct serial_channel *channel = from_minor_dev(minor);

	if ((events & VFS_POLL_READ) && channel->opens > 0 && !_buf_is_empty(&channel->rx)) {
		revents |= VFS_POLL_READ;
	}
	if ((events & VFS_POLL_WRITE) && channel->opens > 0 && !_buf_is_full(&channel->tx)) {
		revents |= VFS_POLL_WRITE;
	}

	return revents;
}

off_t tty_68681_seek(__unused devminor_t minor, __unused off_t position, __unused int whence, __unused off_t offset)
{
	return -1;
}


////// Printk Interface //////

void console_prepare_for_panic(void)
{
	tty_68681_tx_safe_mode();
}

int console_putchar_direct(int ch)
{
	return tty_68681_putchar_direct(&channels[CH_A], ch);
}

int console_putchar_buffered(int ch)
{
	return tty_68681_putchar_buffered(&channels[CH_A], ch);
}

////// Debug LED Interface //////

#if defined(CONFIG_TTY_68681_GPIO_LEDS)
uint8_t led_state;

void debug_leds_set(uint8_t bits)
{
	led_state |= bits;
	*OUT_SET_ADDR = (bits << 4);
}

void debug_leds_reset(uint8_t bits)
{
	led_state &= ~bits;
	*OUT_RESET_ADDR = (bits << 4);
}

void debug_leds_toggle(uint8_t bits)
{
	uint8_t set = ~led_state & bits;
	uint8_t reset = led_state & bits;

	if (set) {
		debug_leds_set(set);
	}

	if (reset) {
		debug_leds_reset(reset);
	}
}
#endif


