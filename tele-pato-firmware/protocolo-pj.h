#ifndef PROTOCOLO_PJ_H
#define PROTOCOLO_PJ_H

#include <stdint.h>
#include "tele-can-frame.h"

// Protocolo PJ v3 (pacote unificado CAN + GPS)
// 8 bytes cabecalho + 32 bytes CAN + 22 bytes GPS = 62 bytes
#define PJ_V3_HEADER_SIZE 8
#define PJ_V3_CAN_SIZE (CAN_FRAME_SIZE * CAN_FRAME_COUNT)
#define PJ_V3_GPS_SIZE 22
#define PJ_V3_PACKET_SIZE (PJ_V3_HEADER_SIZE + PJ_V3_CAN_SIZE + PJ_V3_GPS_SIZE)
#define PJ_V3_GPS_FINAL_MARKER 0x4750

struct DadosGPS {
  double latitude;
  double longitude;
  float altitude_m;
  float velocidade_kmh;
  uint32_t utc_epoch;
  uint8_t satelites;
  uint8_t fix;
};

// Monta o pacote binario PJ v3 unificado (62 bytes, big-endian)
void montaPacotePJv3(
  uint32_t bootId,
  uint32_t sequencia,
  const uint8_t *dadosCAN,
  const DadosGPS &gps,
  uint8_t *pacote);

#endif