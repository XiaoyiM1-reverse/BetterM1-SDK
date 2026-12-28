#include <stdint.h>
#define CHECK(expr) do { if (!(expr)) return __LINE__; } while (0)

#include "sdhost_model.h"

static int send(struct model_sdhost *host, uint32_t index, uint32_t argument,
                uint8_t crc_bad, uint8_t *buffer)
{
    const struct model_sd_command command = {index, argument, crc_bad, buffer};
    return model_sdhost_step(host, &command);
}

static int reach_transfer(struct model_sdhost *host)
{
    CHECK(send(host, 0u, 0u, 0u, 0) == MODEL_SD_OK);
    CHECK(send(host, 8u, 0x1AAu, 0u, 0) == MODEL_SD_OK);
    CHECK(send(host, 55u, 0u, 0u, 0) == MODEL_SD_OK);
    CHECK(send(host, 41u, 0x40FF8000u, 0u, 0) == MODEL_SD_OK);
    CHECK(send(host, 2u, 0u, 0u, 0) == MODEL_SD_OK);
    CHECK(send(host, 3u, 0u, 0u, 0) == MODEL_SD_OK);
    CHECK(send(host, 7u, 0x12340000u, 0u, 0) == MODEL_SD_OK);
    return 0;
}

int main(void)
{
    uint8_t image[1024];
    uint8_t sector[MODEL_SD_SECTOR_SIZE];
    struct model_sdhost host;

    for (uint32_t i = 0u; i < sizeof(image); ++i) {
        image[i] = (uint8_t)((i * 37u + 11u + (i >> 9)) & 0xFFu);
    }
    model_sdhost_init(&host, image, 2u);
    model_sdhost_set_budget(&host, 2u);
    CHECK(send(&host, 0, 0, 0, 0) == MODEL_SD_OK);
    CHECK(send(&host, 41, 0, 0, 0) == MODEL_SD_BAD_STATE);

    model_sdhost_init(&host, image, 2u);
    model_sdhost_set_budget(&host, 32u);
    CHECK(reach_transfer(&host) == 0);
    CHECK(send(&host, 17u, 1u, 0u, sector) == MODEL_SD_OK);
    for (uint32_t i = 0; i < sizeof(sector); ++i)
        CHECK(sector[i] == image[MODEL_SD_SECTOR_SIZE + i]);
    CHECK(send(&host, 17u, 2u, 0u, sector) == MODEL_SD_RANGE_ERROR);

    model_sdhost_init(&host, image, 2u);
    model_sdhost_set_budget(&host, 32u);
    CHECK(reach_transfer(&host) == 0);
    CHECK(send(&host, 17u, 0u, 1u, sector) == MODEL_SD_CRC_ERROR);

    model_sdhost_init(&host, image, 2u);
    model_sdhost_set_budget(&host, 1u);
    CHECK(send(&host, 0u, 0u, 0u, 0) == MODEL_SD_OK);
    CHECK(send(&host, 8u, 0x1AAu, 0u, 0) == MODEL_SD_TIMEOUT);
    CHECK(host.state == MODEL_SD_FAULT);

    model_sdhost_init(&host, image, 2u);
    model_sdhost_set_budget(&host, 16u);
    CHECK(send(&host, 17u, 0u, 0u, sector) == MODEL_SD_BAD_STATE);
    CHECK(host.state == MODEL_SD_FAULT);
    return 0;
}
