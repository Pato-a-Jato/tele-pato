
#ifndef MQTT_CONFIG_H
#define MQTT_CONFIG_H

#include <Arduino.h>
#include <stddef.h>
#include <stdint.h>
#include "protocolo-pj.h"

// Inicializa o modem celular, registra na rede e conecta ao APN.
bool inicializarModem();

// Habilita a antena ativa e o receptor GNSS do modem (chamar apos inicializarModem).
bool inicializarGPS();

// Consulta o GNSS via AT+CGNSINF; retorna true apenas com fix valido.
// Deve ser chamada exclusivamente pela task MQTT_TX (mesma dona da SerialAT).
bool lerGPS(DadosGPS &saida);

// Associa os certificados ja provisionados e configura o PubSubClient.
bool configurarMQTT();

// Estabelece ou recupera a conexao com o AWS IoT Core.
bool conectarMQTT();

// Informa se o cliente MQTT esta conectado.
bool mqttConectado();

// Publica um payload binario CAN (pacote PJ v2 de 40 bytes).
bool publicarMQTTBinario(const uint8_t *payload, size_t tamanho);

// Publica um payload binario GPS (pacote PJ v2 GPS de 30 bytes).
bool publicarMQTTGPS(const uint8_t *payload, size_t tamanho);

// Deve ser chamada frequentemente pela unica task responsavel pelo MQTT.
bool processarMQTT();

// Encerra a conexao MQTT, se estiver ativa.
void desconectarMQTT();

#endif
