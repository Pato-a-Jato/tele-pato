// Camada de comunicacao MQTT/AWS do Pato a Jato.
// O modem e o PubSubClient sao acessados exclusivamente por este modulo.

#define TINY_GSM_MODEM_SIM7000SSL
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

// LilyGO T-SIM7000G ESP32
static constexpr int MODEM_PWRKEY_PIN = 4;
static constexpr int MODEM_DTR_PIN = 25;
static constexpr int MODEM_RX_PIN = 26;
static constexpr int MODEM_TX_PIN = 27;
static constexpr int BOARD_LED_PIN = 12;
static constexpr uint32_t MODEM_PWRKEY_PULSE_MS = 1000;

static constexpr uint8_t TLS_MUX = 0;
static constexpr uint16_t MQTT_KEEP_ALIVE_SECONDS = 60;
static constexpr uint16_t MQTT_SOCKET_TIMEOUT_SECONDS = 30;
static constexpr uint16_t MQTT_BUFFER_SIZE = 512;

static const char NOME_CA_CERT[] = "rootCA.pem";
static const char NOME_CLIENT_CERT[] = "client.crt";
static const char NOME_CLIENT_KEY[] = "client.key";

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

static void pulsarPwrKey() {
  digitalWrite(MODEM_PWRKEY_PIN, LOW);
  delay(100);
  digitalWrite(MODEM_PWRKEY_PIN, HIGH);
  delay(MODEM_PWRKEY_PULSE_MS);
  digitalWrite(MODEM_PWRKEY_PIN, LOW);
}

bool inicializarModem() {
  if (!modemHardwareInicializado) {
    SerialMon.println("Inicializando LilyGO T-SIM7000G...");

    pinMode(BOARD_LED_PIN, OUTPUT);
    digitalWrite(BOARD_LED_PIN, HIGH);

    // DTR em LOW impede que a UART do SIM7000G entre em sleep.
    pinMode(MODEM_DTR_PIN, OUTPUT);
    digitalWrite(MODEM_DTR_PIN, LOW);

    pinMode(MODEM_PWRKEY_PIN, OUTPUT);
    digitalWrite(MODEM_PWRKEY_PIN, LOW);

    SerialAT.setRxBufferSize(4096);
    SerialAT.begin(115200, SERIAL_8N1, MODEM_RX_PIN, MODEM_TX_PIN);

    // PWRKEY no SIM7000G e toggle (~1s liga, >=1.2s desliga): so pulsa se nao responder AT.
    if (!modem.testAT(1000)) {
      pulsarPwrKey();
      bool respondeu = false;
      for (int tentativa = 0; tentativa < 20; tentativa++) {
        if (modem.testAT(1000)) {
          respondeu = true;
          break;
        }
      }
      if (!respondeu) {
        SerialMon.println("Falha: SIM7000G sem resposta AT!");
        return false;
      }
    }

    SerialMon.println("Inicializando modem...");
    if (!modem.init()) {
      SerialMon.println("Falha ao inicializar o modem!");
      return false;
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

  // Liga alimentacao 3.3 V da antena GPS ativa na LilyGO T-SIM7000G (GPIO interno 48).
  modem.sendAT("+CGPIO=0,48,1,1");
  if (modem.waitResponse(3000L) != 1) {
    SerialMon.println("[GPS] Aviso: falha ao habilitar antena ativa (+CGPIO=0,48,1,1).");
  }

  if (!modem.enableGPS()) {
    SerialMon.println("[GPS] Falha ao ligar GNSS (+CGNSPWR=1).");
    gpsInicializado = false;
    return false;
  }

  gpsInicializado = true;
  SerialMon.println("[GPS] GNSS habilitado.");
  return true;
}

bool lerGPS(DadosGPS &saida) {
  if (!modemHardwareInicializado || !gpsInicializado) {
    return false;
  }

  float lat = 0.0f;
  float lon = 0.0f;
  float speed = 0.0f;
  float alt = 0.0f;
  int vsat = 0;
  int usat = 0;
  int year = 0, month = 0, day = 0, hour = 0, minute = 0, second = 0;

  // shortcut: modem.getGPS usa float 32-bit (~38 cm de resolucao em lat/lon, abaixo do erro tipico de 2.5 m do GNSS); trocar por parse de getGPSraw() com strtod se usar RTK
  if (!modem.getGPS(&lat, &lon, &speed, &alt, &vsat, &usat, nullptr,
                    &year, &month, &day, &hour, &minute, &second)) {
    return false;
  }

  if (lat < -90.0f || lat > 90.0f || lon < -180.0f || lon > 180.0f ||
      (lat == 0.0f && lon == 0.0f)) {
    return false;
  }

  // TinyGSM retorna -9999 quando um campo opcional do +CGNSINF vem vazio.
  if (alt <= -9000.0f) alt = 0.0f;
  if (speed < 0.0f) speed = 0.0f;

  int sats = (usat > 0 && usat <= 255) ? usat : ((vsat > 0 && vsat <= 255) ? vsat : 0);

  saida.latitude = static_cast<double>(lat);
  saida.longitude = static_cast<double>(lon);
  saida.altitude_m = alt;
  saida.velocidade_kmh = speed;  // +CGNSINF do SIM7000G ja retorna velocidade em km/h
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

  SerialMon.println("Provisionando/associando identidade X.509 no SIM7000G...");

  if (!secureClient.addCertificate(
        NOME_CA_CERT, AWS_SERVER_CERTIFICATE,
        static_cast<uint16_t>(strlen(AWS_SERVER_CERTIFICATE)))) {
    SerialMon.println("Falha ao gravar Amazon Root CA 1 no modem!");
    return false;
  }

  if (!secureClient.addCertificate(
        NOME_CLIENT_CERT, AWS_CLIENT_CERTIFICATE,
        static_cast<uint16_t>(strlen(AWS_CLIENT_CERTIFICATE)))) {
    SerialMon.println("Falha ao gravar certificado do dispositivo no modem!");
    return false;
  }

  if (!secureClient.addCertificate(
        NOME_CLIENT_KEY, AWS_CLIENT_PRIVATE_KEY,
        static_cast<uint16_t>(strlen(AWS_CLIENT_PRIVATE_KEY)))) {
    SerialMon.println("Falha ao gravar chave privada no modem!");
    return false;
  }

  // shortcut: teste de isolamento sem cacert para verificar erro 26 (wildcard CN no CAOPEN do SIM7000G); manter mTLS via clientcert
  // if (!secureClient.setCertificate(NOME_CA_CERT)) {
  //   SerialMon.println("Falha ao associar Amazon Root CA 1!");
  //   return false;
  // }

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
  Serial.print("[MQTT] Topico CAN: ");
  Serial.println(MQTT_TOPIC_TELEMETRIA_AWS);
  Serial.print("[MQTT] Topico GPS: ");
  Serial.println(MQTT_TOPIC_TELEMETRIA_AWS_GPS);
  return true;
}

bool mqttConectado() {
  return mqtt.connected();
}

static bool publicarNoTopico(const char *topico, const uint8_t *payload, size_t tamanho) {
  if (topico == nullptr || payload == nullptr || tamanho == 0 || tamanho > UINT_MAX) {
    return false;
  }

  if (!mqtt.connected()) {
    return false;
  }

  return mqtt.publish(
    topico,
    payload,
    static_cast<unsigned int>(tamanho),
    false);
}

bool publicarMQTTBinario(const uint8_t *payload, size_t tamanho) {
  return publicarNoTopico(MQTT_TOPIC_TELEMETRIA_AWS, payload, tamanho);
}

bool publicarMQTTGPS(const uint8_t *payload, size_t tamanho) {
  return publicarNoTopico(MQTT_TOPIC_TELEMETRIA_AWS_GPS, payload, tamanho);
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
