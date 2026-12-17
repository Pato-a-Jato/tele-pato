# Popygua – Telemetria da equipe Pato a Jato

Projeto desenvolvido no semestre 2026/2 na disciplina de **Desenvolvimento de Aplicações para Internet das Coisas**, do curso de Engenharia de Computação da Universidade Tecnológica Federal do Paraná (UTFPR), Campus Pato Branco.

## Integrantes

- Isaque Silva Santana
- Tony Evaristo Magalhães Melo
- Yuri Gabriel dos Reis Souza

## Sobre o projeto

O Popygua é o protótipo de eficiência energética da equipe Pato a Jato da UTFPR. O sistema de telemetria lê os dados da central de injeção pela rede CAN. O ESP32 acrescenta a posição quando o GNSS fornece uma leitura válida e transmite os dados pela rede celular ao AWS IoT Core. Uma função Lambda decodifica o pacote PJ v3 e grava os dados no DynamoDB.

O ensaio documentado até aqui é uma caminhada a pé com GNSS, realizada em 09/12/2026. Ele valida a aquisição GNSS, a publicação na nuvem e a integração da plataforma. Ensaios no veículo, com comparação entre as mensagens enviadas e as recebidas na AWS IoT Core, são trabalho futuro.

---

# Pato a Jato — Telemetria (PJ v3)

Sistema de telemetria automotiva em tempo real da equipe **Pato a Jato**. O firmware embarcado roda em **ESP32 (LilyGO T-A7670E-FASE)** com FreeRTOS, lê os frames da ECU Injepro via barramento CAN (**MCP2515**) e as coordenadas do **GNSS/GPS integrado**, empacota tudo no protocolo binário **PJ v3 (`62 bytes`)** e transmite via **MQTT sobre TLS (mTLS X.509)** para o **AWS IoT Core**, onde uma **AWS Lambda** decodifica e persiste os registros no **Amazon DynamoDB**.

---

## Arquitetura do Sistema

```text
[ECU Injepro (0x7FB @ 1 Mbps)] ──► [MCP2515 (SPI)] ──► [ESP32 Core 1: CAN_RX]
                                                               │
                                                        filaTelemetria (1 item)
                                                               │
                                                               ▼
[GNSS A7670E-FASE (1 Hz)] ───────────────────────────► [ESP32 Core 0: MQTT_TX]
                                                               │
                                                PJ v3 (62 B) @ MQTT_PUBLISH_INTERVAL_MS (1000 ms)
                                                Tópico: <device_id>/telemetria (TLS mTLS X.509)
                                                               │
                                                               ▼
[AWS IoT Core] ──► [IoT Rule] ──► [Lambda (lambda_function.py)] ──► [DynamoDB]
```

### Protocolo PJ v3 (`62 bytes`, big-endian)
* **Cabeçalho (`8 B`):** `boot_id` (`uint32`) + `sequence` (`uint32`).
* **Dados CAN (`32 B`):** 4 frames da Injepro (`rpm`, velocidade, pressão/temp. de óleo, temp. motor, pressão/temp. combustível, `tps`, `map`, temp. ar, temp. exaustão, lambda, marcha, erro ECU) validados pelos marcadores `0x1B00` e `0x1EFC`.
* **Dados GNSS (`22 B`):** `latitude` (`×10⁷`), `longitude` (`×10⁷`), `altitude_m` (`×10`), `velocidade_gps_kmh` (`×10`), `gps_utc_epoch`, `satelites`, `fix` (`0`/`1`) e marcador final `0x4750`.
* **Sem fix GPS (`fix == 0`):** os bytes de posição vão zerados e a telemetria da CAN continua sendo publicada normalmente; na Lambda, `gps_fix` é salvo como `False` e os campos de coordenadas são omitidos para evitar pontos `(0, 0)` no mapa.

---

## Estrutura do Repositório

* `tele-pato-firmware/` — Firmware ESP32 (`tele-pato-firmware.ino`, `mqtt-config.h/.cpp`, `protocolo-pj.h/.cpp`, `tele-can-frame.h`, `secrets_example.h`).
* `TinyGSM2/` — Cópia mantida pelo projeto com suporte a mTLS X.509 (`TinyGsmClientA7672x.h` com checagem `AT+CCERTLIST` e GNSS via `AT+CGNSSPWR`/`AT+CGNSSINFO`).
* `lambda_function.py` — Função AWS Lambda que decodifica o pacote PJ v3 e grava no DynamoDB.
* `test_lambda_function.py` — Testes unitários da Lambda (com fix, sem fix, idempotência e rejeição de pacotes inválidos).
* `documents/` — Datasheets, notas técnicas e guia de portabilidade ([Portabilidade-A7670E-SIM7000G.md](documents/notes/Portabilidade-A7670E-SIM7000G.md)).
* `tele-collector/` — Subscriber Python legado de bancada para o protocolo PJ v2.

> **Nota sobre placas:** a branch `main` é voltada para a **LilyGO T-A7670E-FASE** (LTE Cat-1 + GNSS embutido). Para a **LilyGO T-SIM7000G**, consulte a branch `SIM7000-PJ-V3` e o guia [Portabilidade-A7670E-SIM7000G.md](documents/notes/Portabilidade-A7670E-SIM7000G.md).

O painel web está em um repositório separado: [web-tele-pato](https://github.com/Pato-a-Jato/web-tele-pato).

---

## 1. Hardware (`LilyGO T-A7670E-FASE`)

1. Insira um **Nano-SIM** com plano de dados ativo e APN conhecida.
2. Conecte a antena LTE ao conector IPEX identificado como **SIM** (LTE Main). Sem essa antena, o modem não registra na rede celular.
3. Conecte a antena GNSS ao conector IPEX identificado como **GNSS** (se ainda não houver sinal de satélite, o envio da CAN continua normalmente).
4. **Módulo CAN MCP2515 (8 MHz, 1 Mbps):** conecte nos pinos `CS=13`, `SCK=18`, `MISO=19`, `MOSI=23` e `INT=32`. **Mantenha o slot microSD vazio** (`GPIO 13` é compartilhado com `SD_CS` e `GPIO 2` com `SD_MISO`).
5. **Alimentação (mínimo 2 A de pico):** para gravação e depuração serial rápida, a porta USB-C do PC costuma bastar (use preferencialmente cabo **USB-A para USB-C**, conforme recomendação da LilyGO). Porém, para **testes com dados reais** (transmissão LTE/GSM contínua + GNSS + MCP2515), alimente a placa com uma **fonte de 5 V capaz de fornecer pelo menos 2 A** (via USB-C ou pino `VBUS`, sem exceder `5 V`) ou com **bateria Li-ion/LiPo 18650 (3,7 V / 4,2 V máx.)** capaz de sustentar picos de descarga (`GPIO 12` já é mantido em `HIGH` pelo firmware).
   * **Por quê:** segundo o guia oficial da LilyGO (`docs/en/esp32/a7670-esp32`) e o *Hardware Design* do SIMCom `A7670E`, o modem gera **picos instantâneos de corrente de até ~2 A** durante o registro na rede celular e rajadas de transmissão RF. Fontes ou portas USB fracas (limitadas a `500–900 mA`) deixam a tensão cair abaixo do limite mínimo (`< 5 V` no `VBUS` / `< 3,4 V` no `VBAT`), provocando quedas da conexão celular, falha na inicialização do modem ou reinícios por *brownout* no ESP32.

Documentação de referência da placa: [LilyGO T-A7670X](https://wiki.lilygo.cc/products/t-sim-series/t-a7670/) e [especificações oficiais T-A7670 ESP32](https://github.com/Xinyuan-LilyGO/LilyGo-Modem-Series/blob/main/docs/en/esp32/a7670-esp32/README.MD).

---

## 2. Instalar as Bibliotecas (Arduino IDE)

1. Copie a pasta completa **`TinyGSM2/`** deste repositório para a pasta `libraries` do Arduino (no Windows, normalmente `Documents\Arduino\libraries\TinyGSM2`; no Linux, `~/Arduino/libraries/TinyGSM2`).
   > Sempre que alterar algum arquivo em `TinyGSM2/` no repositório, sincronize a cópia em `libraries/` (ou compile via `arduino-cli --library "...\tele-pato\TinyGSM2"`).
2. Remova ou mova para fora de `libraries/` outras cópias de `TinyGSM` / `TinyGSM2` para evitar conflito de `#include <TinyGsmClient.h>`.
3. Instale pelo Library Manager da Arduino IDE:
   * **PubSubClient**
   * **mcp_can** (Cory J. Fowler)
4. Feche e reabra a Arduino IDE. Selecione a placa **ESP32 Wrover Module** (`esp32:esp32:esp32wrover`).

---

## 3. Configurar os Segredos (`secrets.h`)

1. Copie `tele-pato-firmware/secrets_example.h` para `tele-pato-firmware/secrets.h`.
2. Preencha no `secrets.h`:
   * `APN`, `GPRS_USER`, `GPRS_PASS` e `SIM_PIN` da operadora.
   * `AWS_IOT_ENDPOINT` (`...-ats.iot.<regiao>.amazonaws.com`), `AWS_IOT_PORT` (`8883`) e `AWS_IOT_THING_NAME`.
   * `MQTT_TOPIC_TELEMETRIA_AWS` no formato `"<THING_NAME>/telemetria"`.
   * Os três certificados PEM: `AWS_SERVER_CERTIFICATE` (Amazon Root CA 1), `AWS_CLIENT_CERTIFICATE` e `AWS_CLIENT_PRIVATE_KEY`.
3. **Nunca faça commit de `secrets.h`** (já listado no `.gitignore`) e nunca compartilhe a chave privada.

---

## 4. Configuração na AWS

1. **AWS IoT Policy** (anexada ao certificado da Thing):
   * Permitir `iot:Connect` em `arn:aws:iot:<REGIAO>:<CONTA>:client/<THING_NAME>`.
   * Permitir `iot:Publish` em `arn:aws:iot:<REGIAO>:<CONTA>:topic/<THING_NAME>/telemetria`.
2. **AWS IoT Rule** (encaminhando para a Lambda de ingestão):
   ```sql
   SELECT encode(*, 'base64') AS data, timestamp() AS timestamp_ms, topic() AS topic
   FROM '+/telemetria'
   ```
3. **AWS Lambda (`lambda_function.py`):**
   * Definir a variável de ambiente `TABLE_NAME` com o nome da tabela DynamoDB.
   * Garantir permissão `dynamodb:PutItem` na role da Lambda.
4. **Amazon DynamoDB (Single-Table):**
   * `pk` (`S`): `"{device_id}#TELEMETRIA#{YYYY-MM-DD}"`
   * `sk` (`S`): `"{timestamp_ms:013d}#{boot_id:08X}#{sequence:010d}"`

---

## 5. Testes em Bancada e Verificação

* **Simulação sem ECU / sem satélite (`tele-pato-firmware.ino`):**
  * `#define SIMULAR_CAN 1` — gera amostras CAN válidas sem precisar do MCP2515.
  * `#define SIMULAR_GPS 1` — gera trajeto circular simulado sem precisar de fix de satélite.
  * **Antes de ir para a pista:** certifique-se de deixar `#define SIMULAR_CAN 0` e `#define SIMULAR_GPS 0`.
* **Monitoramento Serial (`115200 bps`):**
  * A cada `5 s`, o `loop()` imprime `[STAT] INT=... RX=... OutrosID=... DLCInv=... Val=... Rej=... PubOK=... PubFalha=...`.
  * Para inspecionar comandos AT/URC, descomente `// #define DUMP_AT_COMMANDS` em `mqtt-config.cpp` (desative em produção).
* **Testes unitários da Lambda:**
  ```bash
  python -m unittest test_lambda_function.py -v
  ```

---

## Observações Operacionais

* O `mqtt.loop()` deve ser executado continuamente pela task `MQTT_TX` (Core 0) para manter o keep-alive e drenar o socket TLS.
* Nunca acesse `modem`, `SerialAT`, `secureClient` ou `mqtt` a partir da task `CAN_RX` (Core 1).
* `addCertificate()` consulta `AT+CCERTLIST` para evitar regravações desnecessárias na flash do modem; ao rotacionar um certificado mantendo o mesmo nome, remova o antigo antes com `deleteCertificate()`.
* Antes de produção, revogue qualquer certificado cuja chave privada tenha sido exposta e gere um novo par por dispositivo.

---

## Reprodução dos ensaios

O código do firmware, da biblioteca adaptada e da função de ingestão está neste repositório. O código do painel web está em [web-tele-pato](https://github.com/Pato-a-Jato/web-tele-pato). As versões usadas no ensaio documentado são:

- **Firmware:** revisão `d26d1b5`, com `MQTT_PUBLISH_INTERVAL_MS = 1000`, `SIMULAR_CAN = 0` e `SIMULAR_GPS = 0`. A pasta `tele-pato-firmware/` não foi alterada desde `d26d1b5`.
- **TinyGSM2:** versão 1.0.4 adaptada, revisão `7f5dafd`.
- **Função Lambda (`lambda_function.py`):** revisão `cdf38b1`.
- **Painel web (AWS Amplify):** repositório `web-tele-pato`, branch `main`, revisão `5cb3cda` (ou posterior), disponível em https://web-tele-pato.amplify.app/.

Para reproduzir a montagem, siga as seções 1 a 4 deste README. Para testar sem ECU e sem GNSS, use `SIMULAR_CAN 1` e `SIMULAR_GPS 1`, conforme a seção 5.

---

## Uso de inteligência artificial generativa

Usamos Claude Haiku 5.5, da Anthropic, como ferramenta de inteligência artificial generativa em duas frentes. Na documentação e na redação do artigo, a ferramenta gerou e revisou trechos de texto e propôs trechos de código LaTeX. Na análise dos registros de ensaio, a ferramenta propôs e executou scripts em Python para calcular os indicadores de recepção e gerar as figuras. Esses scripts não fazem parte deste repositório. Não houve geração de código do firmware. Todo conteúdo gerado foi revisado pelos autores e conferido com os registros dos ensaios e com o histórico do repositório. Assumimos a responsabilidade pela versão final.

---

## Licença

O código próprio da equipe está sob a [licença MIT](LICENSE). A biblioteca TinyGSM2 mantém a [licença LGPL v3](TinyGSM2/LICENSE) e os créditos de seus autores.

---

## Créditos

Projeto desenvolvido com a equipe Pato a Jato, da Universidade Tecnológica Federal do Paraná, Campus Pato Branco: https://www.pb.utfpr.edu.br/patoajato/# Pato a Jato — Telemetria (PJ v3)

Sistema de telemetria automotiva em tempo real da equipe **Pato a Jato**. O firmware embarcado roda em **ESP32 (LilyGO T-A7670E-FASE)** com FreeRTOS, lê os frames da ECU Injepro via barramento CAN (**MCP2515**) e as coordenadas do **GNSS/GPS integrado**, empacota tudo no protocolo binário **PJ v3 (`62 bytes`)** e transmite via **MQTT sobre TLS (mTLS X.509)** para o **AWS IoT Core**, onde uma **AWS Lambda** decodifica e persiste os registros no **Amazon DynamoDB**.

---

## Arquitetura do Sistema

```text
[ECU Injepro (0x7FB @ 1 Mbps)] ──► [MCP2515 (SPI)] ──► [ESP32 Core 1: CAN_RX]
                                                               │
                                                        filaTelemetria (1 item)
                                                               │
                                                               ▼
[GNSS A7670E-FASE (1 Hz)] ───────────────────────────► [ESP32 Core 0: MQTT_TX]
                                                               │
                                                PJ v3 (62 B) @ MQTT_PUBLISH_INTERVAL_MS (1000 ms)
                                                Tópico: <device_id>/telemetria (TLS mTLS X.509)
                                                               │
                                                               ▼
[AWS IoT Core] ──► [IoT Rule] ──► [Lambda (lambda_function.py)] ──► [DynamoDB]
```

### Protocolo PJ v3 (`62 bytes`, big-endian)
* **Cabeçalho (`8 B`):** `boot_id` (`uint32`) + `sequence` (`uint32`).
* **Dados CAN (`32 B`):** 4 frames da Injepro (`rpm`, velocidade, pressão/temp. de óleo, temp. motor, pressão/temp. combustível, `tps`, `map`, temp. ar, temp. exaustão, lambda, marcha, erro ECU) validados pelos marcadores `0x1B00` e `0x1EFC`.
* **Dados GNSS (`22 B`):** `latitude` (`×10⁷`), `longitude` (`×10⁷`), `altitude_m` (`×10`), `velocidade_gps_kmh` (`×10`), `gps_utc_epoch`, `satelites`, `fix` (`0`/`1`) e marcador final `0x4750`.
* **Sem fix GPS (`fix == 0`):** os bytes de posição vão zerados e a telemetria da CAN continua sendo publicada normalmente; na Lambda, `gps_fix` é salvo como `False` e os campos de coordenadas são omitidos para evitar pontos `(0, 0)` no mapa.

---

## Estrutura do Repositório

* `tele-pato-firmware/` — Firmware ESP32 (`tele-pato-firmware.ino`, `mqtt-config.h/.cpp`, `protocolo-pj.h/.cpp`, `tele-can-frame.h`, `secrets_example.h`).
* `TinyGSM2/` — Cópia mantida pelo projeto com suporte a mTLS X.509 (`TinyGsmClientA7672x.h` com checagem `AT+CCERTLIST` e GNSS via `AT+CGNSSPWR`/`AT+CGNSSINFO`).
* `lambda_function.py` — Função AWS Lambda que decodifica o pacote PJ v3 e grava no DynamoDB.
* `test_lambda_function.py` — Testes unitários da Lambda (com fix, sem fix, idempotência e rejeição de pacotes inválidos).
* `documents/` — Datasheets, notas técnicas e guia de portabilidade ([Portabilidade-A7670E-SIM7000G.md](documents/notes/Portabilidade-A7670E-SIM7000G.md)).
* `tele-collector/` — Subscriber Python legado de bancada para o protocolo PJ v2.

> **Nota sobre placas:** a branch `main` é voltada para a **LilyGO T-A7670E-FASE** (LTE Cat-1 + GNSS embutido). Para a **LilyGO T-SIM7000G**, consulte a branch `SIM7000-PJ-V3` e o guia [Portabilidade-A7670E-SIM7000G.md](documents/notes/Portabilidade-A7670E-SIM7000G.md).

---

## 1. Hardware (`LilyGO T-A7670E-FASE`)

1. Insira um **Nano-SIM** com plano de dados ativo e APN conhecida.
2. Conecte a antena LTE ao conector IPEX identificado como **SIM** (LTE Main). Sem essa antena, o modem não registra na rede celular.
3. Conecte a antena GNSS ao conector IPEX identificado como **GNSS** (se ainda não houver sinal de satélite, o envio da CAN continua normalmente).
4. **Módulo CAN MCP2515 (8 MHz, 1 Mbps):** conecte nos pinos `CS=13`, `SCK=18`, `MISO=19`, `MOSI=23` e `INT=32`. **Mantenha o slot microSD vazio** (`GPIO 13` é compartilhado com `SD_CS` e `GPIO 2` com `SD_MISO`).
5. **Alimentação (mínimo 2 A de pico):** para gravação e depuração serial rápida, a porta USB-C do PC costuma bastar (use preferencialmente cabo **USB-A para USB-C**, conforme recomendação da LilyGO). Porém, para **testes com dados reais** (transmissão LTE/GSM contínua + GNSS + MCP2515), alimente a placa com uma **fonte de 5 V capaz de fornecer pelo menos 2 A** (via USB-C ou pino `VBUS`, sem exceder `5 V`) ou com **bateria Li-ion/LiPo 18650 (3,7 V / 4,2 V máx.)** capaz de sustentar picos de descarga (`GPIO 12` já é mantido em `HIGH` pelo firmware).
   * **Por quê:** segundo o guia oficial da LilyGO (`docs/en/esp32/a7670-esp32`) e o *Hardware Design* do SIMCom `A7670E`, o modem gera **picos instantâneos de corrente de até ~2 A** durante o registro na rede celular e rajadas de transmissão RF. Fontes ou portas USB fracas (limitadas a `500–900 mA`) deixam a tensão cair abaixo do limite mínimo (`< 5 V` no `VBUS` / `< 3,4 V` no `VBAT`), provocando quedas da conexão celular, falha na inicialização do modem ou reinícios por *brownout* no ESP32.

Documentação de referência da placa: [LilyGO T-A7670X](https://wiki.lilygo.cc/products/t-sim-series/t-a7670/) e [especificações oficiais T-A7670 ESP32](https://github.com/Xinyuan-LilyGO/LilyGo-Modem-Series/blob/main/docs/en/esp32/a7670-esp32/README.MD).

---

## 2. Instalar as Bibliotecas (Arduino IDE)

1. Copie a pasta completa **`TinyGSM2/`** deste repositório para a pasta `libraries` do Arduino (no Windows, normalmente `Documents\Arduino\libraries\TinyGSM2`; no Linux, `~/Arduino/libraries/TinyGSM2`).
   > Sempre que alterar algum arquivo em `TinyGSM2/` no repositório, sincronize a cópia em `libraries/` (ou compile via `arduino-cli --library "...\tele-pato\TinyGSM2"`).
2. Remova ou mova para fora de `libraries/` outras cópias de `TinyGSM` / `TinyGSM2` para evitar conflito de `#include <TinyGsmClient.h>`.
3. Instale pelo Library Manager da Arduino IDE:
   * **PubSubClient**
   * **mcp_can** (Cory J. Fowler)
4. Feche e reabra a Arduino IDE. Selecione a placa **ESP32 Wrover Module** (`esp32:esp32:esp32wrover`).

---

## 3. Configurar os Segredos (`secrets.h`)

1. Copie `tele-pato-firmware/secrets_example.h` para `tele-pato-firmware/secrets.h`.
2. Preencha no `secrets.h`:
   * `APN`, `GPRS_USER`, `GPRS_PASS` e `SIM_PIN` da operadora.
   * `AWS_IOT_ENDPOINT` (`...-ats.iot.<regiao>.amazonaws.com`), `AWS_IOT_PORT` (`8883`) e `AWS_IOT_THING_NAME`.
   * `MQTT_TOPIC_TELEMETRIA_AWS` no formato `"<THING_NAME>/telemetria"`.
   * Os três certificados PEM: `AWS_SERVER_CERTIFICATE` (Amazon Root CA 1), `AWS_CLIENT_CERTIFICATE` e `AWS_CLIENT_PRIVATE_KEY`.
3. **Nunca faça commit de `secrets.h`** (já listado no `.gitignore`) e nunca compartilhe a chave privada.

---

## 4. Configuração na AWS

1. **AWS IoT Policy** (anexada ao certificado da Thing):
   * Permitir `iot:Connect` em `arn:aws:iot:<REGIAO>:<CONTA>:client/<THING_NAME>`.
   * Permitir `iot:Publish` em `arn:aws:iot:<REGIAO>:<CONTA>:topic/<THING_NAME>/telemetria`.
2. **AWS IoT Rule** (encaminhando para a Lambda de ingestão):
   ```sql
   SELECT encode(*, 'base64') AS data, timestamp() AS timestamp_ms, topic() AS topic
   FROM '+/telemetria'
   ```
3. **AWS Lambda (`lambda_function.py`):**
   * Definir a variável de ambiente `TABLE_NAME` com o nome da tabela DynamoDB.
   * Garantir permissão `dynamodb:PutItem` na role da Lambda.
4. **Amazon DynamoDB (Single-Table):**
   * `pk` (`S`): `"{device_id}#TELEMETRIA#{YYYY-MM-DD}"`
   * `sk` (`S`): `"{timestamp_ms:013d}#{boot_id:08X}#{sequence:010d}"`

---

## 5. Testes em Bancada e Verificação

* **Simulação sem ECU / sem satélite (`tele-pato-firmware.ino`):**
  * `#define SIMULAR_CAN 1` — gera amostras CAN válidas sem precisar do MCP2515.
  * `#define SIMULAR_GPS 1` — gera trajeto circular simulado sem precisar de fix de satélite.
  * **Antes de ir para a pista:** certifique-se de deixar `#define SIMULAR_CAN 0` e `#define SIMULAR_GPS 0`.
* **Monitoramento Serial (`115200 bps`):**
  * A cada `5 s`, o `loop()` imprime `[STAT] INT=... RX=... OutrosID=... DLCInv=... Val=... Rej=... PubOK=... PubFalha=...`.
  * Para inspecionar comandos AT/URC, descomente `// #define DUMP_AT_COMMANDS` em `mqtt-config.cpp` (desative em produção).
* **Testes unitários da Lambda:**
  ```bash
  python -m unittest test_lambda_function.py -v
  ```

---

## Observações Operacionais

* O `mqtt.loop()` deve ser executado continuamente pela task `MQTT_TX` (Core 0) para manter o keep-alive e drenar o socket TLS.
* Nunca acesse `modem`, `SerialAT`, `secureClient` ou `mqtt` a partir da task `CAN_RX` (Core 1).
* `addCertificate()` consulta `AT+CCERTLIST` para evitar regravações desnecessárias na flash do modem; ao rotacionar um certificado mantendo o mesmo nome, remova o antigo antes com `deleteCertificate()`.
* Antes de produção, revogue qualquer certificado cuja chave privada tenha sido exposta e gere um novo par por dispositivo.
