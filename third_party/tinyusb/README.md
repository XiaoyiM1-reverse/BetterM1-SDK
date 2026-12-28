# TinyUSB 0.21.0

Source: [hathach/tinyusb](https://github.com/hathach/tinyusb/tree/dae3f9a366bfcddbf9dcf1b48d7500286a849539), tag `0.21.0`, commit `dae3f9a366bfcddbf9dcf1b48d7500286a849539`. The [MIT license](LICENSE) and per-file notices are retained.

Unmodified subset: `src/tusb.{c,h}`, `src/tusb_option.h`, `src/common/`, `src/device/`, `src/class/cdc/{cdc.h,cdc_device.c,cdc_device.h}`, `src/osal/{osal.h,osal_none.h}`. No board ports, host stack, RTOS, or other device classes are included. The SDK builds offline; its configuration, DCD, descriptors, and MSVC compatibility rules live in [middleware/tinyusb](../../middleware/tinyusb/).
