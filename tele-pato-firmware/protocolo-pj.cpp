#include <math.h>
#include <string.h>
#include "protocolo-pj.h"

static void writeU32BE(uint8_t *dst, uint32_t v) {
  dst[0] = (uint8_t)(v >> 24);
  dst[1] = (uint8_t)(v >> 16);
  dst[2] = (uint8_t)(v >> 8);
  dst[3] = (uint8_t)v;
}

static void writeU16BE(uint8_t *dst, uint16_t v) {
  dst[0] = (uint8_t)(v >> 8);
  dst[1] = (uint8_t)v;
}

// PACOTE PJ V3 - CAN + GPS unificado (62 bytes, big-endian)
void montaPacotePJv3(
  uint32_t bootId,
  uint32_t sequencia,
  const uint8_t *dadosCAN,
  const DadosGPS &gps,
  uint8_t *pacote) {

  if (dadosCAN == nullptr || pacote == nullptr) {
    return;
  }

  // Header (8 bytes) + CAN (32 bytes)
  writeU32BE(pacote, bootId);
  writeU32BE(pacote + 4, sequencia);
  memcpy(pacote + PJ_V3_HEADER_SIZE, dadosCAN, PJ_V3_CAN_SIZE);

  // Bloco GPS (22 bytes, offset 40..61)
  uint8_t *g = pacote + PJ_V3_HEADER_SIZE + PJ_V3_CAN_SIZE;

  if (gps.fix == 1) {
    int64_t latScaled = llround(gps.latitude * 10000000.0);
    if (latScaled < -900000000LL) latScaled = -900000000LL;
    if (latScaled > 900000000LL) latScaled = 900000000LL;

    int64_t lonScaled = llround(gps.longitude * 10000000.0);
    if (lonScaled < -1800000000LL) lonScaled = -1800000000LL;
    if (lonScaled > 1800000000LL) lonScaled = 1800000000LL;

    int32_t altDm = (int32_t)llround((double)gps.altitude_m * 10.0);

    long long velScaled = llround((double)gps.velocidade_kmh * 10.0);
    if (velScaled < 0) velScaled = 0;
    if (velScaled > 65535) velScaled = 65535;

    writeU32BE(g, (uint32_t)(int32_t)latScaled);
    writeU32BE(g + 4, (uint32_t)(int32_t)lonScaled);
    writeU32BE(g + 8, (uint32_t)altDm);
    writeU16BE(g + 12, (uint16_t)velScaled);
    writeU32BE(g + 14, gps.utc_epoch);
    g[18] = gps.satelites;
    g[19] = 1;
  } else {
    memset(g, 0, 20);
  }

  writeU16BE(g + 20, PJ_V3_GPS_FINAL_MARKER);
}