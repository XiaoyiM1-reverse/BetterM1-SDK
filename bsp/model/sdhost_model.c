#include "sdhost_model.h"

static int model_finish(struct model_sdhost *host, enum model_sd_result result)
{
    host->last_result = result;
    return (int)result;
}

static uint32_t command_index(const struct model_sd_command *command)
{
    return command->index;
}

static uint32_t image_offset(uint32_t lba)
{
    return lba * MODEL_SD_SECTOR_SIZE;
}

void model_sdhost_init(struct model_sdhost *host, const uint8_t *image,
                    uint32_t sector_count)
{
    host->image = image;
    host->sector_count = sector_count;
    host->command_budget = 0u;
    host->app_pending = 0u;
    host->state = MODEL_SD_RESET;
    host->last_result = MODEL_SD_OK;
}

void model_sdhost_set_budget(struct model_sdhost *host, uint32_t budget)
{
    host->command_budget = budget;
}

int model_sdhost_step(struct model_sdhost *host, const struct model_sd_command *command)
{
    if (host->command_budget == 0u) {
        host->state = MODEL_SD_FAULT;
        return model_finish(host, MODEL_SD_TIMEOUT);
    }
    --host->command_budget;
    uint32_t app = host->app_pending;
    host->app_pending = 0u;
    if (app && command->index != 41u) {
        host->state = MODEL_SD_FAULT;
        return model_finish(host, MODEL_SD_BAD_STATE);
    }

    if ((command_index(command) == 0u) && (host->state == MODEL_SD_RESET)) {
        host->state = MODEL_SD_IDLE;
        return model_finish(host, MODEL_SD_OK);
    }
    if ((command_index(command) == 8u) && (host->state == MODEL_SD_IDLE)) {
        return model_finish(host, command->argument == 0x1AAu
                                       ? MODEL_SD_OK : MODEL_SD_BAD_ARGUMENT);
    }
    if ((command_index(command) == 55u) && (host->state == MODEL_SD_IDLE)) {
        host->app_pending = 1u;
        return model_finish(host, MODEL_SD_OK);
    }
    if (app && (command_index(command) == 41u) && (host->state == MODEL_SD_IDLE)) {
        host->state = MODEL_SD_READY;
        return model_finish(host, MODEL_SD_OK);
    }
    if ((command_index(command) == 2u) && (host->state == MODEL_SD_READY)) {
        host->state = MODEL_SD_IDENT;
        return model_finish(host, MODEL_SD_OK);
    }
    if ((command_index(command) == 3u) && (host->state == MODEL_SD_IDENT)) {
        host->state = MODEL_SD_STANDBY;
        return model_finish(host, MODEL_SD_OK);
    }
    if ((command_index(command) == 7u) && (host->state == MODEL_SD_STANDBY)) {
        host->state = MODEL_SD_TRANSFER;
        return model_finish(host, MODEL_SD_OK);
    }
    if ((command_index(command) == 13u) &&
        (host->state == MODEL_SD_TRANSFER || host->state == MODEL_SD_DATA)) {
        return model_finish(host, MODEL_SD_OK);
    }
    if ((command_index(command) == 17u) && (host->state == MODEL_SD_TRANSFER)) {
        if (command->response_crc_bad != 0u) {
            return model_finish(host, MODEL_SD_CRC_ERROR);
        }
        if (host->image == 0 || command->argument >= host->sector_count ||
            command->argument > UINT32_MAX / MODEL_SD_SECTOR_SIZE) {
            return model_finish(host, MODEL_SD_RANGE_ERROR);
        }
        if (command->buffer == 0) {
            return model_finish(host, MODEL_SD_BAD_ARGUMENT);
        }
        host->state = MODEL_SD_DATA;
        for (uint32_t i = 0u; i < MODEL_SD_SECTOR_SIZE; ++i) {
            command->buffer[i] = host->image[image_offset(command->argument) + i];
        }
        host->state = MODEL_SD_TRANSFER;
        return model_finish(host, MODEL_SD_OK);
    }

    host->state = MODEL_SD_FAULT;
    return model_finish(host, MODEL_SD_BAD_STATE);
}
