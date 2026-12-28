#include "m1_cdc.h"
#include "tusb.h"
#include "device/dcd.h"

enum { PORT = 0, NOTIFY_IN = 0x81, DATA_OUT = 0x02, DATA_IN = 0x82 };
static m1_usb_t controller;
static bool fault;

/* Model identifiers only. No physical device or serial number is claimed. */
static const tusb_desc_device_t device = {
    .bLength = sizeof(tusb_desc_device_t), .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0200, .bDeviceClass = TUSB_CLASS_MISC,
    .bDeviceSubClass = MISC_SUBCLASS_COMMON, .bDeviceProtocol = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE, .idVendor = 0xffff,
    .idProduct = 0x0001, .bcdDevice = 0x0100, .bNumConfigurations = 1
};
static const uint8_t configuration[] = {
    TUD_CONFIG_DESCRIPTOR(1, 2, 0, TUD_CONFIG_DESC_LEN + TUD_CDC_DESC_LEN, 0, 100),
    TUD_CDC_DESCRIPTOR(0, 0, NOTIFY_IN, 8, DATA_OUT, DATA_IN, M1_USB_MPS)
};

const uint8_t *tud_descriptor_device_cb(void)
{
    return (const uint8_t *)&device;
}

const uint8_t *tud_descriptor_configuration_cb(uint8_t index)
{
    return index == 0 ? configuration : NULL;
}

const uint16_t *tud_descriptor_string_cb(uint8_t index, uint16_t langid)
{
    static const uint16_t languages[] = { 0x0304, 0x0409 };
    (void)langid;
    return index == 0 ? languages : NULL;
}

uint32_t tusb_time_millis_api(void)
{
    return controller.initialized ? controller.io.millis(controller.io.ctx) : 0;
}

static void notify(void *user, const m1_usb_event_t *event, bool isr)
{
    (void)user;
    switch (event->type) {
    case M1_USB_RESET:
        dcd_event_bus_reset(PORT, TUSB_SPEED_FULL, isr);
        break;
    case M1_USB_SETUP:
        dcd_event_setup_received(PORT, event->setup, isr);
        break;
    case M1_USB_XFER:
        /* CDC keeps a receive posted even on an idle bus. Only that empty
         * timeout is recoverable. TinyUSB's CDC callback ignores result, so
         * never deliver failed payloads or advance a failed control stage. */
        if (event->result != M1_USB_OK && !(event->result == M1_USB_TIMEOUT &&
            event->ep == DATA_OUT && event->actual == 0)) {
            fault = true;
            break;
        }
        dcd_event_xfer_complete(PORT, event->ep, event->actual,
            event->result == M1_USB_OK ? XFER_RESULT_SUCCESS : XFER_RESULT_TIMEOUT, isr);
        break;
    case M1_USB_UNPLUG:
        dcd_event_bus_signal(PORT, DCD_EVENT_UNPLUGGED, isr);
        break;
    case M1_USB_SUSPEND:
        dcd_event_bus_signal(PORT, DCD_EVENT_SUSPEND, isr);
        break;
    case M1_USB_RESUME:
        dcd_event_bus_signal(PORT, DCD_EVENT_RESUME, isr);
        break;
    }
}

bool dcd_init(uint8_t port, const tusb_rhport_init_t *init)
{
    return port == PORT && init && init->role == TUSB_ROLE_DEVICE &&
           init->speed == TUSB_SPEED_FULL && m1_usb_connect(&controller, true);
}

bool dcd_deinit(uint8_t port)
{
    return port == PORT && m1_usb_deinit(&controller);
}

void dcd_connect(uint8_t port)
{
    if (port == PORT && !m1_usb_connect(&controller, true)) fault = true;
}

void dcd_disconnect(uint8_t port)
{
    if (port == PORT && !m1_usb_connect(&controller, false)) fault = true;
}

void dcd_int_handler(uint8_t port)
{
    if (port == PORT && !fault) m1_usb_irq(&controller);
}

void dcd_int_enable(uint8_t port)
{
    if (port == PORT) m1_usb_irq_enable(&controller, true);
}

void dcd_int_disable(uint8_t port)
{
    if (port == PORT) m1_usb_irq_enable(&controller, false);
}

/* Neither feature is advertised or used in this full-speed CDC profile. */
void dcd_remote_wakeup(uint8_t port) { (void)port; }
void dcd_sof_enable(uint8_t port, bool en) { (void)port; (void)en; }

void dcd_set_address(uint8_t port, uint8_t address)
{
    /* The BSP owns both the IN status ZLP and the deferred address write. */
    if (port == PORT && !m1_usb_set_address(&controller, address)) fault = true;
}

bool dcd_edpt_open(uint8_t port, const tusb_desc_endpoint_t *ep)
{
    if (port != PORT || !ep || fault) return false;
    if (!m1_usb_open(&controller, ep->bEndpointAddress,
                     (m1_usb_type_t)ep->bmAttributes.xfer, tu_edpt_packet_size(ep))) fault = true;
    return !fault;
}

void dcd_edpt_close_all(uint8_t port)
{
    if (port == PORT && !m1_usb_close_all(&controller)) fault = true;
}

void dcd_edpt_close(uint8_t port, uint8_t ep)
{
    if (port == PORT && !m1_usb_close(&controller, ep)) fault = true;
}

bool dcd_edpt_xfer(uint8_t port, uint8_t ep, uint8_t *buffer, uint16_t size, bool isr)
{
    (void)isr;
    if (port != PORT || fault) return false;
    if (!m1_usb_xfer(&controller, ep, buffer, size)) fault = true;
    return !fault;
}

void dcd_edpt_stall(uint8_t port, uint8_t ep)
{
    if (port == PORT && !m1_usb_stall(&controller, ep, true)) fault = true;
}

void dcd_edpt_clear_stall(uint8_t port, uint8_t ep)
{
    if (port == PORT && !m1_usb_stall(&controller, ep, false)) fault = true;
}

bool m1_cdc_start(const m1_usb_io_t *io, uint32_t timeout_ms)
{
    const tusb_rhport_init_t init = { .role = TUSB_ROLE_DEVICE, .speed = TUSB_SPEED_FULL };
    if (controller.initialized || tud_inited()) return false;
    fault = false;
    if (!m1_usb_init(&controller, io, timeout_ms, notify, NULL) || !tusb_init(PORT, &init)) {
        (void)m1_cdc_stop();
        return false;
    }
    return true;
}

bool m1_cdc_stop(void)
{
    fault = true;
    if (tud_inited()) return tusb_deinit(PORT);
    return !controller.initialized || m1_usb_deinit(&controller);
}

bool m1_cdc_poll(void)
{
    if (fault || !tud_inited()) return false;
    m1_usb_poll(&controller);
    if (!fault) tud_task_ext(0, false);
    return !fault;
}

bool m1_cdc_connected(void)
{
    return !fault && tud_inited() && tud_ready() && tud_cdc_connected();
}

uint32_t m1_cdc_read(void *data, uint32_t capacity)
{
    if (capacity > CFG_TUD_CDC_RX_BUFSIZE) capacity = CFG_TUD_CDC_RX_BUFSIZE;
    return data && capacity && m1_cdc_connected() ? tud_cdc_read(data, capacity) : 0;
}

uint32_t m1_cdc_write(const void *data, uint32_t length)
{
    if (!data || !length || !m1_cdc_connected()) return 0;
    if (length > CFG_TUD_CDC_TX_BUFSIZE) length = CFG_TUD_CDC_TX_BUFSIZE;
    uint32_t accepted = tud_cdc_write(data, length);
    (void)tud_cdc_write_flush();
    return accepted;
}
