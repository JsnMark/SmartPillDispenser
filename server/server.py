import hashlib
import json
import logging
import os
import struct
import threading
import time
from collections import OrderedDict, deque
from logging.handlers import RotatingFileHandler

import paho.mqtt.client as mqtt
from cryptography.exceptions import InvalidSignature
from cryptography.hazmat.primitives import hashes
from cryptography.hazmat.primitives.asymmetric import ec
from cryptography.hazmat.primitives.asymmetric.utils import encode_dss_signature
from flask import Flask, jsonify, request

# ---------- Logging: terminal + file ----------
# logs/ next to server.py, wherever the server is started from
LOG_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "logs")
LOG_FILE = os.path.join(LOG_DIR, "server.log")
LOG_MAX_BYTES = 5 * 1024 * 1024  # ~1 day of readings at one batch every 4s
LOG_BACKUPS = 3                  # keeps server.log.1 .. server.log.3, oldest deleted


def setup_logging():
    # our own logger rather than the root one, so Flask's per-request lines (2 per second from the
    # Qt app's polling) stay in the terminal and don't flood the file
    logger = logging.getLogger("server")
    logger.setLevel(logging.INFO)
    logger.propagate = False

    console = logging.StreamHandler()
    console.setFormatter(logging.Formatter("%(message)s"))  # terminal looks like the old prints
    logger.addHandler(console)

    os.makedirs(LOG_DIR, exist_ok=True)
    # mode "a": append to an existing log across restarts (this is also the default)
    file = RotatingFileHandler(LOG_FILE, mode="a", maxBytes=LOG_MAX_BYTES, backupCount=LOG_BACKUPS, encoding="utf-8")
    file.setFormatter(logging.Formatter("%(asctime)s %(levelname)-7s %(message)s"))
    logger.addHandler(file)
    return logger


log = setup_logging()

# ---------- MQTT broker (same one the ESP32 publishes to) ----------
MQTT_HOST = os.environ.get("MQTT_HOST", "")
MQTT_PORT = int(os.environ.get("MQTT_PORT", "8883"))  # MQTT over TLS
MQTT_USERNAME = os.environ.get("MQTT_USERNAME", "")
MQTT_PASSWORD = os.environ.get("MQTT_PASSWORD", "")
MQTT_CA_FILE = os.environ.get("MQTT_CA_FILE") or None  # the CA .crt from the EMQX console; None = system CAs
MQTT_TOPIC_BASE = os.environ.get("MQTT_TOPIC_BASE", "pilldispenser/dispenser-1")  # must match firmware config.h
TOPIC_ULTRASONIC = MQTT_TOPIC_BASE + "/ultrasonic"
TOPIC_STATUS = MQTT_TOPIC_BASE + "/status"
TOPIC_SIG = MQTT_TOPIC_BASE + "/ultrasonic/sig"  # {"alg":"ES256","sha256":"<hex>","sig":"<128 hex r||s>"}
TOPIC_PUBKEY = MQTT_TOPIC_BASE + "/pubkey"       # retained, 128 hex chars X||Y of the ATECC608A slot 0 key

# Optional: the device's public key (128 hex chars, from the firmware's PUBKEY command).
# When set, only this key is trusted and a different key on TOPIC_PUBKEY is rejected.
# When empty, the key published on TOPIC_PUBKEY is trusted as-is (anyone who can publish to the broker could replace it).
DEVICE_PUBKEY = os.environ.get("DEVICE_PUBKEY", "").strip().lower()

ULTRASONIC_ID = 1
ULTRASONIC_READINGS = 20
# must match UltrasonicPayload in firmware/include/ultrasonic.h:
# uint8 id, uint8 count, uint16 reserved, then 20 x (uint32 t_ms, float distance_cm)
ULTRASONIC_FMT = "<BBH" + "If" * ULTRASONIC_READINGS
ULTRASONIC_SIZE = struct.calcsize(ULTRASONIC_FMT)  # 164

# ---------- HTTP API for the Qt app ----------
HTTP_HOST = "0.0.0.0"
HTTP_PORT = 8000  # not 5000: macOS AirPlay Receiver uses it

HISTORY_LENGTH = 100  # number of payloads kept in memory

# Shared state, written by ESP32 threads and read by Flask threads
lock = threading.Lock()
history = deque(maxlen=HISTORY_LENGTH)
next_seq = 1
esp32_online = False  # from the ESP32's retained status message ("online", or "offline" via its last will)
broker_connected = False
device_key = None          # ec.EllipticCurvePublicKey used to verify signatures
device_key_hex = None
# sha256 hex of a payload's raw bytes -> (history entry, raw bytes), waiting for the signature that follows it
awaiting_sig = OrderedDict()
sig_ok = 0
sig_bad = 0


def load_pubkey(hex_str):
    """128 hex chars X||Y -> P-256 public key. Raises ValueError if it isn't a valid point."""
    raw = bytes.fromhex(hex_str)
    if len(raw) != 64:
        raise ValueError(f"public key is {len(raw)} bytes, expected 64")
    return ec.EllipticCurvePublicKey.from_encoded_point(ec.SECP256R1(), b"\x04" + raw)  # 04 = uncompressed point


def store_payload(timestamps, distances, raw):
    global next_seq
    with lock:
        entry = {
            "seq": next_seq,               # increases by 1 per payload; lets clients skip duplicates
            "millis": timestamps[0],       # ESP32 uptime when the first sample was taken
            "received_at": time.time(),    # server unix time when the payload arrived
            "timestamps": timestamps,      # ESP32 uptime (ms) of each reading, same order as distances
            "distances": distances,
            "verified": None,              # None = no signature (yet), True/False = ATECC608A signature checked
        }
        history.append(entry)
        next_seq += 1
        awaiting_sig[hashlib.sha256(raw).hexdigest()] = (entry, raw)
        while len(awaiting_sig) > HISTORY_LENGTH:
            awaiting_sig.popitem(last=False)


def handle_ultrasonic(data):
    if len(data) != ULTRASONIC_SIZE:
        log.warning("Ignoring %d-byte ultrasonic message, expected %d", len(data), ULTRASONIC_SIZE)
        return
    pid, count, _reserved, *fields = struct.unpack(ULTRASONIC_FMT, data)
    if pid != ULTRASONIC_ID:
        log.warning("Unknown payload id %s", pid)
        return
    if not 0 < count <= ULTRASONIC_READINGS:
        log.warning("Bad reading count %s", count)
        return
    timestamps = fields[0:2 * count:2]
    distances = [round(d, 1) for d in fields[1:2 * count:2]]
    log.info("t=%s..%sms  distances=%s", timestamps[0], timestamps[-1], distances)
    store_payload(timestamps, distances, bytes(data))


def handle_pubkey(data):
    global device_key, device_key_hex
    hex_str = data.decode("ascii", "replace").strip().lower()
    if not hex_str:
        return  # retained message cleared
    if DEVICE_PUBKEY and hex_str != DEVICE_PUBKEY:
        log.error("Device published public key %s..., which is NOT the pinned DEVICE_PUBKEY: ignoring it", hex_str[:16])
        return
    try:
        key = load_pubkey(hex_str)
    except ValueError as e:
        log.warning("Ignoring invalid public key on %s: %s", TOPIC_PUBKEY, e)
        return
    with lock:
        device_key, device_key_hex = key, hex_str
    log.info("Device public key %s...%s", hex_str[:16], hex_str[-16:])


def handle_signature(data):
    global sig_ok, sig_bad
    msg = json.loads(data)
    if msg.get("alg") != "ES256":
        log.warning("Unsupported signature algorithm %r", msg.get("alg"))
        return
    digest_hex = str(msg.get("sha256", "")).lower()
    sig = bytes.fromhex(msg["sig"])
    if len(sig) != 64:
        log.warning("Signature is %d bytes, expected 64 (r||s)", len(sig))
        return
    with lock:
        key = device_key
        entry, raw = awaiting_sig.pop(digest_hex, (None, None))
    if entry is None:
        log.warning("Signature for unknown payload sha256=%s...", digest_hex[:16])
        return
    if key is None:
        log.warning("Signature for payload #%s but no device public key yet, can't verify", entry["seq"])
        return
    # the device sends r||s; cryptography wants DER. Verify against the bytes WE received, not the sent hash.
    der = encode_dss_signature(int.from_bytes(sig[:32], "big"), int.from_bytes(sig[32:], "big"))
    try:
        key.verify(der, raw, ec.ECDSA(hashes.SHA256()))
        ok = True
    except InvalidSignature:
        ok = False
    with lock:
        entry["verified"] = ok
        if ok:
            sig_ok += 1
        else:
            sig_bad += 1
    if ok:
        log.info("Payload #%s signature OK", entry["seq"])
    else:
        log.error("Payload #%s signature INVALID", entry["seq"])


def on_connect(client, userdata, flags, reason_code, properties):
    global broker_connected
    if reason_code.is_failure:
        log.error("MQTT connect failed: %s", reason_code)
        return
    log.info("Connected to MQTT broker %s:%s, subscribing to %s/#", MQTT_HOST, MQTT_PORT, MQTT_TOPIC_BASE)
    with lock:
        broker_connected = True
    # subscribe here (not once at startup) so subscriptions come back after a reconnect
    client.subscribe([(TOPIC_ULTRASONIC, 0), (TOPIC_STATUS, 1), (TOPIC_SIG, 0), (TOPIC_PUBKEY, 1)])


def on_disconnect(client, userdata, flags, reason_code, properties):
    global broker_connected
    log.warning("Disconnected from MQTT broker: %s (will reconnect)", reason_code)
    with lock:
        broker_connected = False


def on_message(client, userdata, msg):
    global esp32_online
    try:
        if msg.topic == TOPIC_ULTRASONIC:
            handle_ultrasonic(msg.payload)
        elif msg.topic == TOPIC_STATUS:
            online = msg.payload == b"online"
            log.info("ESP32 is %s", "online" if online else "offline")
            with lock:
                esp32_online = online
        elif msg.topic == TOPIC_SIG:
            handle_signature(msg.payload)
        elif msg.topic == TOPIC_PUBKEY:
            handle_pubkey(msg.payload)
    except Exception:  # an exception here would otherwise kill the MQTT thread
        log.exception("Error handling message on %s", msg.topic)  # includes the traceback


def start_mqtt():
    if not MQTT_HOST:
        log.error("Set MQTT_HOST (and MQTT_USERNAME / MQTT_PASSWORD) to your EMQX deployment first")
        raise SystemExit(1)
    client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id=f"pilldispenser-server-{os.getpid()}")
    client.username_pw_set(MQTT_USERNAME, MQTT_PASSWORD)
    client.tls_set(ca_certs=MQTT_CA_FILE)
    client.on_connect = on_connect
    client.on_disconnect = on_disconnect
    client.on_message = on_message
    client.reconnect_delay_set(min_delay=1, max_delay=30)
    client.connect_async(MQTT_HOST, MQTT_PORT, keepalive=30)
    client.loop_start()  # background thread: handles network I/O and reconnects
    return client


app = Flask(__name__)


@app.get("/status")
def status():
    with lock:
        return jsonify({
            "esp32_connected": esp32_online,
            "broker_connected": broker_connected,
            "payload_count": len(history),
            "latest_seq": history[-1]["seq"] if history else None,
            "device_pubkey": device_key_hex,
            "pubkey_pinned": bool(DEVICE_PUBKEY),
            "signatures_ok": sig_ok,
            "signatures_bad": sig_bad,
        })


@app.get("/ultrasonic/latest")
def ultrasonic_latest():
    with lock:
        if not history:
            return jsonify({"error": "no data yet"}), 404
        return jsonify(history[-1])


@app.get("/ultrasonic")
def ultrasonic_history():
    # optional ?since=<seq> returns only payloads newer than that seq
    since = request.args.get("since", default=0, type=int)
    with lock:
        return jsonify([p for p in history if p["seq"] > since])


if __name__ == "__main__":
    if DEVICE_PUBKEY:
        try:
            device_key, device_key_hex = load_pubkey(DEVICE_PUBKEY), DEVICE_PUBKEY
        except ValueError as e:
            log.error("DEVICE_PUBKEY is not a valid P-256 public key: %s", e)
            raise SystemExit(1)
        log.info("Trusting only the pinned device public key %s...", DEVICE_PUBKEY[:16])
    else:
        log.warning("DEVICE_PUBKEY not set: trusting whatever key the device publishes on %s", TOPIC_PUBKEY)
    start_mqtt()
    log.info("HTTP API on %s, logging to %s", HTTP_PORT, LOG_FILE)
    # threaded=True so slow clients don't block each other. no reloader (it would start the listener twice)
    app.run(host=HTTP_HOST, port=HTTP_PORT, threaded=True, use_reloader=False)
