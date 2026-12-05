#include <math.h>
#include <stdlib.h>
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

// PACOTE PJ V2 - CAN (40 bytes)
void montaPacotePJ(
  uint32_t bootId,          // identificação da inicialização atual
  uint32_t sequencia,       // contador de frames CAN completos
  const uint8_t *dadosCAN,  // dados da CAN
  uint8_t *pacote) {

  if (dadosCAN == 0 || pacote == 0) {
    return;
  }

  writeU32BE(pacote, bootId);
  writeU32BE(pacote + 4, sequencia);
  memcpy(pacote + PJ_V2_HEADER_SIZE, dadosCAN, PJ_V2_CAN_SIZE);
}

// PACOTE PJ V2 - GPS (30 bytes, big-endian)
void montaPacotePJGPS(
  uint32_t bootId,
  uint32_t sequencia,
  const DadosGPS &gps,
  uint8_t *pacote) {

  if (pacote == 0) {
    return;
  }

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

  writeU32BE(pacote, bootId);
  writeU32BE(pacote + 4, sequencia);
  writeU32BE(pacote + 8, (uint32_t)(int32_t)latScaled);
  writeU32BE(pacote + 12, (uint32_t)(int32_t)lonScaled);
  writeU32BE(pacote + 16, (uint32_t)altDm);
  writeU16BE(pacote + 20, (uint16_t)velScaled);
  writeU32BE(pacote + 22, gps.utc_epoch);
  pacote[26] = gps.satelites;
  pacote[27] = gps.fix;
  writeU16BE(pacote + 28, PJ_V2_GPS_FINAL_MARKER);
}