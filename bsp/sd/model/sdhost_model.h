#ifndef BSP_SDHOST_MODEL_H
#define BSP_SDHOST_MODEL_H

#include <stdint.h>

#define MODEL_SD_SECTOR_SIZE 512u

enum model_sd_state {
    MODEL_SD_RESET = 0,
    MODEL_SD_IDLE,
    MODEL_SD_READY,
    MODEL_SD_IDENT,
    MODEL_SD_STANDBY,
    MODEL_SD_TRANSFER,
    MODEL_SD_DATA,
    MODEL_SD_FAULT
};

enum model_sd_result {
    MODEL_SD_OK = 0,
    MODEL_SD_BAD_ARGUMENT = -1,
    MODEL_SD_BAD_STATE = -2,
    MODEL_SD_RANGE_ERROR = -3,
    MODEL_SD_CRC_ERROR = -4,
    MODEL_SD_TIMEOUT = -5
};

struct model_sd_command {
    uint32_t index;
    uint32_t argument;
    uint8_t response_crc_bad;
    uint8_t *buffer;
};

struct model_sdhost {
    const uint8_t *image;
    uint32_t sector_count;
    uint32_t command_budget;
    uint32_t app_pending;
    enum model_sd_state state;
    enum model_sd_result last_result;
};

void model_sdhost_init(struct model_sdhost *host, const uint8_t *image,
                    uint32_t sector_count);
void model_sdhost_set_budget(struct model_sdhost *host, uint32_t budget);
int model_sdhost_step(struct model_sdhost *host, const struct model_sd_command *command);

#endif
