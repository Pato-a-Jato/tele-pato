
import os
import base64
import struct
import logging
import binascii

from decimal import Decimal
from datetime import datetime, timezone

import boto3
from botocore.exceptions import ClientError


# ==========================================================
# CONFIGURACAO
# ==========================================================

TABLE_NAME = os.environ["TABLE_NAME"]

dynamodb = boto3.resource("dynamodb")
table = dynamodb.Table(TABLE_NAME)

logger = logging.getLogger()
logger.setLevel(logging.INFO)


# ==========================================================
# PROTOCOLO PJ V2
# ==========================================================

PJ_HEADER_SIZE = 8
PJ_CAN_SIZE = 32
PJ_PACKET_SIZE = PJ_HEADER_SIZE + PJ_CAN_SIZE

PJ_SYNC_MARKER = 0x1B00
PJ_FINAL_MARKER = 0x1EFC


# ==========================================================
# LEITURA DOS CAMPOS CAN
# ==========================================================

def read_u16_be(data, offset):

    return int.from_bytes(
        data[offset:offset + 2],
        byteorder="big",
        signed=False
    )


def read_i16_be(data, offset):

    return int.from_bytes(
        data[offset:offset + 2],
        byteorder="big",
        signed=True
    )


# ==========================================================
# DECODIFICACAO DOS 32 BYTES CAN
# ==========================================================

def decode_can_data(can_data):

    if len(can_data) != PJ_CAN_SIZE:
        raise ValueError("Tamanho CAN invalido")

    # Validacao dos marcadores

    if read_u16_be(can_data, 12) != PJ_SYNC_MARKER:
        raise ValueError("Marcador de sincronismo invalido")

    if read_u16_be(can_data, 30) != PJ_FINAL_MARKER:
        raise ValueError("Marcador final invalido")

    return {

        # FRAME 1

        "rpm": read_u16_be(can_data, 0),

        "velocidade_kmh":
            Decimal(read_u16_be(can_data, 2)) / 10,

        "pressao_oleo_bar":
            Decimal(read_i16_be(can_data, 4)) / 10,

        "temperatura_oleo_c":
            Decimal(read_i16_be(can_data, 6)) / 10,

        # FRAME 2

        "temperatura_motor_c":
            Decimal(read_i16_be(can_data, 8)) / 10,

        "pressao_combustivel_bar":
            Decimal(read_i16_be(can_data, 10)) / 10,

        "tps_percent":
            Decimal(read_u16_be(can_data, 14)) / 10,

        # FRAME 3

        "map_bar":
            Decimal(read_i16_be(can_data, 16)) / 100,

        "temperatura_ar_c":
            Decimal(read_i16_be(can_data, 18)) / 10,

        "temperatura_exaustao_c":
            read_i16_be(can_data, 20),

        "lambda_raw":
            read_u16_be(can_data, 22),

        # FRAME 4

        "temperatura_combustivel_c":
            Decimal(read_i16_be(can_data, 24)) / 10,

        "marcha_raw":
            read_u16_be(can_data, 26),

        "erro_ecu_raw":
            read_u16_be(can_data, 28)
    }


# ==========================================================
# DECODIFICACAO DO PACOTE PJ V2 COMPLETO
# ==========================================================

def decode_packet(payload):

    if len(payload) != PJ_PACKET_SIZE:

        raise ValueError(
            f"Pacote invalido: {len(payload)} bytes. "
            f"Esperado: {PJ_PACKET_SIZE}"
        )

    boot_id, sequence = struct.unpack_from(
        ">II", payload, 0
    )

    can_data = payload[PJ_HEADER_SIZE:]

    return {
        "boot_id": boot_id,
        "sequence": sequence,
        "can": decode_can_data(can_data)
    }


# ==========================================================
# HANDLER LAMBDA
# ==========================================================

def lambda_handler(event, context):

    try:

        topic = event["topic"]

        timestamp_ms = int(event["timestamp_ms"])

        # Identifica o dispositivo pelo topico MQTT.

        partes = topic.split("/")

        if (
            len(partes) != 3
            or not partes[0]
            or partes[1] != "telemetria"
            or partes[2] != "can"
        ):
            raise ValueError("Topico invalido")

        device_id = partes[0]

        # Decodifica o Base64 enviado pela regra IoT.

        payload = base64.b64decode(
            event["data"],
            validate=True
        )

        # Decodifica o protocolo PJ v2.

        packet = decode_packet(payload)

        boot_id = packet["boot_id"]
        sequence = packet["sequence"]

        # Timestamp gerado pelo AWS IoT Core.

        dt = datetime.fromtimestamp(
            timestamp_ms / 1000,
            tz=timezone.utc
        )

        date = dt.strftime("%Y-%m-%d")

        timestamp_iso = dt.isoformat(
            timespec="milliseconds"
        )

        # Monta as chaves do DynamoDB.

        pk = f"{device_id}#CAN#{date}"

        sk = (
            f"{timestamp_ms:013d}"
            f"#{boot_id:08X}"
            f"#{sequence:010d}"
        )

        # Monta o registro de telemetria.

        item = {

            "pk": pk,
            "sk": sk,

            "device_id": device_id,
            "tipo": "CAN",
            "protocolo": "PJv2",

            "timestamp_ms": timestamp_ms,
            "timestamp_iso": timestamp_iso,

            "boot_id": boot_id,
            "sequence": sequence,

            "payload_hex": payload.hex().upper(),

            **packet["can"]
        }

    except (
        ValueError,
        KeyError,
        TypeError,
        OverflowError,
        binascii.Error
    ) as error:

        logger.warning(
            "Pacote descartado: %s", error
        )

        return {
            "ok": False,
            "erro": str(error)
        }

    # ======================================================
    # ARMAZENAMENTO NO DYNAMODB
    # ======================================================

    try:

        table.put_item(
            Item=item,
            ConditionExpression="attribute_not_exists(pk)"
        )

    except ClientError as error:

        if (
            error.response["Error"]["Code"]
            == "ConditionalCheckFailedException"
        ):

            return {
                "ok": True,
                "duplicado": True
            }

        # Permite que a Lambda realize novas tentativas
        # em caso de falhas de infraestrutura.

        raise

    return {
        "ok": True,
        "device_id": device_id,
        "boot_id": boot_id,
        "sequence": sequence
    }

