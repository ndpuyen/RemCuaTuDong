"""Manual MQTT console for recording the real SV1 Wokwi/ESP32 firmware.

Run explicitly to start heartbeats. No movement/reset is sent automatically.
MQTT logs are observations; this tool does not simulate an ESP32 or record video.
"""
from pathlib import Path
import argparse
from datetime import datetime, timedelta, timezone
import json
import re
import sys
import threading
import time
import uuid

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / '.pio/recording-deps'))
VN = timezone(timedelta(hours=7))
PREFIX = 'remcuatudong/'


def decode_command(text):
    command = text.strip().upper()
    if command in {'OPEN', 'CLOSE'}:
        return PREFIX + 'command', command
    if command == 'RESET_JAM':
        return PREFIX + 'command/reset', command
    if re.fullmatch(r'SET:\d{1,3}', command) and int(command[4:]) <= 100:
        return PREFIX + 'command', 'SET:' + str(int(command[4:]))
    return None


def valid_state(state):
    return (isinstance(state, dict)
            and all(type(state.get(k)) is int and 0 <= state[k] <= 100 for k in ['position', 'target'])
            and all(type(state.get(k)) is bool for k in ['moving', 'jammed', 'awaiting_command', 'limit_open', 'limit_closed'])
            and state.get('status') in {'OPEN', 'CLOSED', 'PARTIAL', 'MOVING_OPEN', 'MOVING_CLOSE', 'STOPPED', 'JAMMED'}
            and state.get('fault') in {'NONE', 'ENDPOINT_TIMEOUT', 'LIMIT_CONFLICT', 'INTERRUPTED', 'STORAGE'})


class Recorder:
    def __init__(self, log_file, mqtt):
        self.mqtt = mqtt
        self.log = log_file
        self.log_lock = threading.Lock()
        self.connected = threading.Event()
        self.ready = threading.Event()
        self.stop = threading.Event()
        self.heartbeat = threading.Event()
        self.heartbeat.set()
        self.last_heartbeat = None
        self.state = None
        self.state_at = None
        self.visible = {}
        self.client = mqtt.Client(callback_api_version=mqtt.CallbackAPIVersion.VERSION2,
                                  client_id='sv1-record-' + uuid.uuid4().hex[:12],
                                  reconnect_on_failure=False)
        self.client.connect_timeout = 5
        self.client.on_connect = self.on_connect
        self.client.on_disconnect = self.on_disconnect
        self.client.on_message = self.on_message

    def record(self, kind, **fields):
        row = dict(timestamp=datetime.now(VN).isoformat(timespec='milliseconds'), kind=kind, **fields)
        with self.log_lock:
            self.log.write(json.dumps(row, ensure_ascii=False) + '\n')
            self.log.flush()

    def on_connect(self, client, userdata, flags, reason_code, properties):
        self.ready.clear()
        self.last_heartbeat = None
        if reason_code != 0:
            print('\nBROKER: ket noi bi tu choi:', reason_code, flush=True)
            return
        client.subscribe(PREFIX + '#', qos=0)
        self.connected.set()
        print('\nBROKER: connected. Doi STATE LIVE tu ESP32 sau heartbeat.', flush=True)

    def on_disconnect(self, client, userdata, flags, reason_code, properties):
        self.connected.clear()
        self.ready.clear()
        self.last_heartbeat = None
        print('\nBROKER: disconnected. Khoi dong lai console khi mang on dinh.', flush=True)

    def on_message(self, client, userdata, message):
        payload = message.payload.decode('utf-8', errors='replace')
        self.record('mqtt_rx', topic=message.topic, payload=payload, retained=bool(message.retain))
        name = message.topic.removeprefix(PREFIX)
        if name == 'availability' and payload != 'ONLINE':
            self.ready.clear()
        if name == 'state':
            try:
                state = json.loads(payload)
            except ValueError:
                return
            if not valid_state(state):
                return
            if not message.retain and self.last_heartbeat is not None:
                self.state, self.state_at = state, time.monotonic()
                if not self.ready.is_set():
                    print('\nSTATE LIVE: da nhan phan hoi moi. Co the gui lenh.', flush=True)
                self.ready.set()
        if name not in {'state', 'status', 'position', 'event/jam', 'event/fault', 'limit/open', 'limit/closed', 'availability'}:
            return
        signature = (payload, bool(message.retain))
        if self.visible.get(name) != signature:
            self.visible[name] = signature
            tag = 'RETAINED' if message.retain else 'LIVE'
            print(f'\n[{datetime.now(VN):%H:%M:%S}] [{tag}] {name}: {payload}', flush=True)

    def publish(self, topic, payload, heartbeat=False):
        if not self.connected.is_set():
            return False
        if heartbeat:
            self.last_heartbeat = time.monotonic()
        result = self.client.publish(topic, payload, qos=0, retain=False)
        if result.rc != self.mqtt.MQTT_ERR_SUCCESS:
            if heartbeat:
                self.last_heartbeat = None
            print('\nSEND FAILED:', result.rc, flush=True)
            return False
        self.record('mqtt_tx_requested', topic=topic, payload=payload, retained=False)
        return True

    def heartbeats(self):
        while not self.stop.is_set():
            if self.heartbeat.is_set():
                self.publish(PREFIX + 'controller/heartbeat', 'ALIVE', heartbeat=True)
            self.stop.wait(2)

    def input_command(self, text):
        command = text.strip().upper()
        if command == 'EXIT':
            return False
        if command == 'HB OFF':
            self.heartbeat.clear()
            print('HEARTBEAT OFF: sau >7 giay ESP32 co the vao fallback theo LDR.')
        elif command == 'HB ON':
            self.heartbeat.set()
            self.publish(PREFIX + 'controller/heartbeat', 'ALIVE', heartbeat=True)
            print('HEARTBEAT ON')
        elif command == 'STATUS':
            age = None if self.state_at is None else round(time.monotonic() - self.state_at, 1)
            print('STATE da nhan:', json.dumps(self.state, ensure_ascii=False), '| age_seconds:', age)
        elif command.startswith('NOTE '):
            self.record('operator_note', text=text.strip()[5:])
            print('NOTE:', text.strip()[5:])
        else:
            parsed = decode_command(text)
            if parsed is None:
                print('Lenh: CLOSE | SET:50 | OPEN | RESET_JAM | STATUS | HB OFF | HB ON | NOTE ... | EXIT')
            elif not self.heartbeat.is_set() or not self.ready.is_set() or self.state_at is None or time.monotonic() - self.state_at > 5:
                print('CHUA GUI: can HB ON va STATE LIVE moi trong 5 giay. Kiem tra Wokwi/Wi-Fi/MQTT.')
            elif self.publish(*parsed):
                print('SEND:', parsed[0], parsed[1], '| xem STATE/UART de xac nhan ESP32 xu ly.')
        return True


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--clip', default='SV1', help='Ten clip dung trong ten log')
    args = parser.parse_args()
    try:
        import paho.mqtt.client as mqtt
    except ImportError:
        raise SystemExit('Thieu thu vien. Chay: python -m pip install --target .pio/recording-deps paho-mqtt==2.1.0')
    sys.stdout.reconfigure(encoding='utf-8')
    folder = ROOT / 'evidence'
    folder.mkdir(exist_ok=True)
    label = re.sub(r'[^a-zA-Z0-9_-]', '_', args.clip)
    output = folder / (label + '_' + datetime.now(VN).strftime('%Y%m%d_%H%M%S_%f') + '_mqtt.jsonl')
    with output.open('x', encoding='utf-8') as log:
        recorder = Recorder(log, mqtt)
        print('Log MQTT:', output)
        print('Tat cac flow/controller rem khac truoc khi tiep tuc.')
        print('Console se gui ALIVE moi 2 giay; chi gui chuyen dong/reset khi ban nhap lenh.')
        print('CLOSE | SET:50 | OPEN | RESET_JAM | STATUS | HB OFF | HB ON | NOTE ... | EXIT')
        print('Ket thuc: dung Wokwi truoc, roi nhap EXIT.')
        try:
            recorder.client.connect('broker.hivemq.com', 1883, keepalive=20)
            recorder.client.loop_start()
            worker = threading.Thread(target=recorder.heartbeats, daemon=True)
            worker.start()
            while recorder.input_command(input('\nLENH> ')):
                pass
        except (KeyboardInterrupt, EOFError):
            print('\nDung console.')
        except OSError as error:
            print('Khong ket noi duoc broker:', error)
        finally:
            recorder.stop.set()
            if 'worker' in locals():
                worker.join(timeout=3)
            recorder.client.disconnect()
            recorder.client.loop_stop()
    print('Da luu log:', output)


if __name__ == '__main__':
    main()
