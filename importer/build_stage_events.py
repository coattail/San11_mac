"""Adapt the original PS2 stage event records and strings to the PC data layout."""
import argparse
from collections import Counter
from hashlib import sha256
from itertools import accumulate
import json
from pathlib import Path
from struct import pack, pack_into, unpack_from

from inspect_messages import ls11_sections
from prepare_stage_data import ARCHIVE_SHA256, STAGE_EVENT_ID
from stage_messages import encode_translation, source_table


ROOT = Path(__file__).resolve().parent
GAME = ROOT / "Prefix/drive_c/San11PK"
EXPANSION = ROOT / "Saves/Koei/San11 Tc/Expansion"
STOCK_MSG = ROOT / "pc-stock-S11MSG03.s11"
SCRIPT_OBJECTS = {slot: slot + 1 for slot in (105, 124, 126, 127, 137, 139)}
STAGE_EVENT_COUNTS = {20: 5, 21: 4, 22: 5, 23: 5, 24: 5, 25: 10, 26: 6, 27: 5}


def rebind_commands(record, start, first_message, message_count):
    commands, = unpack_from("<I", record, start + 16)
    for offset in range(start + 48, start + 48 + 12 * commands, 12):
        slot, operation_type, operand = unpack_from("<3i", record, offset)
        if operation_type == 14 and slot in SCRIPT_OBJECTS:
            pack_into("<i", record, offset, SCRIPT_OBJECTS[slot])
        if slot in (2, 20) and operation_type == 4 and 56000 <= operand < 56000 + message_count:
            pack_into("<i", record, offset + 8, first_message + operand - 56000)


def stage_events(source, first_message, message_count):
    count, condition_size = unpack_from("<II", source, 16)
    index_bytes = 4 * (count + 1)
    conditions = unpack_from(f"<{count + 1}I", source, 256)
    effects = unpack_from(f"<{count + 1}I", source, 256 + index_bytes)
    condition_start = 256 + 2 * index_bytes
    effect_start = condition_start + condition_size
    assert conditions[-1] == condition_size and effect_start + effects[-1] == len(source)

    selected_conditions, selected_effects = [], []
    categories = Counter()
    scenarios = Counter()
    for record in range(count):
        condition = bytearray(source[condition_start + conditions[record]:condition_start + conditions[record + 1]])
        scenario, _, _, category = unpack_from("<4I", condition)
        if not 20 <= scenario < 28:
            continue
        effect = bytearray(source[effect_start + effects[record]:effect_start + effects[record + 1]])
        rebind_commands(condition, 64, first_message, message_count)
        rebind_commands(effect, 0, first_message, message_count)
        selected_conditions.append(condition)
        selected_effects.append(effect)
        categories[category] += 1
        scenarios[scenario] += 1
    assert scenarios == STAGE_EVENT_COUNTS

    cond = [0, *accumulate(map(len, selected_conditions))]
    eff = [0, *accumulate(map(len, selected_effects))]
    header = bytearray(source[:256])
    count = len(selected_conditions)
    size = len(header) + 8 * (count + 1) + cond[-1] + eff[-1]
    pack_into("<5I", header, 8, STAGE_EVENT_ID, 20, count, cond[-1], max(map(len, selected_effects)))
    pack_into("<I", header, 28, size)
    pack_into("<20I", header, 32, *(categories[i] for i in range(20)))
    combined = (header + pack(f"<{count + 1}I", *cond) + pack(f"<{count + 1}I", *eff)
                + b"".join(selected_conditions) + b"".join(selected_effects))
    assert len(combined) == size
    return combined, scenarios


def message_table(path):
    data, = ls11_sections(path.read_bytes())
    count, = unpack_from("<H", data)
    starts = (*unpack_from(f"<{count}I", data, 2), len(data))
    assert starts[0] == 2 + 4 * count and tuple(sorted(starts)) == starts
    return [data[start:end] for start, end in zip(starts, starts[1:])]


def uncompressed_message_archive(messages):
    start = 2 + 4 * len(messages)
    offsets = [start, *accumulate(map(len, messages), initial=start)][1:-1]
    assert len(offsets) == len(messages)
    payload = pack("<H", len(messages)) + pack(f"<{len(messages)}I", *offsets) + b"".join(messages)
    return b"LS11" + bytes(12) + bytes(range(256)) + pack(">4I", len(payload), len(payload), 288, 0) + payload


def source_banks(path):
    with path.open("rb") as archive:
        checksum = sha256()
        while chunk := archive.read(1024 * 1024):
            checksum.update(chunk)
        if checksum.hexdigest() != ARCHIVE_SHA256:
            raise ValueError("PS2 原始資源檔版本不符")

        entries = []
        for index in (4, 23):
            archive.seek(16 + index * 8)
            sector, size = unpack_from("<II", archive.read(8))
            archive.seek(sector * 2048)
            entries.append(archive.read(size))
    return entries


def build(archive_path, stock_messages_path, translations, preview=False):
    message_bank, event_bank = source_banks(archive_path)
    dialog = source_table(list(ls11_sections(message_bank))[27])
    stock_messages = message_table(stock_messages_path)
    assert len(dialog) == 225 and len(stock_messages) == 3934
    expected_keys = {str(i) for i in range(len(dialog))}
    if not translations.keys() <= expected_keys or (not preview and translations.keys() != expected_keys):
        missing = sorted(expected_keys - translations.keys(), key=int)
        raise ValueError(f"關卡翻譯索引不完整，缺少 {missing}")

    encoded = []
    for index, source in enumerate(dialog):
        localized = translations.get(str(index))
        if localized:
            try:
                encoded.append(encode_translation(source, localized))
            except (UnicodeError, ValueError) as error:
                raise ValueError(f"關卡文字 {index}：{error}") from error
        elif preview:
            encoded.append(f"[PS2 {index:03}]".encode("ascii") + b"\x05\x05\x05")
        else:
            raise ValueError(f"關卡文字 {index} 為空")

    messages = stock_messages + encoded
    packed = uncompressed_message_archive(messages)
    payload, = ls11_sections(packed)
    assert payload.startswith(pack("<H", len(messages))) and payload.endswith(encoded[-1])
    selected, scenarios = stage_events(event_bank, 15000 + len(stock_messages), len(dialog))
    return selected, packed, scenarios


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("translation", type=Path)
    parser.add_argument("--preview", action="store_true")
    args = parser.parse_args()
    translations = json.loads(args.translation.read_text(encoding="utf-8"))
    selected, messages, scenarios = build(ROOT / "S11PKRES.BIN", STOCK_MSG, translations, args.preview)
    (ROOT / "selected-ps2-stages.eve").write_bytes(selected)
    (ROOT / "stage-S11MSG03.s11").write_bytes(messages)
    print(f"{sum(scenarios.values())} 個原始事件與 {len(translations)} 則繁中訊息")


if __name__ == "__main__":
    main()
