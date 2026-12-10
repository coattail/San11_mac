#!/usr/bin/env python3
"""Prepare localized expansion scenarios from the user's own PS2 disc image."""

import argparse
from collections import Counter, defaultdict
from hashlib import sha256
import json
from pathlib import Path
import struct
import subprocess
import tempfile


ARCHIVE_NAME = "S11PKRES.BIN"
ARCHIVE_SIZE = 517752832
ARCHIVE_SHA256 = "b667bf487a0a75d7904d26b31f410baeb5dde28d65527843c9b02d58e2893dd8"
SCENARIO_SIZE = 1149133
SCENARIO_HEADER = b"\x00\x00\xfe\xff\x0c\x00\x00\x00KOEI%SAN11"
TITLE_OFFSETS = (94, 492)
PERSON_OFFSET, PERSON_COUNT, PERSON_SIZE = 297470, 1100, 203
ITEM_OFFSET, ITEM_COUNT, ITEM_SIZE = 520770, 100, 57
STAGE_EVENT_ID = 0x100
EVENT_FLAGS_OFFSET = 746898
STAGE_TITLES = (
    ("董卓追討戦", "董卓追討戰"), ("黄巾討伐戦", "黃巾討伐戰"),
    ("劉備討伐戦", "劉備討伐戰"), ("官渡前哨戦", "官渡前哨戰"),
    ("黄祖討伐戦", "黃祖討伐戰"), ("麦城脱出戦", "麥城脫出戰"),
    ("南蛮防衛戦", "南蠻防衛戰"), ("街亭防衛戦", "街亭防衛戰"),
)


def archive_entries(archive):
    digest = sha256()
    while chunk := archive.read(1024 * 1024):
        digest.update(chunk)
    if archive.tell() != ARCHIVE_SIZE or digest.hexdigest() != ARCHIVE_SHA256:
        raise ValueError("需要日版 PS2 威力加强版 SLPM-66701 1.01 的原始资源档")
    archive.seek(0)
    magic, count, sector_size, _ = struct.unpack("<4sIII", archive.read(16))
    if (magic, count, sector_size) != (b"LINK", 9383, 2048):
        raise ValueError("PS2 资源档索引损坏")
    entries = {}
    for index in (24, *range(34, 42)):
        archive.seek(16 + index * 8)
        sector, size = struct.unpack("<II", archive.read(8))
        offset = sector * sector_size
        if offset < 16 + count * 8 or size != SCENARIO_SIZE or offset + size > ARCHIVE_SIZE:
            raise ValueError(f"资源项 {index} 超出范围")
        archive.seek(offset)
        data = archive.read(size)
        scenario_header(data)
        entries[index] = data
    return entries


def scenario_header(data):
    if len(data) != SCENARIO_SIZE or not data.startswith(SCENARIO_HEADER):
        raise ValueError("关卡大小或版本头不匹配")
    if struct.unpack_from("<II", data, 24) != (0, 23):
        raise ValueError("关卡记录版本不匹配")
    return struct.unpack_from("<I", data, 90)[0]


def name_fields(record):
    return (record[start:start + 5].split(b"\0", 1)[0] for start in (0, 5, 10))


def character_mapping(ps2, pc):
    counts = defaultdict(Counter)
    for index in range(PERSON_COUNT):
        start = PERSON_OFFSET + index * PERSON_SIZE
        for source, target in zip(name_fields(ps2[start:start + 15]), name_fields(pc[start:start + 15])):
            a = source.decode("cp932")
            b = target.decode("cp950", errors="replace")
            if len(a) == len(b) and "\ufffd" not in b:
                for original, localized in zip(a, b):
                    counts[original][localized] += 1
    mapping = {}
    for original, options in counts.items():
        ranked = options.most_common(2)
        if original in options:
            mapping[original] = original
        elif len(ranked) == 1 or ranked[0][1] > ranked[1][1]:
            mapping[original] = ranked[0][0]
    return mapping


def localize(stage, source_reference, pc_reference, mapping, scenario_id, title, localized_title):
    if scenario_header(stage) != scenario_id:
        raise ValueError(f"关卡编号不匹配 {scenario_id}")

    output = bytearray(stage)
    source_title = title.encode("cp932")
    new_title = localized_title.encode("cp950")
    if len(source_title) != len(new_title):
        raise ValueError("标题字段长度发生变化")
    for start in TITLE_OFFSETS:
        end = start + len(source_title)
        if stage[start:end + 1] != source_title + b"\0":
            raise ValueError(f"关卡标题资料不匹配 {scenario_id}")
        output[start:end] = new_title

    special_people = []
    for index in range(PERSON_COUNT):
        start = PERSON_OFFSET + index * PERSON_SIZE
        name = stage[start:start + 15]
        if not any(name):
            continue
        if name == source_reference[start:start + 15]:
            if source_reference[start + 53:start + 55] != pc_reference[start + 53:start + 55]:
                raise ValueError(f"武将身份不匹配 {index}")
            output[start:start + 53] = pc_reference[start:start + 53]
            continue
        special_people.append(index)
        for field_index, field in enumerate(name_fields(name)):
            decoded = field.decode("cp932")
            localized = "".join(mapping.get(character, character) for character in decoded)
            encoded = localized.encode("cp950")
            if len(encoded) > 4:
                raise ValueError(f"武将名称超过字段容量 {index}")
            field_start = start + field_index * 5
            output[field_start:field_start + 5] = encoded.ljust(5, b"\0")
        output[start + 15:start + 53] = bytes(38)

    for index in range(ITEM_COUNT):
        start = ITEM_OFFSET + index * ITEM_SIZE
        end = start + 37
        if stage[start:end] != source_reference[start:end]:
            raise ValueError(f"发现与参考档不同的宝物名称 {index}")
        output[start:end] = pc_reference[start:end]

    # Enable the imported event bank while retaining the disc's original flags.
    flag_index, flag_bit = divmod(STAGE_EVENT_ID, 8)
    output[EVENT_FLAGS_OFFSET + flag_index] |= 1 << flag_bit
    return bytes(output), special_people


def extract(args, staging):
    if args.source.suffix.lower() != ".iso":
        with args.source.open("rb") as archive:
            return archive_entries(archive)
    with (staging / ARCHIVE_NAME).open("w+b") as archive:
        subprocess.run(
            ["/usr/bin/bsdtar", "-xOf", str(args.source.resolve()), ARCHIVE_NAME],
            stdout=archive,
            check=True,
        )
        archive.seek(0)
        return archive_entries(archive)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="本机 PS2 ISO 或 S11PKRES.BIN")
    parser.add_argument("pc_reference", type=Path, help="原版繁中 PC 的 TS000000.s11")
    parser.add_argument("output", type=Path, help="生成结果的新目录，仅供测试")
    args = parser.parse_args()
    pc_reference = args.pc_reference.read_bytes()
    if scenario_header(pc_reference) != 0 or pc_reference[94:108] != "國勢強化之基礎".encode("cp950"):
        raise SystemExit("PC 参考档应为原版繁中 TS000000.s11")
    output = args.output.resolve()
    if output.exists():
        raise SystemExit(f"目标已经存在 {output}")

    with tempfile.TemporaryDirectory(dir=output.parent) as temporary:
        staging = Path(temporary)
        entries = extract(args, staging)
        ps2_reference = entries[24]
        mapping = character_mapping(ps2_reference, pc_reference)
        prepared = staging / "prepared"
        prepared.mkdir()
        records = []
        for index, (title, localized_title) in enumerate(STAGE_TITLES):
            scenario_id = 20 + index
            source = entries[34 + index]
            data, special_people = localize(
                source, ps2_reference, pc_reference, mapping, scenario_id, title, localized_title,
            )
            name = f"TS{scenario_id:06d}.s11"
            (prepared / name).write_bytes(data)
            records.append({
                "id": scenario_id, "title": localized_title, "file": name,
                "source_sha256": sha256(source).hexdigest(),
                "localized_sha256": sha256(data).hexdigest(),
                "scenario_specific_person_ids": special_people,
            })
        (prepared / "manifest.json").write_text(
            json.dumps(records, ensure_ascii=False, indent=2) + "\n", encoding="utf-8",
        )
        prepared.rename(output)
    print(f"已生成 {len(records)} 份关卡数据测试档，{output}")


if __name__ == "__main__":
    main()
