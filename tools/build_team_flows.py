"""Rebuild three tab exports and one combined import. Does not deploy or connect."""
import copy
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "nodered"
TAB = "549db2216fda82ca"
CTRL = "d1895798adb5f32b"
OLD = "2920a4d8c148dbaf"
BROKER = "15f10a0000000002"
MAIN = "MainFlow_SmartCurtain_SV2_Completed.json"


def read(name):
    return json.loads((OUT / name).read_text(encoding="utf-8-sig"))


def code(name):
    return (OUT / name).read_text(encoding="utf8")


def node(id, type, name, x, y, wires=None, **kw):
    return dict(id=id, type=type, z=TAB, name=name, x=x, y=y, wires=wires or [], **kw)


def inject(id, name, topic, target, repeat="", once=False):
    return node(id, "inject", name, 290, 1400 if once else 1330, [[target]],
                props=[{"p": "payload"}, {"p": "topic", "vt": "str"}],
                topic=topic, payload="", payloadType="str", repeat=repeat,
                crontab="", once=once, onceDelay=0.5)


def write(name, nodes):
    (OUT / name).write_text(json.dumps(nodes, ensure_ascii=False, indent=2) + "\n", encoding="utf8")


def build():
    base = MAIN if (OUT / MAIN).exists() else "MainFlow_SmartCurtain.json"
    main = [n for n in read(base) if not n["id"].startswith("cc22")]
    for n in main:
        for field in ["nodes", "links"]:
            if field in n:
                n[field] = [CTRL if v == OLD else v for v in n[field] if not v.startswith("cc22")]
        if "wires" in n:
            n["wires"] = [[CTRL if v == OLD else v for v in row if not v.startswith("cc22")] for row in n["wires"]]
        if n["id"] == OLD:
            n["id"] = CTRL
        if n["type"] == "blynk-iot-client":
            n["key"] = ""
            n["enabled"] = False
        n.pop("credentials", None)
    byid = {n["id"]: n for n in main}
    byid[TAB].update(label="MainFlow_SmartCurtain", disabled=False,
        info="Main SV2 + Blynk SV3. One arbiter / one heartbeat. Manual 30s; schedule VN 06:00/18:00; temperature 30/28C; ADC hold 3s, stale >5s. Blynk: configure token and enable its client. Endpoint completion requires matching ESP32 JSON state and limit switch.")
    byid[CTRL].update(name="Phân xử ánh sáng / lịch / lệnh tay / nhiệt độ",
        func=code("SmartCurtain_Controller.js"), outputs=2,
        initialize='context.set("curtain", null);', finalize="", libs=[])
    byid["8a4ddea3b0b5912f"]["name"] = "Kiểm tra ADC / TTL / ACK · 1 giây"
    byid["90bfbe59a7ced663"]["active"] = True
    # The submitted main snippet had no temperature wire to its own arbiter.
    for id, link in [("6bc20b3fc284a508", "bbc310d72f452461"), ("bbc310d72f452461", "6bc20b3fc284a508")]:
        if link not in byid[id]["links"]:
            byid[id]["links"].append(link)
    extra = []
    for id, suffix, name, y in [
        ("cc22000000000001", "state", "JSON trạng thái + xác nhận đích", 1230),
        ("cc22000000000002", "event/jam", "Khóa JAMMED / mở khóa CLEARED", 1280),
    ]:
        extra.append(node(id, "mqtt in", name, 320, y, [[CTRL]], topic="remcuatudong/"+suffix,
            qos="0", datatype="utf8", broker=BROKER, nl=False, rap=True, rh=0, inputs=0))
    extra += [
        inject("cc22000000000003", "Resync sau kiểm tra · hủy lệnh cũ", "remcuatudong/controller/resync", CTRL),
        node("cc22000000000004", "status", "Kết nối MQTT → hủy lệnh khi thay đổi", 650, 1330, [[CTRL]], scope=["1ac3c3069c4c2016"]),
        inject("cc22000000000005", "Đồng hồ lịch · 1 giây", "remcuatudong/schedule/tick", "cc22000000000006", "1", True),
        node("cc22000000000006", "function", "Lịch VN · mở 06:00 / đóng 18:00", 690, 1400,
            [[CTRL], ["cc22000000000007"]], func=code("SmartCurtain_Schedule.js"), outputs=2,
            initialize='context.set("startedAt", Date.now());', finalize="", libs=[]),
        node("cc22000000000007", "debug", "LỊCH ĐÃ ĐẾN HẠN", 1060, 1400,
            active=True, tosidebar=True, console=False, complete="payload", targetType="msg")
    ]
    main += extra
    voice = read("Voice_SmartCurtain.json")
    for n in voice:
        if n["id"] == "a4a3357ea7e2b3cb":
            n["func"] = n["func"].replace('["dong rem",0],', '["dong het",0], ["dong rem",0],') if '["dong het",0]' not in n["func"] else n["func"]
            n["func"] = n["func"].replace('["mo het rem",100],', '["mo het",100], ["mo het rem",100],') if '["mo het",100]' not in n["func"] else n["func"]
    telegram = read("Telegram_SmartCurtain.json")
    for n in telegram:
        if n["type"] == "tab":
            n.update(disabled=True, info="Configure Telegram bot token and chat allow-list, then enable this tab. /trangthai reads ESP32 state; alerts are deduplicated. TEST injects do not reset the ESP32.")
        if n["type"] == "telegram bot":
            for key in ["token", "chatids", "usernames", "credentials"]:
                n.pop(key, None)
            n["chatids"] = ""
            n["usernames"] = ""
        for id, filename in {
            "b8bd0e44824ecd2b": "SmartCurtain_TelegramCache.js",
            "021a4c2d70c7fbec": "SmartCurtain_TelegramQuery.js",
            "c4cdaa85f25786fe": "SmartCurtain_TelegramAlert.js",
        }.items():
            if n["id"] == id:
                n["func"] = code(filename)
    combined, shared, modules = [], {}, {}
    for n in main + telegram + voice:
        if n["type"] == "global-config":
            modules.update(n.get("modules", {}))
            continue
        if n["id"] in shared:
            if n != shared[n["id"]]:
                raise ValueError("Conflicting shared config: " + n["id"])
            continue
        shared[n["id"]] = n
        combined.append(n)
    combined.append(dict(id="e136a21bc8fae8a0", type="global-config", env=[], modules=modules))
    write(MAIN, main)
    write("Voice_SmartCurtain.json", voice)
    write("Telegram_SmartCurtain.json", telegram)
    write("RemCuaTuDong.json", combined)
    print("Built", len(combined), "nodes, 3 tabs; one arbiter/heartbeat. No deployment.")


if __name__ == "__main__":
    build()
