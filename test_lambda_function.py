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


class TestLambdaFunction(unittest.TestCase):
    def setUp(self):
        self.mod, self.table = load_lambda()

    def test_gps_valid_packet(self):
        payload = struct.pack(
            ">IIiiiHIBBH",
            0x1234ABCD,      # boot_id
            7,               # sequence
            -261967123,      # -26.1967123 deg
            -526897456,      # -52.6897456 deg
            7603,            # 760.3 m
            542,             # 54.2 km/h
            1796492655,      # 2026-12-05T17:44:15+00:00
            9,               # satelites
            1,               # fix
            0x4750,          # marcador "GP"
        )
        event = {
            "topic": "LilyGo-A7670E/telemetria/gps",
            "timestamp_ms": 1796492656123,
            "data": base64.b64encode(payload).decode(),
        }

        res = self.mod.lambda_handler(event, None)
        self.assertTrue(res["ok"])
        self.assertEqual(res["tipo"], "GPS")
        self.assertEqual(len(self.table.items), 1)

        item = self.table.items[0]
        self.assertEqual(item["pk"], "LilyGo-A7670E#GPS#2026-12-05")
        self.assertEqual(item["sk"], "1796492656123#1234ABCD#0000000007")
        self.assertEqual(item["latitude"], Decimal("-26.1967123"))
        self.assertEqual(item["longitude"], Decimal("-52.6897456"))
        self.assertEqual(item["altitude_m"], Decimal("760.3"))
        self.assertEqual(item["velocidade_gps_kmh"], Decimal("54.2"))
        self.assertEqual(item["satelites"], 9)
        self.assertIs(item["fix"], True)
        self.assertEqual(item["gps_utc_epoch"], 1796492655)
        self.assertEqual(item["gps_timestamp_iso"], "2026-12-05T17:44:15+00:00")

        # Duplicata idempotente
        dup = self.mod.lambda_handler(event, None)
        self.assertTrue(dup["duplicado"])
        self.assertEqual(len(self.table.items), 1)

    def test_gps_rejects_invalid_packets(self):
        base_args = [0x1, 1, -261967000, -526897000, 7600, 100, 1796492655, 8, 1, 0x4750]

        cases = [
            ("tamanho errado", b"\x00" * 29),
            ("marcador invalido", struct.pack(">IIiiiHIBBH", *base_args[:-1], 0x1EFC)),
            ("sem fix", struct.pack(">IIiiiHIBBH", *base_args[:8], 0, 0x4750)),
            ("lat fora da faixa", struct.pack(">IIiiiHIBBH", 1, 1, 900_000_001, 0, 0, 0, 0, 8, 1, 0x4750)),
            ("coordenadas zeradas", struct.pack(">IIiiiHIBBH", 1, 1, 0, 0, 0, 0, 0, 8, 1, 0x4750)),
        ]
        for nome, payload in cases:
            with self.subTest(nome):
                res = self.mod.lambda_handler({
                    "topic": "LilyGo-A7670E/telemetria/gps",
                    "timestamp_ms": 1796492656123,
                    "data": base64.b64encode(payload).decode(),
                }, None)
                self.assertFalse(res["ok"])
        self.assertEqual(len(self.table.items), 0)

    def test_can_still_works(self):
        can_body = struct.pack(
            ">HHhhhhHHhhHhHHHH",
            3000, 450, 35, 850, 820, 30, 0x1B00, 500,
            95, 310, 420, 98, 340, 3, 0, 0x1EFC,
        )
        payload = struct.pack(">II", 0xABCD0001, 42) + can_body
        res = self.mod.lambda_handler({
            "topic": "LilyGo-A7670E/telemetria/can",
            "timestamp_ms": 1796492656000,
            "data": base64.b64encode(payload).decode(),
        }, None)
        self.assertTrue(res["ok"])
        self.assertEqual(res["tipo"], "CAN")
        self.assertEqual(self.table.items[0]["pk"], "LilyGo-A7670E#CAN#2026-12-05")
        self.assertEqual(self.table.items[0]["rpm"], 3000)


if __name__ == "__main__":
    unittest.main()
