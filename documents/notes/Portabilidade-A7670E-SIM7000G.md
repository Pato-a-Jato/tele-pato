# Guia Técnico de Portabilidade: LilyGo T-A7670E-FASE ↔ LilyGo T-SIM7000G (ESP32)

Referência consolidada a partir dos ports e evoluções nas branches `teste-SIM7000G`, `SIM7000-PJ-V3` e `A7670E-PJ-V3` do repositório `tele-pato` (ESP32 + TinyGSM2 + PubSubClient + AWS IoT Core + MCP2515 CAN + GNSS + Protocolo PJ v3 unificado em tópico único).

---

## 1. Visão Geral das Placas

| Característica | LilyGo T-A7670E-FASE (ESP32) | LilyGo T-SIM7000G (ESP32) |
| :--- | :--- | :--- |
| **MCU** | ESP32-WROVER-E (4 MB Flash / 8 MB PSRAM) | ESP32-WROVER-E (4 MB Flash / 8 MB PSRAM) |
| **Modem** | SIMCom `A7670E-FASE` (SKU Q334) | SIMCom `SIM7000G` |
| **Tecnologias Celulares** | LTE Cat-1 (`B1/B3/B5/B7/B8/B20`) + GSM (`900/1800`) | LTE Cat-M1 / NB-IoT + GSM/EGPRS (`850/900/1800/1900`) |
| **GNSS/GPS Embutido** | Sim (interno no `A7670E-FASE`) | Sim (interno, requer alimentação da antena via AT) |
| **Macro TinyGSM2** | `TINY_GSM_MODEM_A7672X` | `TINY_GSM_MODEM_SIM7000SSL` |
| **Driver TinyGSM2** | `TinyGSM2/src/TinyGsmClientA7672x.h` | `TinyGSM2/src/TinyGsmClientSIM7000SSL.h` |
| **Firmware testado (placa)** | `A011B09A7670M7_F` (`A7670M7_B09V01_250619`) | `1529B08SIM7000G` (`QCN: MDM9206_TX3.0.SIM7000G_P1.03_20220415`) |

---

## 2. Mapa de Hardware e Pinagem

| Função | T-A7670E-FASE | T-SIM7000G | Observações de Portabilidade |
| :--- | :---: | :---: | :--- |
| **Modem UART TX (ESP32 → Modem)** | `GPIO 26` | **`GPIO 27`** | **TX e RX são invertidos entre as duas placas** |
| **Modem UART RX (Modem → ESP32)** | `GPIO 27` | **`GPIO 26`** | `SerialAT.begin(115200, SERIAL_8N1, MODEM_RX_PIN, MODEM_TX_PIN)` |
| **Modem PWRKEY** | `GPIO 4` | `GPIO 4` | A7670E: pulso `100–1500 ms` liga / `3000 ms` desliga.<br>SIM7000G: *toggle* — `~1000 ms` liga / **`≥1200 ms` desliga** |
| **Modem RESET** | `GPIO 5` (`HIGH`) | **Não conectado (`NC`)** | No esquemático `T-SIM7000G-200415.pdf`, `R40` é `NC`; não pulsar `GPIO 5` |
| **Power Switch / LED** | `GPIO 12` (`BOARD_POWERON_PIN`, manter `HIGH`) | `GPIO 12` (`BOARD_LED_PIN`, `HIGH` = LED apagado) | Na T-A7670E, `GPIO 12` em `HIGH` é obrigatório em bateria; na T-SIM7000G é apenas LED |
| **Modem DTR** | `GPIO 25` | `GPIO 25` | Na T-SIM7000G, manter `GPIO 25` em `LOW` para impedir *sleep* da UART |
| **CAN MCP2515 (SPI + INT)** | `CS=13, SCK=18, MISO=19, MOSI=23, INT=32` | `CS=13, SCK=18, MISO=19, MOSI=23, INT=32` | Mesmos pinos livres nas duas placas. **Manter o slot microSD vazio** (`GPIO 13` é compartilhado com `SD_CS` e `GPIO 2` com `SD_MISO`) |
| **Antena GPS Ativa (3.3 V)** | Configurada pelo módulo | Pino interno `48` do modem | Na T-SIM7000G, ligar com `AT+CGPIO=0,48,1,1` antes de `AT+CGNSPWR=1` |

---

## 3. Sequência de Inicialização Física do Modem

### T-A7670E-FASE
1. `GPIO 12` (`POWER_ON`) → `HIGH` (aguarda `500 ms`).
2. Pulso de reset em `GPIO 5` (`LOW` → `HIGH` `200 ms` → `LOW`).
3. Pulso `PWRKEY` em `GPIO 4` (`LOW` → `HIGH` `1500 ms` → `LOW`).
4. `SerialAT.begin(115200, SERIAL_8N1, 27, 26)` + `delay(6000)` + `modem.init()`.

### T-SIM7000G
1. `GPIO 12` (`LED`) → `HIGH`; `GPIO 25` (`DTR`) → `LOW`; `GPIO 4` (`PWRKEY`) → `LOW`.
2. `SerialAT.setRxBufferSize(4096)` e `SerialAT.begin(115200, SERIAL_8N1, 26, 27)`.
3. **Checar `modem.testAT(1000)` antes de pulsar `PWRKEY`:**
   - Como a T-SIM7000G não possui `MODEM_RESET_PIN` e `PWRKEY` funciona como *toggle*, pulsar `GPIO 4` após um *soft-reset* do ESP32 desligaria o modem.
   - Somente se `!modem.testAT(1000)`, aplicar pulso de `1000 ms` em `GPIO 4` (`LOW` → `HIGH` `1000 ms` → `LOW`) e aguardar resposta AT (até 20 tentativas de `1 s`).
4. Executar `modem.init()` (envia `ATV1`, `ATE0`, `+CMEE`, `+CLTS=1`, `+CBATCHK=1` e verifica `+CPIN?`).

---

## 4. Diferenças na Pilha AT / TLS (TinyGSM2 → AWS IoT Core)

| Etapa | A7670E (`TinyGsmClientA7672x.h`) | SIM7000G (`TinyGsmClientSIM7000SSL.h`) |
| :--- | :--- | :--- |
| **GPRS / APN** | `+CGDCONT`, `+CGAUTH`, `+CGACT=1,1`, `+CGATT=1`, `+CIPRXGET=1` | `+CGDCONT`, `+CGATT=1`, `+CNCFG=1,"apn"[,"user","pwd",3]`, `+CNACT=1` (ou `+CNACT=1,"apn"`) |
| **Upload de Certificados** | `+CCERTDOWN="<nome>",<len>` | `+CFSINIT` → `+CFSGFIS=3,"<nome>"` → `+CFSWFILE=3,"<nome>",0,<len>,10000` → `+CFSTERM` |
| **Conversão para SSL** | Não necessária | `+CSSLCFG="convert",2,"<ca>"`<br>`+CSSLCFG="convert",1,"<cert>","<key>"` |
| **Versão TLS e SNI** | `+CSSLCFG="sslversion",<mux>,3`<br>`+CSSLCFG="enableSNI",<mux>,1` | `+CSSLCFG="sslversion",0,3`<br>`+CSSLCFG="sni",0,"<host>"` |
| **Vínculo de Certificados** | `+CSSLCFG="cacert"`, `"clientcert"`, `"clientkey"`, `"authmode",<mux>,2` | `+CASSLCFG=<mux>,ssl,1`, `crindex,0`, `"cacert"`, `"clientcert"`, `protocol,0` |
| **Abertura do Socket TLS** | `+CCHSTART` → `+CCHSSLCFG` → `+CCHOPEN=<mux>,"<host>",8883,2` | `+CACID=<mux>` → `+CAOPEN=<mux>,"<host>",8883` |
| **Envio de Dados** | `+CCHSEND=<mux>,<len>` → aguarda `+CCHSEND:` | `+CASEND=<mux>,<len>` → aguarda `OK` direto |
| **Leitura de Dados** | `+CCHRECV=<mux>,<len>` | `+CARECV=<mux>,<len>` |
| **GNSS / GPS** | `AT+CGNSSPWR=1` (`+CGNSSPWR: READY!` em ~7,3 s) / `AT+CGNSSINFO` via `modem.enableGPS()` e `modem.getGPS()` (1 Hz) | `AT+CGPIO=0,48,1,1` → `+CGNSPWR=1` / `+CGNSINF` via `modem.enableGPS()` e `modem.getGPS()` (1 Hz) |

### Correções Aplicadas no Driver `TinyGsmClientA7672x.h`
1. **Proteção da Flash em `addCertificate()`:** consulta `AT+CCERTLIST` antes de gravar; se `"<nome>"` já existir no armazenamento interno (`AmazonRootCA1.pem`, `certificate.pem`, `private-key.pem`), pula o upload. Também corrigidas as aspas obrigatórias em `+CCERTDOWN="<nome>",<len>` e `+CCERTDELE="<nome>"`.
2. **Suporte completo a GNSS (`TinyGsmGPS`):** implementados `enableGPSImpl()` (checa `+CGNSSPWR?` e aguarda `+CGNSSPWR: READY!` por até 30 s), `disableGPSImpl()`, `getGPSrawImpl()` e `getGPSImpl()` sobre `AT+CGNSSINFO` (compatível com 3 ou 4 colunas de satélites e coordenadas em `dd.dddddd` ou `ddmm.mmmmmm`).
3. **Evitar `AT+CGNSSTST=1` em operação normal:** no firmware `A011B09A7670M7_F`, ativar o streaming NMEA bruto antes da estabilização bloqueia respostas subsequentes de `AT+CGNSSINFO`; usar apenas `AT+CGNSSPWR=1` + `AT+CGNSSINFO`.

### Correções Aplicadas no Driver `TinyGsmClientSIM7000SSL.h`
1. **Suporte a mTLS X.509:** adicionados `addCertificate`, `deleteCertificate` e `setClientCredentials` em `GsmClientSecureSIM7000SSL`, além da conversão automática (`+CSSLCFG="convert"`) uma vez por ciclo de `init()`.
2. **Proteção da Flash do Modem:** `addCertificateImpl` consulta `+CFSGFIS=3,"<nome>"` e pula a regravação se o arquivo já existir com o mesmo tamanho.
   - *Limite conhecido (`shortcut`):* se rotacionar para um PEM diferente com exatamente o mesmo número de bytes, chamar `deleteCertificate()` antes.
3. **Bug de aspas no `+CNCFG`:** corrigida a formatação original da TinyGSM2 quando há usuário e senha (`+CNCFG=1,"apn","user","pwd",3`), usando `+CNACT=1` para preservar as credenciais configuradas.
4. **Drenagem de `+APP PDP: DEACTIVE`:** no `gprsDisconnectImpl()`, aguarda o URC de desativação para evitar que vaze para o próximo `gprsConnectImpl()`.
5. **Compatibilidade do `+CASEND`:** o firmware LilyGO SIM7000G responde apenas `OK` após o envio dos bytes (sem `+CASEND: <cid>,<res>,<len>`); `modemSend()` passou a aguardar `OK` com timeout de `15 s` e `handleURCs()` descarta `+CASEND:` caso um firmware mais antigo o emita.

---

## 5. Certificados e Requisitos do AWS IoT Core no SIM7000G

- **Nomes de arquivo no `/customer/` do SIM7000G:** usar nomes curtos (≤ 20 caracteres), alfanuméricos com extensão `.pem`/`.crt`/`.key` e sem hífen: `rootCA.pem`, `client.crt`, `client.key`.
- **Formato da chave privada (`secrets.h`):** o conversor QAPI do SIM7000G exige RSA tradicional (**PKCS#1**, cabeçalho `-----BEGIN RSA PRIVATE KEY-----`). Chaves PKCS#8 (`-----BEGIN PRIVATE KEY-----`) falham no `AT+CSSLCFG="convert",1`. Se necessário converter:
  ```bash
  openssl rsa -in private.pem.key -out private-rsa.pem.key
  ```
- **Relógio (RTC):** validação TLS depende de data atual. Na operadora testada, o SIM7000G sincroniza automaticamente via NITZ (`+CLTS=1` → `*PSUTTZ` → `AT+CCLK?`).

---

## 6. Limitação Conhecida (`+CAOPEN: 0,26`) e Caminho para Produção

- **Comportamento observado:** no módulo com firmware `1529B08SIM7000G` (`QCN: MDM9206_TX3.0.SIM7000G_P1.03_20220415`), mesmo com RTC válido (`26/12/05`), SNI configurado e certificados convertidos com `OK`, o comando `AT+CAOPEN` falha com código **`26`** (*Certificate's common name does not match and time expired*) ao validar o certificado *wildcard* da AWS (`*.iot.us-east-2.amazonaws.com`) via `cacert`.
- **Isolamento validado em bancada:** omitindo `secureClient.setCertificate(NOME_CA_CERT)` e mantendo `clientcert` + `client.key` + `sni`, o handshake conclui (`+CAOPEN: 0,0`), conecta ao AWS IoT Core e publica pacotes binários normalmente.
- **Risco em produção:** sem `cacert`, o dispositivo prova sua identidade para a AWS (mTLS do cliente), mas **não valida o certificado do servidor** (exposto a MITM).
- **Soluções definitivas para produção no SIM7000G:**
  1. Atualizar o firmware do SIM7000G para `1529B11SIM7000G` / `QCN: MDM9206_TX3.0.SIM7000G_P1.03C_20240911` (versão validada pela LilyGO com AWS IoT Core).
  2. Ou migrar `mqtt-config.cpp` para o cliente MQTTS nativo do SIM7000G (`AT+SMSSL` + `AT+SMCONF` + `AT+SMCONN` + `AT+SMPUB`), conforme o exemplo oficial `MqttsBuiltlnAWS.ino` em `LilyGo-Modem-Series`.

---

## 7. Arquivos Alterados e Sincronização na Arduino IDE

Arquivos modificados/mantidos nas branches `SIM7000-PJ-V3` e `A7670E-PJ-V3` (`tele-pato`):
- `TinyGSM2/src/TinyGsmClientA7672x.h` — GNSS (`+CGNSSPWR`/`+CGNSSINFO`), checagem `+CCERTLIST` e correção de aspas no `+CCERTDOWN`/`+CCERTDELE`.
- `TinyGSM2/src/TinyGsmClientSIM7000SSL.h` — mTLS, FS de certificados, correções de `+CNCFG` e `+CASEND`.
- `tele-pato-firmware/protocolo-pj.h` e `protocolo-pj.cpp` — struct `DadosGPS` e `montaPacotePJv3()` (pacote unificado de **62 bytes** big-endian: 8 B header + 32 B CAN + 22 B GPS).
- `tele-pato-firmware/mqtt-config.h` e `mqtt-config.cpp` — configuração específica de cada placa (`TINY_GSM_MODEM_A7672X` na `A7670E-PJ-V3` / `TINY_GSM_MODEM_SIM7000SSL` na `SIM7000-PJ-V3`), `inicializarGPS()`, `lerGPS()`, `publicarMQTTBinario()` em tópico único (`MQTT_TOPIC_TELEMETRIA_AWS`) e toggle `// #define DUMP_AT_COMMANDS`.
- `tele-pato-firmware/tele-pato-firmware.ino` — fila unitária `AmostraCAN` (`sequencia` + 32 B CAN), montagem do pacote PJ v3 (CAN + GPS) na task `MQTT_TX` (Core 0) a cada `5000 ms`, e flags `#define SIMULAR_CAN` e `#define SIMULAR_GPS`.
- `tele-pato-firmware/secrets_example.h` — modelo atualizado para tópico único (`"NOME_DA_THING/telemetria"`).
- `lambda_function.py` e `test_lambda_function.py` — decodificador PJ v3 unificado (`62 bytes`), roteamento do tópico único `<device_id>/telemetria`, gravação unificada no DynamoDB (`pk = "{device_id}#TELEMETRIA#{date}"`) e testes unitários.

> **Importante (Arduino IDE):** sempre que alterar qualquer arquivo em `tele-pato/TinyGSM2/`, copie a pasta completa para `C:\Users\isaqu\Documents\Arduino\libraries\TinyGSM2` (ou compile via `arduino-cli --library "...\tele-pato\TinyGSM2"`), caso contrário a IDE compilará contra a cópia desatualizada.

---

## 8. Controles Rápidos para Testes Futuros

- **Dump de comandos AT (`mqtt-config.cpp`):** descomentar `// #define DUMP_AT_COMMANDS` para inspecionar todo o tráfego AT/URC via `StreamDebugger` na Serial. *(Atenção: imprime o conteúdo dos PEMs caso sejam gravados na flash durante a execução).*
- **Simulação CAN sem MCP2515 (`tele-pato-firmware.ino`):** definir `#define SIMULAR_CAN 1` para gerar os 32 bytes CAN válidos (marcadores `0x1B00` e `0x1EFC`) a cada `1 s` e pular `SPI`/`CAN0.begin()`/`attachInterrupt()`.
- **Simulação GPS sem satélite (`tele-pato-firmware.ino`):** definir `#define SIMULAR_GPS 1` para gerar um trajeto circular de 36 passos em Pato Branco (`fix = 1`, `satelites = 9`, `utc_epoch` avançando a cada `5 s`) e pular `inicializarGPS()`.
  - *Combinações de bancada (sem MCP2515):* use `SIMULAR_CAN 1` + `SIMULAR_GPS 1` para validar gráficos + mapa, ou `SIMULAR_CAN 1` + `SIMULAR_GPS 0` para validar CAN simulada com GPS real (sem fix indoor, publica `gps.fix = 0` normalmente). Não use `SIMULAR_CAN 0` sem MCP2515 conectado, pois o `setup()` aguarda o MCP2515 e o pacote único só publica com amostra CAN na fila.
- **Testes locais da Lambda:** executar `python -m unittest test_lambda_function.py -v` na raiz de `tele-pato` para validar decodificação PJ v3 (com e sem fix), idempotência e rejeições antes de subir para a AWS.

---

## 9. Checklist para Portabilidade (`T-A7670E-FASE` ↔ `T-SIM7000G`)

- [ ] Conferir no repositório oficial `LilyGo-Modem-Series` (`utilities.h` + esquemático) a pinagem exata: `TX`, `RX` (**invertidos entre A7670E e SIM7000G**), `PWRKEY`, `RESET`, `POWER_ON`/`LED`, `DTR` e conflitos com SPI/SD.
- [ ] Ajustar sequência de boot em `mqtt-config.cpp`: `POWER_ON` (`GPIO 12`) + `RESET` (`GPIO 5`) na T-A7670E vs `DTR` (`GPIO 25` em `LOW`) + checagem `modem.testAT()` antes de pulsar `PWRKEY` na T-SIM7000G.
- [ ] Atualizar a macro `TINY_GSM_MODEM_*` em `mqtt-config.cpp` (`TINY_GSM_MODEM_A7672X` ou `TINY_GSM_MODEM_SIM7000SSL`) e sincronizar `TinyGSM2` na pasta `libraries` da Arduino IDE.
- [ ] Confirmar suporte a mTLS no driver escolhido (`addCertificate`, `setCertificate`, `setClientCredentials`, SNI e TLS 1.2) e formato da chave privada em `secrets.h` (**PKCS#1 `RSA PRIVATE KEY`** obrigatório no SIM7000G).
- [ ] Adaptar `inicializarGPS()` e `lerGPS()` ao modem-alvo (ver Seção 10.4): `AT+CGPIO=0,48,1,1` + `modem.enableGPS()`/`modem.getGPS()` na T-SIM7000G **ou** `AT+CGNSSPWR=1` + `AT+CGNSSINFO` na T-A7670E-FASE (convertendo velocidade de nós para km/h).
- [ ] Conferir em `secrets.h` o tópico único `MQTT_TOPIC_TELEMETRIA_AWS` no formato `"<device_id>/telemetria"` (sem `/can` nem `/gps`), alinhado à IoT Policy e à IoT Rule da AWS.
- [ ] Validar com `DUMP_AT_COMMANDS`: registro celular (`+CEREG`/`+CGREG`), IP (`+CNACT?`/`+CGPADDR`), hora (`+CCLK?`), abertura TLS (`+CAOPEN: 0,0` / `+CCHOPEN: 0,0`) e publicação dos 62 bytes PJ v3.
- [ ] Antes de ir para pista/produção: desativar `DUMP_AT_COMMANDS`, definir `SIMULAR_CAN 0` e `SIMULAR_GPS 0`, e reabilitar a validação de `cacert` (no SIM7000G, após atualizar firmware ou migrar para MQTTS nativo).

---

## 10. Arquitetura PJ v3 (Tópico Único CAN + GPS), AWS e Portabilidade GNSS

### 10.1 Contrato Binário PJ v3 (`62 bytes`, big-endian)
Pacote único gerado por `montaPacotePJv3()` em `protocolo-pj.cpp` e decodificado por `decode_packet()` em `lambda_function.py`:

| Offset | Tamanho | Formato BE | Campo | Observações / Escala |
| :--- | :---: | :---: | :--- | :--- |
| `0..3` | 4 B | `uint32` (`>I`) | `boot_id` | ID aleatório do boot do ESP32 |
| `4..7` | 4 B | `uint32` (`>I`) | `sequence` | Contador sequencial de amostras CAN válidas |
| `8..39` | 32 B | bruto CAN | 4 frames Injepro | Marcador `0x1B00` no offset CAN `12..13` e `0x1EFC` no offset CAN `30..31` |
| `40..43` | 4 B | `int32` (`>i`) | `lat_e7` | `latitude × 10⁷` (faixa `[-90°, 90°]`, `0` se `fix == 0`) |
| `44..47` | 4 B | `int32` (`>i`) | `lon_e7` | `longitude × 10⁷` (faixa `[-180°, 180°]`, `0` se `fix == 0`) |
| `48..51` | 4 B | `int32` (`>i`) | `altitude_dm` | `altitude_m × 10` (resolução `0,1 m`) |
| `52..53` | 2 B | `uint16` (`>H`) | `vel_x10` | `velocidade_gps_kmh × 10` (resolução `0,1 km/h`) |
| `54..57` | 4 B | `uint32` (`>I`) | `gps_utc_epoch` | Unix epoch UTC em segundos do satélite |
| `58` | 1 B | `uint8` (`>B`) | `satelites` | Satélites usados (`usat`, fallback `vsat`) |
| `59` | 1 B | `uint8` (`>B`) | `fix` | `0` = sem fix; `1` = fix válido |
| `60..61` | 2 B | `uint16` (`>H`) | `marcador_final_gps` | Fixo **`0x4750`** (`"GP"`), sempre obrigatório mesmo com `fix == 0` |

- **Comportamento sem fix (`fix == 0`):** `montaPacotePJv3()` zera os bytes `40..59`, preserva `0x4750` em `60..61` e envia a CAN normalmente. A Lambda grava `gps_fix: False` e **omite** os campos GPS (`latitude`, `longitude`, `altitude_m`, `velocidade_gps_kmh`, `satelites`, `gps_utc_epoch`, `gps_timestamp_iso`) para evitar plotagem em `(0, 0)` no mapa.

### 10.2 Fluxo FreeRTOS, UART e Cadência
- **`CAN_RX` (Core 1):** orientada por interrupção no MCP2515 (`GPIO 32`); remonta os 4 frames e sobrescreve `filaTelemetria` (`xQueueOverwrite` de `AmostraCAN`: `sequencia` + `32 B CAN`). Nunca acessa `SerialAT` nem o modem.
- **`MQTT_TX` (Core 0):** única dona da `SerialAT`. A cada `MQTT_PUBLISH_INTERVAL_MS` (`5000 ms`, configurável), consome a amostra CAN mais recente, chama `lerGPS(gps)`, monta os 62 bytes via `montaPacotePJv3()` e publica via `publicarMQTTBinario()`.
- **Taxa máxima útil do GNSS:** tanto o SIM7000G quanto o A7670E-FASE atualizam o GNSS interno a **1 Hz (`1000 ms`)**. O `A7670E-FASE` (LTE Cat-1) sustenta `1000 ms` com mais folga de rede do que o `SIM7000G` (Cat-M1/GSM).

### 10.3 Configuração AWS (Tópico Único → Lambda → DynamoDB)
- **Tópico MQTT único:** `<device_id>/telemetria` (ex.: `LilyGo-A7670E/telemetria`).
- **AWS IoT Policy:** liberar `iot:Publish` em `arn:aws:iot:<REGIAO>:<CONTA>:topic/<device_id>/telemetria` (ou `.../topic/${iot:Connection.Thing.ThingName}/telemetria`).
- **AWS IoT Rule (regra única para a Lambda):**
  ```sql
  SELECT encode(*, 'base64') AS data, timestamp() AS timestamp_ms, topic() AS topic
  FROM '+/telemetria'
  ```
- **DynamoDB (Single-Table):**
  - `pk`: `"{device_id}#TELEMETRIA#{YYYY-MM-DD}"`
  - `sk`: `"{timestamp_ms:013d}#{boot_id:08X}#{sequence:010d}"`
  - Metadados: `tipo = "TELEMETRIA"`, `protocolo = "PJv3"`, `timestamp_ms`, `timestamp_iso`, `boot_id`, `sequence`, `payload_hex` + todos os campos CAN + `gps_fix` (e demais campos GPS quando `gps_fix == True`).
  - **Dashboard (gráficos + mapa):** 1 única `Query` por `pk` traz todos os dados alinhados no mesmo registro; para o mapa, basta filtrar `item.gps_fix == true`.

### 10.4 Diferenças de Portabilidade do GNSS (`T-SIM7000G` ↔ `T-A7670E-FASE`)
A interface `DadosGPS` + `inicializarGPS()` + `lerGPS()` isola o hardware em `mqtt-config.cpp`, de modo que `protocolo-pj`, `tele-pato-firmware.ino` e `lambda_function.py` **não mudam** entre placas:

| Aspecto | T-SIM7000G (`SIM7000-PJ-V3`) | T-A7670E-FASE (`A7670E-PJ-V3`) |
| :--- | :--- | :--- |
| **Alimentação da antena GPS** | Ativar 3.3 V via `AT+CGPIO=0,48,1,1` antes do GNSS | `+CVAUXS: 1` já vem ativo por padrão; **não enviar** `AT+CGPIO=0,48,1,1` |
| **Driver `TinyGSM2`** | `TinyGsmClientSIM70xx.h` (`enableGPS()` / `getGPS()`) | `TinyGsmClientA7672x.h` (`enableGPS()` aguarda `+CGNSSPWR: READY!` ~7,3 s; `getGPS()` parseia `+CGNSSINFO`) |
| **Comandos AT GNSS** | `AT+CGNSPWR=1` e `AT+CGNSINF` | `AT+CGNSSPWR=1` e `AT+CGNSSINFO` |
| **Unidade de velocidade** | `km/h` direto no `+CGNSINF` | **Nós (`knots`)** no `+CGNSSINFO` — `lerGPS()` multiplica por `1.852f` |
| **Formato das coordenadas** | Graus decimais (`dd.dddddd`) com sinal | Suporta automaticamente `dd.dddddd` e `ddmm.mmmmmm` + indicador `N/S`/`E/W` e 3 ou 4 colunas de satélites |
