/* fujinet-fuji.h for the NABU PC: no FujiNet; the app keys are files in the
 * NABU Internet Adapter's store (src/nabu/nabu.c over rn.c). */
#ifndef FUJINET_FUJI_H
#define FUJINET_FUJI_H
#include <stdint.h>
#include <stdbool.h>

#define MAX_APPKEY_LEN 64
#define DEFAULT 0

uint8_t fuji_set_appkey_details(uint16_t creator_id, uint8_t app_id, uint8_t mode);
bool fuji_read_appkey(uint8_t key_id, uint16_t *count, uint8_t *data);
bool fuji_write_appkey(uint8_t key_id, uint16_t count, uint8_t *data);
#endif
