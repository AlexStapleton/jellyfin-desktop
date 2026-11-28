import json
import unittest
from unittest.mock import patch

from pychromecast.generated.cast_channel_pb2 import CastMessage
from pychromecast.socket_client import _dict_from_message_payload

from probe import NAMESPACE, ProbeError, Receiver


class ReceiverTest(unittest.TestCase):
    def setUp(self):
        self.receiver = Receiver("ABCDEF01")

    def test_sends_jellyfin_web_string_payload(self):
        def send(payload, *, callback_function, no_add_request_id):
            self.assertTrue(no_add_request_id)
            self.assertIsInstance(payload, str)
            self.assertEqual(json.loads(payload), {
                "serverAddress": "https://example.test/jellyfin",
                "command": "PlayNow",
                "options": {"items": [{"Id": "item"}]},
            })
            callback_function(True, None)

        with patch.object(self.receiver, "send_message", side_effect=send):
            self.receiver.send_command(
                {"serverAddress": "https://example.test/jellyfin"},
                "PlayNow",
                {"items": [{"Id": "item"}]},
            )

    def test_reports_failed_socket_write(self):
        def send(payload, *, callback_function, no_add_request_id):
            callback_function(False, None)

        with patch.object(self.receiver, "send_message", side_effect=send):
            with self.assertRaisesRegex(ProbeError, "Could not write PlayNow"):
                self.receiver.send_command({}, "PlayNow", {})

    def test_accepts_object_and_string_events_from_cast_transport(self):
        event = json.dumps({"type": "playbackstart"})
        for payload in (event, json.dumps(event)):
            with self.subTest(payload=payload):
                message = CastMessage(namespace=NAMESPACE, payload_utf8=payload)
                self.assertTrue(self.receiver.receive_message(message, _dict_from_message_payload(message)))
                self.receiver.wait_for("playbackstart", timeout=0.1)

    def test_reports_receiver_connection_error(self):
        payload = json.dumps({"type": "connectionerror", "message": "redacted"})
        message = CastMessage(namespace=NAMESPACE, payload_utf8=payload)
        self.receiver.receive_message(message, _dict_from_message_payload(message))
        with self.assertRaisesRegex(ProbeError, "reported connectionerror"):
            self.receiver.wait_for("playbackstart", timeout=0.1)

    def test_times_out_without_receiver_response(self):
        with self.assertRaisesRegex(ProbeError, "did not report playbackstart"):
            self.receiver.wait_for("playbackstart", timeout=0)
