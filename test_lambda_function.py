import base64
import os
import struct
import sys
import types
import unittest
from decimal import Decimal


class FakeClientError(Exception):
    def __init__(self, code):
        self.response = {"Error": {"Code": code}}


class FakeTable:
    def __init__(self):
        self.items = []

    def put_item(self, Item, ConditionExpression=None):
        if ConditionExpression == "attribute_not_exists(pk)":
            if any(i["pk"] == Item["pk"] and i["sk"] == Item["sk"] for i in self.items):
                raise FakeClientError("ConditionalCheckFailedException")
        self.items.append(Item)


def load_lambda():
    os.environ["TABLE_NAME"] = "telemetria-test"
    fake_table = FakeTable()

    fake_boto3 = types.ModuleType("boto3")
    fake_boto3.resource = lambda _: types.SimpleNamespace(Table=lambda _: fake_table)
    fake_botocore = types.ModuleType("botocore")
    fake_exceptions = types.ModuleType("botocore.exceptions")
    fake_exceptions.ClientError = FakeClientError

    sys.modules["boto3"] = fake_boto3
    sys.modules["botocore"] = fake_botocore
    sys.modules["botocore.exceptions"] = fake_exceptions
    sys.modules.pop("lambda_function", None)

    import lambda_function
    return lambda_function, fake_table


def build_can_bytes():
    return struct.pack(
        ">HHhhhhHHhhHhHHHH",
        3000, 450, 35, 850, 820, 30, 0x1B00, 500,
        95, 310, 420, 98, 340, 3, 0, 0x1EFC,
    )


def build_pjv3(boot_id=0x1234ABCD, seq=7, gps_tuple=None):
    if gps_tuple is None:
        gps_tuple = (-261967123, -526897456, 7603, 542, 1796492655, 9, 1, 0x4750)
    return (
        struct.pack(">II", boot_id, seq)
        + build_can_bytes()
        + struct.pack(">iiiHIBBH", *gps_tuple)
    )


class TestLambdaFunctionPJv3(unittest.TestCase):
    def setUp(self):
        self.mod, self.table = load_lambda()

    def test_unified_packet_with_gps_fix(self):
        payload = build_pjv3()
        self.assertEqual(len(payload), 62)

        event = {
            "topic": "LilyGo-A7670E/telemetria",
            "timestamp_ms": 1796492656123,
            "data": base64.b64encode(payload).decode(),
        }

        res = self.mod.lambda_handler(event, None)
        self.assertTrue(res["ok"])
        self.assertIs(res["gps_fix"], True)
        self.assertEqual(len(self.table.items), 1)

        item = self.table.items[0]
        self.assertEqual(item["pk"], "LilyGo-A7670E#TELEMETRIA#2026-12-05")
        self.assertEqual(item["sk"], "1796492656123#1234ABCD#0000000007")
        self.assertEqual(item["tipo"], "TELEMETRIA")
        self.assertEqual(item["protocolo"], "PJv3")
        # CAN
        self.assertEqual(item["rpm"], 3000)
        self.assertEqual(item["velocidade_kmh"], Decimal("45.0"))
        # GPS
        self.assertIs(item["gps_fix"], True)
        self.assertEqual(item["latitude"], Decimal("-26.1967123"))
        self.assertEqual(item["longitude"], Decimal("-52.6897456"))
        self.assertEqual(item["altitude_m"], Decimal("760.3"))
        self.assertEqual(item["velocidade_gps_kmh"], Decimal("54.2"))
        self.assertEqual(item["satelites"], 9)
        self.assertEqual(item["gps_utc_epoch"], 1796492655)
        self.assertEqual(item["gps_timestamp_iso"], "2026-12-05T17:44:15+00:00")

        # Duplicata idempotente
        dup = self.mod.lambda_handler(event, None)
        self.assertTrue(dup["duplicado"])
        self.assertEqual(len(self.table.items), 1)

    def test_unified_packet_without_gps_fix_omits_gps_fields(self):
        payload = build_pjv3(seq=8, gps_tuple=(0, 0, 0, 0, 0, 0, 0, 0x4750))
        res = self.mod.lambda_handler({
            "topic": "LilyGo-A7670E/telemetria",
            "timestamp_ms": 1796492661000,
            "data": base64.b64encode(payload).decode(),
        }, None)

        self.assertTrue(res["ok"])
        self.assertIs(res["gps_fix"], False)
        item = self.table.items[0]
        self.assertEqual(item["rpm"], 3000)
        self.assertIs(item["gps_fix"], False)
        for campo in ("latitude", "longitude", "altitude_m", "velocidade_gps_kmh", "satelites", "gps_utc_epoch", "gps_timestamp_iso"):
            self.assertNotIn(campo, item)

    def test_rejects_invalid_topics_and_packets(self):
        cases = [
            ("topico antigo /can", "LilyGo-A7670E/telemetria/can", build_pjv3()),
            ("tamanho 40 bytes legado", "LilyGo-A7670E/telemetria", build_pjv3()[:40]),
            ("marcador GPS errado", "LilyGo-A7670E/telemetria", build_pjv3(gps_tuple=(0, 0, 0, 0, 0, 0, 0, 0x1EFC))),
            ("fix invalido", "LilyGo-A7670E/telemetria", build_pjv3(gps_tuple=(0, 0, 0, 0, 0, 0, 2, 0x4750))),
            ("lat fora da faixa", "LilyGo-A7670E/telemetria", build_pjv3(gps_tuple=(900_000_001, 0, 0, 0, 0, 8, 1, 0x4750))),
            ("coords zeradas com fix=1", "LilyGo-A7670E/telemetria", build_pjv3(gps_tuple=(0, 0, 0, 0, 0, 8, 1, 0x4750))),
        ]
        for nome, topic, payload in cases:
            with self.subTest(nome):
                res = self.mod.lambda_handler({
                    "topic": topic,
                    "timestamp_ms": 1796492656123,
                    "data": base64.b64encode(payload).decode(),
                }, None)
                self.assertFalse(res["ok"])
        self.assertEqual(len(self.table.items), 0)


if __name__ == "__main__":
    unittest.main()
