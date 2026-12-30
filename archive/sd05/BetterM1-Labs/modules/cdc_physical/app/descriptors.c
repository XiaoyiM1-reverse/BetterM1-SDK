#include "tusb.h"

#if !defined(CDC_PHYSICAL_VID) || !defined(CDC_PHYSICAL_PID)
#error Define a VID/PID pair explicitly for this build
#endif

enum { EP_DATA_OUT = 0x01, EP_DATA_IN = 0x82, EP_NOTIFY = 0x83 };
enum { STR_LANG, STR_MANUFACTURER, STR_PRODUCT };

static const tusb_desc_device_t device = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0200,
    .bDeviceClass = TUSB_CLASS_MISC,
    .bDeviceSubClass = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = CDC_PHYSICAL_VID,
    .idProduct = CDC_PHYSICAL_PID,
    .bcdDevice = 0x0100,
    .iManufacturer = STR_MANUFACTURER,
    .iProduct = STR_PRODUCT,
    .iSerialNumber = 0,
    .bNumConfigurations = 1,
};

enum { CONFIG_LEN = TUD_CONFIG_DESC_LEN + TUD_CDC_DESC_LEN };
static const uint8_t configuration[] = {
    TUD_CONFIG_DESCRIPTOR(1, 2, 0, CONFIG_LEN, 0, 100),
    TUD_CDC_DESCRIPTOR(0, 0, EP_NOTIFY, 16, EP_DATA_OUT, EP_DATA_IN, 64),
};
_Static_assert(sizeof configuration == CONFIG_LEN, "USB config length");
static const uint8_t high[] = {
    TUD_CONFIG_DESCRIPTOR(1, 2, 0, CONFIG_LEN, 0, 100),
    TUD_CDC_DESCRIPTOR(0, 0, EP_NOTIFY, 16, EP_DATA_OUT, EP_DATA_IN, 512),
};
uint8_t const *tud_descriptor_device_qualifier_cb(void) {
    static const uint8_t q[]={10,6,0,2,0xef,2,1,64,1,0};
    return q;
}
uint8_t const *tud_descriptor_other_speed_configuration_cb(uint8_t index) {
    static uint8_t other[CONFIG_LEN];
    if(index) return NULL;
    memcpy(other,tud_speed_get()==TUSB_SPEED_HIGH?configuration:high,CONFIG_LEN);
    other[1]=7;
    return other;
}

static const char *const strings[] = {NULL, "BetterM1 Labs", "BetterM1 CDC Echo"};

uint8_t const *tud_descriptor_device_cb(void)
{
    return (uint8_t const *)&device;
}

uint8_t const *tud_descriptor_configuration_cb(uint8_t index)
{
    return index == 0 ? (tud_speed_get()==TUSB_SPEED_HIGH?high:configuration) : NULL;
}

uint16_t const *tud_descriptor_string_cb(uint8_t index, uint16_t langid)
{
    enum { LANG_EN_US = 0x0409, MAX_CHARS = 31 };
    static const uint16_t language[] = {(TUSB_DESC_STRING << 8) | 4, LANG_EN_US};
    static uint16_t descriptor[MAX_CHARS + 1];

    if (index == STR_LANG) return language;
    if (index >= TU_ARRAY_SIZE(strings) || langid != LANG_EN_US) return NULL;

    const char *s = strings[index];
    unsigned n = 0;
    while (n < MAX_CHARS && s[n]) {
        descriptor[n + 1] = (uint8_t)s[n];
        ++n;
    }
    descriptor[0] = (TUSB_DESC_STRING << 8) | (2 * (n + 1));
    return descriptor;
}
