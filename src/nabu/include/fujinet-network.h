/* fujinet-network.h for the NABU PC: no FujiNet; N:TCP://host:port/ is a
 * socket the NABU Internet Adapter makes (RetroNET D0h-D4h, src/nabu/rn.c). */
#ifndef FUJINET_NETWORK_H
#define FUJINET_NETWORK_H
#include <stdint.h>

#define FN_ERR_OK    0
#define OPEN_MODE_RW 12

uint8_t network_init(void);
uint8_t network_open(const char *devicespec, uint8_t mode, uint8_t trans);
uint8_t network_status(const char *devicespec, uint16_t *bw, uint8_t *conn, uint8_t *err);
int16_t network_read(const char *devicespec, uint8_t *buf, uint16_t len);
uint8_t network_write(const char *devicespec, const uint8_t *buf, uint16_t len);
uint8_t network_close(const char *devicespec);
#endif
