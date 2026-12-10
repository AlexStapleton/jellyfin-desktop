import json
from contextlib import redirect_stdout
from io import StringIO
from struct import unpack
from types import SimpleNamespace
import unittest
from unittest.mock import Mock, patch

from pychromecast.generated.cast_channel_pb2 import CastMessage
from pychromecast.socket_client import SocketClient, _dict_from_message_payload

import socket
import ssl

from probe import (NAMESPACE, RECEIVER_ORIGIN, ProbeError, Receiver, certificate_problem,
                   check_receiver_preflight, check_server_address, classify_address,
                   receiver_sessions, report_receiver_reach)


class ReceiverTest(unittest.TestCase):
    def setUp(self):
        self.receiver = Receiver("ABCDEF01")

    def test_serializes_one_json_object_on_the_receiver_channel(self):
        client = SocketClient(cast_type="cast", tries=1, timeout=5, retry_wait=1,
                              services=set(), zconf=None)
        self.addCleanup(client.selector.close)
        for sock in client.socketpair:
            self.addCleanup(sock.close)
        client.socket = Mock()
        client.connecting = False
        client.app_namespaces = [NAMESPACE]
        client.destination_id = "receiver-transport"
        client.receiver_controller.status = SimpleNamespace(app_id="ABCDEF01")
        client.register_handler(self.receiver)

        self.receiver.send_command({"serverAddress": "https://example.test/jellyfin"},
                                   "PlayNow", {"items": [{"Id": "item"}]})

        frame = client.socket.sendall.call_args.args[0]
        self.assertEqual(unpack(">I", frame[:4])[0], len(frame[4:]))
        message = CastMessage.FromString(frame[4:])
        self.assertEqual(message.namespace, NAMESPACE)
        self.assertEqual(message.destination_id, "receiver-transport")
        self.assertEqual(json.loads(message.payload_utf8), {
            "serverAddress": "https://example.test/jellyfin",
            "command": "PlayNow",
            "options": {"items": [{"Id": "item"}]},
        })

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


class PreflightTest(unittest.TestCase):
    def check(self, allowed_headers):
        from contextlib import nullcontext

        def open_request(request, *, timeout):
            self.assertEqual(request.get_method(), "OPTIONS")
            self.assertEqual(request.get_header("Origin"), RECEIVER_ORIGIN)
            self.assertIsNone(request.get_header("Authorization"))
            return nullcontext(SimpleNamespace(headers={
                "Access-Control-Allow-Origin": RECEIVER_ORIGIN,
                "Access-Control-Allow-Headers": allowed_headers,
                "Access-Control-Allow-Methods": "GET, POST",
            }))

        api = SimpleNamespace(url="https://example.test/jellyfin",
                              opener=SimpleNamespace(open=open_request))
        output = StringIO()
        with redirect_stdout(output):
            check_receiver_preflight(api, "item")
        return output.getvalue()

    def test_reports_receiver_origin_and_headers_allowed(self):
        self.assertEqual(self.check("Authorization, Content-Type").count(": allowed."), 2)

    def test_wildcard_does_not_allow_authorization(self):
        self.assertEqual(self.check("*").count("missing allowance for request headers."), 2)


class AddressTest(unittest.TestCase):
    def test_classifies_addresses_a_receiver_cannot_reach(self):
        self.assertEqual(classify_address("192.168.1.20")[0], "private")
        self.assertIsNone(classify_address("192.168.1.20")[1])
        self.assertEqual(classify_address("fd00::20")[0], "private")
        self.assertEqual(classify_address("100.101.102.103")[0], "cgnat")
        self.assertEqual(classify_address("127.0.0.1")[0], "loopback")
        self.assertEqual(classify_address("169.254.10.1")[0], "link-local")
        self.assertEqual(classify_address("fe80::1")[0], "link-local")
        self.assertEqual(classify_address("8.8.8.8")[0], "public")

    def check(self, url, addresses):
        def resolve(host, port, *, type):
            return [(socket.AF_INET, type, 0, "", (address, port)) for address in addresses]

        output = StringIO()
        with redirect_stdout(output):
            warnings = check_server_address(url, resolve=resolve)
        return warnings, output.getvalue()

    def test_lan_address_has_no_warning_and_is_never_printed(self):
        warnings, text = self.check("https://jellyfin.example.test/jf", ["192.168.1.20"])
        self.assertEqual(warnings, 0)
        self.assertNotIn("192.168.1.20", text)
        self.assertNotIn("jellyfin.example.test", text)

    def test_warns_for_vpn_and_mdns_names(self):
        warnings, text = self.check("http://media.local:8096", ["100.70.1.2"])
        self.assertEqual(warnings, 2)
        self.assertIn(".local", text)
        self.assertIn("Tailscale", text)
        self.assertIn("plain HTTP", text)

    def test_reports_unresolvable_host(self):
        def resolve(*args, **kwargs):
            raise socket.gaierror("no such host")

        output = StringIO()
        with redirect_stdout(output):
            self.assertEqual(check_server_address("https://missing.example.test", resolve=resolve), 1)
        self.assertIn("could not resolve", output.getvalue())


class CertificateTest(unittest.TestCase):
    def failing(self, error):
        class Raw:
            def __enter__(self):
                return self

            def __exit__(self, *args):
                return False

        def connect(address, timeout):
            return Raw()

        def wrap(context, raw, server_hostname):
            raise error

        with patch.object(ssl.SSLContext, "wrap_socket", wrap):
            return certificate_problem("https://jellyfin.example.test", connect=connect)

    def verification_error(self, message):
        error = ssl.SSLCertVerificationError(message)
        error.verify_message = message
        return error

    def test_plain_http_is_not_checked(self):
        self.assertIsNone(certificate_problem("http://192.168.1.20:8096", connect=None))

    def test_explains_private_and_incomplete_chains(self):
        self.assertIn("self-signed", self.failing(self.verification_error("self-signed certificate")))
        self.assertIn("private certificate authority",
                      self.failing(self.verification_error("self-signed certificate in certificate chain")))
        self.assertIn("intermediate certificate",
                      self.failing(self.verification_error("unable to get local issuer certificate")))
        self.assertIn("host name", self.failing(self.verification_error(
            "Hostname mismatch, certificate is not valid for 'jellyfin.example.test'.")))

    def test_reports_handshake_and_connection_failures(self):
        self.assertIn("handshake", self.failing(ssl.SSLError("bad record")))
        self.assertIn("could not open", self.failing(ConnectionRefusedError()))


class ReceiverReachTest(unittest.TestCase):
    PROBE = "probe-device"

    def sessions(self, *entries):
        api = SimpleNamespace(request=lambda route: list(entries))
        return receiver_sessions(api, self.PROBE)

    def report(self, before, after):
        output = StringIO()
        with redirect_stdout(output):
            result = report_receiver_reach(before, after)
        return result, output.getvalue()

    def test_ignores_the_probe_and_other_clients(self):
        found = self.sessions(
            {"Id": "a", "Client": "Jellyfin Cast Probe", "DeviceId": self.PROBE},
            {"Id": "b", "Client": "Jellyfin Web", "DeviceId": "browser"},
            {"Id": "c", "Client": "Chromecast", "DeviceId": "RGVuIFRW", "LastActivityDate": "t1"},
        )
        self.assertEqual(found, {"c": {"last": "t1", "playing": False}})

    def test_no_new_receiver_activity_means_the_server_was_unreached(self):
        stale = {"c": {"last": "t1", "playing": False}}
        self.assertEqual(self.report({}, {})[0], "unreached")
        self.assertEqual(self.report(stale, dict(stale))[0], "unreached")

    def test_new_receiver_activity_without_playback(self):
        result, text = self.report({"c": {"last": "t1", "playing": False}},
                                   {"c": {"last": "t2", "playing": False}})
        self.assertEqual(result, "reached")
        self.assertIn("server log", text)

    def test_server_reports_receiver_playing(self):
        self.assertEqual(self.report({}, {"c": {"last": "t2", "playing": True}})[0], "playing")
