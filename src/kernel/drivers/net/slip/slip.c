
#include <fcntl.h>
#include <string.h>
#include <attributes.h>

#include <kernel/printk.h>
#include <kernel/drivers.h>
#include <kernel/irq/bh.h>
#include <kernel/net/if.h>
#include <kernel/net/packet.h>
#include <kernel/net/protocol.h>
#include <kernel/utils/iovec.h>


#define SLIP_DEVICES		1
#define SLIP_MTU_MAX		1500

#define SLIP_FRAME_END		0xC0
#define SLIP_FRAME_ESC		0xDB
#define SLIP_FRAME_ESC_END	0xDC
#define SLIP_FRAME_ESC_ESC	0xDD

#define SLIP_IFDEV(x)		((struct slip_if_device *) (x))

int slip_if_init(void);
int slip_if_up(struct if_device *ifdev);
int slip_if_down(struct if_device *ifdev);
int slip_if_poll(struct if_device *ifdev);


struct if_ops slip_if_ops = {
	slip_if_init,
	slip_if_up,
	slip_if_down,
	slip_if_poll,
};

struct slip_if_device {
	struct if_device ifdev;

	device_t rdev;
	uint16_t _padding;

	short rx_read;
	short rx_write;
	unsigned char rx_buffer[SLIP_MTU_MAX];

	short tx_read;
	short tx_write;
	unsigned char tx_buffer[SLIP_MTU_MAX];
};

static struct slip_if_device slip_devices[SLIP_DEVICES];

static void slip_if_process_input(void *_unused);
static void slip_if_write_data(struct slip_if_device *ifdev);
static void slip_if_read_data(struct slip_if_device *ifdev);

int slip_if_init(void)
{
	memset(slip_devices, '\0', sizeof(struct slip_if_device) * SLIP_DEVICES);
	slip_devices[0].ifdev.ops = &slip_if_ops;
	slip_devices[0].ifdev.name = "slip0";
	slip_devices[0].ifdev.mtu = SLIP_MTU_MAX;
	slip_devices[0].rdev = DEVNUM(DEVMAJOR_TTY68681, 1);

	register_bh(BH_SLIP, slip_if_process_input, NULL);
	for (short i = 0; i < SLIP_DEVICES; i++) {
		net_if_register_device((struct if_device *) &slip_devices[i]);
	}
	return 0;
}

int slip_if_up(struct if_device *ifdev)
{
	int error;

	// TODO you need to notify the serial driver to request the net bottom half run after any input
	// TODO should you have a mode flag to exclusively open a device, which gives an error if it's already open
	error = dev_open(SLIP_IFDEV(ifdev)->rdev, O_RDWR | O_NONBLOCK);
	if (error < 0) {
		return error;
	}
	enable_bh(BH_SLIP);

	return 0;
}

int slip_if_down(struct if_device *ifdev)
{
	disable_bh(BH_SLIP);
	return dev_close(SLIP_IFDEV(ifdev)->rdev);
}

int slip_if_poll(struct if_device *ifdev)
{
	slip_if_write_data((struct slip_if_device *) ifdev);
	slip_if_read_data((struct slip_if_device *) ifdev);
	return 0;
}

static void slip_encode_packet(struct slip_if_device *ifdev)
{
	int j = 0;
	struct packet *pack;

	// NOTE we assume the tx buffer is empty when this is called

	if (!ifdev->ifdev.tx_queue.head) {
		return;
	}

	pack = (struct packet *) ifdev->ifdev.tx_queue.head;
	_queue_remove(&ifdev->ifdev.tx_queue, &pack->node);


	if (ifdev->ifdev.flags & IFF_DEBUG) {
		log_debug("DEBUG: send packet: ");
		for (int i = 0; i < pack->length; i++) {
			log_debug("%x ", (int) pack->data[i]);
		}
		log_debug("\n");
	}


	ifdev->tx_buffer[j++] = SLIP_FRAME_END;
	for (short i = 0; i < pack->length; i++) {
		switch (pack->data[i]) {
			case SLIP_FRAME_END:
				ifdev->tx_buffer[j++] = SLIP_FRAME_ESC;
				ifdev->tx_buffer[j++] = SLIP_FRAME_ESC_END;
				break;
			case SLIP_FRAME_ESC:
				ifdev->tx_buffer[j++] = SLIP_FRAME_ESC;
				ifdev->tx_buffer[j++] = SLIP_FRAME_ESC_ESC;
				break;
			default:
				ifdev->tx_buffer[j++] = pack->data[i];
				break;
		}
	}
	ifdev->tx_buffer[j++] = SLIP_FRAME_END;
	ifdev->tx_read = 0;
	ifdev->tx_write = j;

	packet_free(pack);
}

static void slip_decode_packet(struct slip_if_device *ifdev, short length)
{
	short i, j;
	struct packet *pack;

	pack = packet_alloc(&ifdev->ifdev, ifdev->ifdev.incoming_proto, length);
	if (!pack) {
		// TODO what do you do if there's an error here
		return;
	}

	for (i = 0, j = 0; i < length; i++, j++) {
		if (ifdev->rx_buffer[i] == SLIP_FRAME_END) {
			break;
		} else if (ifdev->rx_buffer[i] == SLIP_FRAME_ESC) {
			i += 1;
			if (ifdev->rx_buffer[i] == SLIP_FRAME_ESC_END) {
				pack->data[j] = SLIP_FRAME_END;
			} else if (ifdev->rx_buffer[i] == SLIP_FRAME_ESC_ESC) {
				pack->data[j] = SLIP_FRAME_ESC;
			}
		} else {
			pack->data[j] = ifdev->rx_buffer[i];
		}
	}
	pack->length = j;

	if (ifdev->ifdev.flags & IFF_DEBUG) {
		log_debug("DEBUG: recv packet: ");
		for (i = 0; i < pack->length; i++) {
			log_debug("%x ", (int) pack->data[i]);
		}
		log_debug("\n");
	}

	_queue_insert_after(&ifdev->ifdev.rx_queue, &pack->node, ifdev->ifdev.rx_queue.tail);
	request_bh_run(BH_NET);
}

static void slip_if_write_data(struct slip_if_device *ifdev)
{
	int written;
	struct kvec kvec;
	struct iovec_iter iter;

	do {
		written = 0;

		if (!ifdev->tx_write) {
			slip_encode_packet(ifdev);
		}

		if (ifdev->tx_read < ifdev->tx_write) {
			iovec_iter_init_simple_kvec(&iter, &kvec, (char *) &ifdev->tx_buffer[ifdev->tx_read], ifdev->tx_write - ifdev->tx_read);
			written = dev_write(ifdev->rdev, 0, &iter);
			if (written < 0) {
				//slip_devices[i].error = read;
				return;
			}
			ifdev->tx_read += written;

			if (ifdev->tx_read >= ifdev->tx_write) {
				ifdev->tx_read = 0;
				ifdev->tx_write = 0;
			}
		}
	} while (written);
}

static void slip_if_read_data(struct slip_if_device *ifdev)
{
	int read;
	struct kvec kvec;
	struct iovec_iter iter;

	iovec_iter_init_simple_kvec(&iter, &kvec, (char *) &ifdev->rx_buffer[ifdev->rx_write], SLIP_MTU_MAX - ifdev->rx_write);
	read = dev_read(ifdev->rdev, 0, &iter);
	if (read < 0) {
		//slip_devices[i].error = read;
		return;
	}
	ifdev->rx_write += read;

	//for (int i = 0; i < ifdev->rx_write; i++)
	//	log_debug("%x ", (int) ifdev->rx_buffer[i]);
	//log_debug("\n");

	for (; read; read--) {
		if (ifdev->rx_buffer[ifdev->rx_read] == SLIP_FRAME_END) {
			if (ifdev->rx_read) {
				slip_decode_packet(ifdev, ifdev->rx_read);
			}
			if (++ifdev->rx_read < ifdev->rx_write) {
				memcpy(ifdev->rx_buffer, &ifdev->rx_buffer[ifdev->rx_read], ifdev->rx_write - ifdev->rx_read);
			}
			ifdev->rx_write -= ifdev->rx_read;
			ifdev->rx_read = 0;
		} else {
			ifdev->rx_read++;
		}
	}

	ifdev->rx_read = ifdev->rx_write;
}

static void slip_if_process_input(__unused void *_unused)
{
	for (short i = 0; i < SLIP_DEVICES; i++) {
		slip_if_read_data(&slip_devices[i]);
		slip_if_write_data(&slip_devices[i]);
	}
}


