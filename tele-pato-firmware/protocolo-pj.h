#ifndef PROTOCOLO_PJ_H
#define PROTOCOLO_PJ_H

#include <stdint.h>
#include "tele-can-frame.h"

// Protocolo PJ v2 - CAN
// 8 bytes de cabecalho + 32 bytes CAN = 40 bytes
#define PJ_V2_HEADER_SIZE 8
#define PJ_V2_CAN_SIZE (CAN_FRAME_SIZE * CAN_FRAME_COUNT)
#define PJ_V2_PACKET_SIZE (PJ_V2_HEADER_SIZE + PJ_V2_CAN_SIZE)

// Protocolo PJ v2 - GPS
// 8 bytes de cabecalho + 22 bytes GPS = 30 bytes
#define PJ_V2_GPS_DATA_SIZE 22
#define PJ_V2_GPS_PACKET_SIZE (PJ_V2_HEADER_SIZE + PJ_V2_GPS_DATA_SIZE)
#define PJ_V2_GPS_FINAL_MARKER 0x4750

struct DadosGPS {
  double latitude;
  double longitude;
  float altitude_m;
  float velocidade_kmh;
  uint32_t utc_epoch;
  uint8_t satelites;
  uint8_t fix;
};

// Monta o pacote binario PJ v2 CAN (40 bytes)
void montaPacotePJ(
  uint32_t bootId,          // identificação da inicialização atual
  uint32_t sequencia,       // contador de frames CAN completos
  const uint8_t *dadosCAN,  // dados da CAN
  uint8_t *pacote);

// Monta o pacote binario PJ v2 GPS (30 bytes, big-endian)
void montaPacotePJGPS(
  uint32_t bootId,
  uint32_t sequencia,
  const DadosGPS &gps,
  uint8_t *pacote);

#endif