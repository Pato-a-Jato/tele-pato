// Camada de comunicacao MQTT/AWS do Pato a Jato.
// O modem e o PubSubClient sao acessados exclusivamente por este modulo.

#define TINY_GSM_MODEM_A7672X
#define SerialMon Serial
#define SerialAT Serial1
#define TINY_GSM_DEBUG SerialMon
// #define DUMP_AT_COMMANDS

#include <Arduino.h>
#include <TinyGsmClient.h>
#include <PubSubClient.h>
#include <limits.h>
#include <string.h>

#include "mqtt-config.h"
#include "secrets.h"

// LilyGO T-A7670E R2 (A7670E-FASE)
static constexpr int MODEM_RESET_PIN = 5;
static constexpr int MODEM_PWRKEY_PIN = 4;
static constexpr int MODEM_POWER_ON_PIN = 12;
static constexpr int MODEM_DTR_PIN = 25;
static constexpr int MODEM_TX_PIN = 26;
static constexpr int MODEM_RX_PIN = 27;
static constexpr int MODEM_RESET_LEVEL = HIGH;

static constexpr uint8_t TLS_MUX = 0;
static constexpr uint16_t MQTT_KEEP_ALIVE_SECONDS = 60;
static constexpr uint16_t MQTT_SOCKET_TIMEOUT_SECONDS = 30;
static constexpr uint16_t MQTT_BUFFER_SIZE = 512;

static const char NOME_CA_CERT[] = "AmazonRootCA1.pem";
static const char NOME_CLIENT_CERT[] = "certificate.pem";
static const char NOME_CLIENT_KEY[] = "private-key.pem";

#ifdef DUMP_AT_COMMANDS
#include <StreamDebugger.h>
static StreamDebugger debugger(SerialAT, SerialMon);
static TinyGsm modem(debugger);
#else
static TinyGsm modem(SerialAT);
#endif
static TinyGsmClientSecure secureClient(modem, TLS_MUX);
static PubSubClient mqtt(secureClient);

// Separar a inicializacao fisica do modem da conexao de dados permite
// repetir a conexao ao APN sem reiniciar o A7670E a cada tentativa.
static bool modemHardwareInicializado = false;
static bool gpsInicializado = false;
static bool mqttConfigurado = false;

static uint32_t dataHoraParaEpochUTC(int ano, int mes, int dia, int hora, int minuto, int segundo) {
  if (ano < 1970 || mes < 1 || mes > 12 || dia < 1 || dia > 31 ||
      hora < 0 || hora > 23 || minuto < 0 || minuto > 59 || segundo < 0 || segundo > 59) {
    return 0;
  }
  int y = ano - (mes <= 2 ? 1 : 0);
  int era = (y >= 0 ? y : y - 399) / 400;
  unsigned yoe = static_cast<unsigned>(y - era * 400);
  unsigned doy = (153 * (mes + (mes > 2 ? -3 : 9)) + 2) / 5 + static_cast<unsigned>(dia) - 1;
  unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  int64_t dias = static_cast<int64_t>(era) * 146097 + static_cast<int64_t>(doe) - 719468;
  int64_t epoch = dias * 86400LL + hora * 3600LL + minuto * 60LL + segundo;
  return epoch > 0 ? static_cast<uint32_t>(epoch) : 0;
}

static bool conectarDadosCelulares() {
  if (!modem.isNetworkConnected()) {
    SerialMon.println("Aguardando registro na rede celular...");
    if (!modem.waitForNetwork(300000L, true)) {
      SerialMon.println("Falha ao registrar na rede celular!");
      return false;
    }
  }

  if (!modem.isGprsConnected()) {
    SerialMon.print("Conectando ao APN: ");
    SerialMon.println(APN);

    if (!modem.gprsConnect(APN, GPRS_USER, GPRS_PASS)) {
      SerialMon.println("Falha ao conectar ao APN!");
      return false;
    }
  }

  if (!modem.isGprsConnected()) {
    SerialMon.println("Conexao de dados celulares nao confirmada!");
    return false;
  }

  SerialMon.println("Conexao de dados celulares: OK");
  return true;
}

bool inicializarModem() {
  if (!modemHardwareInicializado) {
    SerialMon.println("Inicializando LilyGO T-A7670E R2...");

    // IO12 deve permanecer HIGH para manter a alimentacao da placa (especialmente em bateria).
    pinMode(MODEM_POWER_ON_PIN, OUTPUT);
    digitalWrite(MODEM_POWER_ON_PIN, HIGH);
    delay(500);

    // DTR em LOW impede que a UART entre em sleep.
    pinMode(MODEM_DTR_PIN, OUTPUT);
    digitalWrite(MODEM_DTR_PIN, LOW);

    // Reset fisico do A7670E.
    pinMode(MODEM_RESET_PIN, OUTPUT);
    digitalWrite(MODEM_RESET_PIN, !MODEM_RESET_LEVEL);
    delay(100);
    digitalWrite(MODEM_RESET_PIN, MODEM_RESET_LEVEL);
    delay(200);
    digitalWrite(MODEM_RESET_PIN, !MODEM_RESET_LEVEL);
    delay(200);

    // Pulso PWRKEY para ligar o modem.
    pinMode(MODEM_PWRKEY_PIN, OUTPUT);
    digitalWrite(MODEM_PWRKEY_PIN, LOW);
    delay(100);
    digitalWrite(MODEM_PWRKEY_PIN, HIGH);
    delay(1500);
    digitalWrite(MODEM_PWRKEY_PIN, LOW);

    // Buffer recomendado para recepcao UART no ESP32 com TinyGSM2.
    SerialAT.setRxBufferSize(4096);
    SerialAT.begin(115200, SERIAL_8N1, MODEM_RX_PIN, MODEM_TX_PIN);
    delay(6000);

    SerialMon.println("Inicializando modem...");
    if (!modem.init()) {
      SerialMon.println("Falha ao inicializar o modem!");
      return false;
    }

    // Garante codigos de resposta textuais.
    SerialAT.println("ATV1");
    delay(200);
    while (SerialAT.available()) {
      SerialMon.write(SerialAT.read());
    }

    SerialMon.print("Modem: ");
    SerialMon.println(modem.getModemName());

    if (SIM_PIN[0] != '\0' && modem.getSimStatus() != SIM_READY) {
      modem.simUnlock(SIM_PIN);
      if (modem.getSimStatus() != SIM_READY) {
        SerialMon.println("Falha ao desbloquear o SIM!");
        return false;
      }
    }

    modemHardwareInicializado = true;
    SerialMon.println("Modem inicializado.");
  }

  // Se o registro ou o APN falhar, uma nova chamada desta funcao
  // tenta novamente sem executar a sequencia fisica de power/reset.
  return conectarDadosCelulares();
}

bool inicializarGPS() {
  if (!modemHardwareInicializado) {
    SerialMon.println("[GPS] Inicialize o modem antes do GNSS.");
    return false;
  }

  // No A7670E-FASE (A011B09A7670M7_F), +CVAUXS ja vem ativo (1) e enableGPS() aguarda +CGNSSPWR: READY!
  if (!modem.enableGPS()) {
    SerialMon.println("[GPS] Falha ao ligar GNSS (+CGNSSPWR=1).");
    gpsInicializado = false;
    return false;
  }

  gpsInicializado = true;
  SerialMon.println("[GPS] GNSS habilitado.");
  return true;
}

bool lerGPS(DadosGPS &saida) {
  memset(&saida, 0, sizeof(saida));

  if (!modemHardwareInicializado || !gpsInicializado) {
    return false;
  }

  float lat = 0.0f;
  float lon = 0.0f;
  float speedKnots = 0.0f;
  float alt = 0.0f;
  int vsat = 0;
  int usat = 0;
  int year = 0, month = 0, day = 0, hour = 0, minute = 0, second = 0;

  // shortcut: modem.getGPS retorna float 32-bit (~38 cm de resolucao em lat/lon, abaixo do erro tipico de 2.5 m do GNSS); trocar por getGPSraw() com double se usar RTK
  if (!modem.getGPS(&lat, &lon, &speedKnots, &alt, &vsat, &usat, nullptr,
                    &year, &month, &day, &hour, &minute, &second)) {
    return false;
  }

  if (lat < -90.0f || lat > 90.0f || lon < -180.0f || lon > 180.0f ||
      (lat == 0.0f && lon == 0.0f)) {
    return false;
  }

  if (alt <= -9000.0f) alt = 0.0f;
  if (speedKnots < 0.0f) speedKnots = 0.0f;

  int sats = (usat > 0 && usat <= 255) ? usat : ((vsat > 0 && vsat <= 255) ? vsat : 0);

  saida.latitude = static_cast<double>(lat);
  saida.longitude = static_cast<double>(lon);
  saida.altitude_m = alt;
  saida.velocidade_kmh = speedKnots * 1.852f;  // +CGNSSINFO da serie A76XX retorna velocidade em nos (knots)
  saida.utc_epoch = dataHoraParaEpochUTC(year, month, day, hour, minute, second);
  saida.satelites = static_cast<uint8_t>(sats);
  saida.fix = 1;
  return true;
}

bool configurarMQTT() {
  if (!modemHardwareInicializado || !modem.isGprsConnected()) {
    SerialMon.println("Inicialize o modem e conecte os dados antes do MQTT.");
    return false;
  }

  SerialMon.println("Verificando/associando identidade X.509 no A7670E...");

  // addCertificate consulta +CCERTLIST e so grava via +CCERTDOWN se o arquivo ainda nao existir no modem.
  if (!secureClient.addCertificate(
        NOME_CA_CERT, AWS_SERVER_CERTIFICATE,
        static_cast<uint16_t>(strlen(AWS_SERVER_CERTIFICATE)))) {
    SerialMon.println("Falha ao verificar/gravar Amazon Root CA 1 no modem!");
    return false;
  }

  if (!secureClient.addCertificate(
        NOME_CLIENT_CERT, AWS_CLIENT_CERTIFICATE,
        static_cast<uint16_t>(strlen(AWS_CLIENT_CERTIFICATE)))) {
    SerialMon.println("Falha ao verificar/gravar certificado do dispositivo no modem!");
    return false;
  }

  if (!secureClient.addCertificate(
        NOME_CLIENT_KEY, AWS_CLIENT_PRIVATE_KEY,
        static_cast<uint16_t>(strlen(AWS_CLIENT_PRIVATE_KEY)))) {
    SerialMon.println("Falha ao verificar/gravar chave privada no modem!");
    return false;
  }

  if (!secureClient.setCertificate(NOME_CA_CERT)) {
    SerialMon.println("Falha ao associar Amazon Root CA 1!");
    return false;
  }

  if (!secureClient.setClientCredentials(NOME_CLIENT_CERT, NOME_CLIENT_KEY)) {
    SerialMon.println("Falha ao associar certificado/chave do dispositivo!");
    return false;
  }

  mqtt.setServer(AWS_IOT_ENDPOINT, AWS_IOT_PORT);
  mqtt.setKeepAlive(MQTT_KEEP_ALIVE_SECONDS);
  mqtt.setSocketTimeout(MQTT_SOCKET_TIMEOUT_SECONDS);

  if (!mqtt.setBufferSize(MQTT_BUFFER_SIZE)) {
    SerialMon.println("Falha ao configurar buffer MQTT!");
    return false;
  }

  mqttConfigurado = true;
  SerialMon.println("Cliente AWS IoT configurado.");
  return true;
}

bool conectarMQTT() {
  if (mqtt.connected()) {
    return true;
  }

  if (!mqttConfigurado) {
    SerialMon.println("Execute configurarMQTT() antes de conectar.");
    return false;
  }

  if (!conectarDadosCelulares()) {
    return false;
  }

  SerialMon.print("Conectando ao AWS IoT Core: ");
  SerialMon.println(AWS_IOT_ENDPOINT);

  // AWS IoT Core usa autenticacao X.509; nao enviar usuario/senha MQTT.
  if (!mqtt.connect(AWS_IOT_THING_NAME)) {
    SerialMon.print("Falha MQTT. Estado PubSubClient: ");
    SerialMon.println(mqtt.state());
    return false;
  }

  SerialMon.println("Conectado ao AWS IoT Core!");
  Serial.print("[MQTT] Publicando em: ");
  Serial.println(MQTT_TOPIC_TELEMETRIA_AWS);
  return true;
}

bool mqttConectado() {
  return mqtt.connected();
}

bool publicarMQTTBinario(const uint8_t *payload, size_t tamanho) {
  if (payload == nullptr || tamanho == 0 || tamanho > UINT_MAX) {
    return false;
  }

  if (!mqtt.connected()) {
    return false;
  }

  return mqtt.publish(
    MQTT_TOPIC_TELEMETRIA_AWS,
    payload,
    static_cast<unsigned int>(tamanho),
    false);
}

bool processarMQTT() {
  if (!mqtt.connected()) {
    return false;
  }

  // Deve ser chamada frequentemente pela task MQTT_TX.
  mqtt.loop();
  return mqtt.connected();
}

void desconectarMQTT() {
  if (mqtt.connected()) {
    mqtt.disconnect();
  }
}
