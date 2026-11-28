import logging
import os
import struct
import threading
import time
from collections import deque
from logging.handlers import RotatingFileHandler

import paho.mqtt.client as mqtt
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


def store_payload(timestamps, distances):
    global next_seq
    with lock:
        history.append({
            "seq": next_seq,               # increases by 1 per payload; lets clients skip duplicates
            "millis": timestamps[0],       # ESP32 uptime when the first sample was taken
            "received_at": time.time(),    # server unix time when the payload arrived
            "timestamps": timestamps,      # ESP32 uptime (ms) of each reading, same order as distances
            "distances": distances,
        })
        next_seq += 1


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
    store_payload(timestamps, distances)


def on_connect(client, userdata, flags, reason_code, properties):
    global broker_connected
    if reason_code.is_failure:
        log.error("MQTT connect failed: %s", reason_code)
        return
    log.info("Connected to MQTT broker %s:%s, subscribing to %s/#", MQTT_HOST, MQTT_PORT, MQTT_TOPIC_BASE)
    with lock:
        broker_connected = True
    # subscribe here (not once at startup) so subscriptions come back after a reconnect
    client.subscribe([(TOPIC_ULTRASONIC, 0), (TOPIC_STATUS, 1)])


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
    start_mqtt()
    log.info("HTTP API on %s, logging to %s", HTTP_PORT, LOG_FILE)
    # threaded=True so slow clients don't block each other. no reloader (it would start the listener twice)
    app.run(host=HTTP_HOST, port=HTTP_PORT, threaded=True, use_reloader=False)
