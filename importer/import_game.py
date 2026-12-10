"""Install a playable copy using the original resources selected by the player."""

import argparse
from hashlib import sha256
import fcntl
import json
from pathlib import Path
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory
from uuid import uuid4

from build_stage_events import build, message_table, source_banks
from inspect_messages import ls11_sections
from prepare_stage_data import archive_entries, character_mapping, localize, STAGE_TITLES
from stage_messages import source_table
from stage_runtime import STOCK_EXE_SHA256, build_runtime, replace

PC_MESSAGE = Path("Media/msg/S11MSG03.s11")
PC_TUTORIAL = Path("Media/script/data/TS000000.s11")
PC_TUTORIAL_SHA = "19df710138fbcb7fed8f82d9e7ef51b683f2775c54b4bce59bae6e5c82e2d38e"
PC_MESSAGE_SHA = "88c5d07389a57ecf3c2f21ded55dd578cebce0f460c8e1fa5a86de8b83b9d53f"

# Equivalent glyphs where the Japanese form is absent from Windows CP950.
GLYPHS = str.maketrans(
    "・ー乗乱争会働内処労単却参収営嘘囲図国圏圧増壊変学実将帰当惨戦戯戻抜択担拠撃数断来楽様権歓歩残殴毎気涙渇済点猪画礼経継続総脱荘蛮覇覚覧訳軽込郷釈関陥雑頼顔駆麦黄",
    "‧－乘亂爭會勞內處勞單卻參收營噓圍圖國圈壓增壞變學實將歸當慘戰戲返拔擇擔據擊數斷來樂樣權歡步殘毆每氣淚渴濟點豬畫禮經繼續總脫莊蠻霸覺覽譯輕入鄉釋關陷雜賴顏驅麥黃",
)
GLYPHS.update({0xE003: " ", 0xE020: " "})


def original_dialogue(archive):
    bank, _ = source_banks(archive)
    rows = source_table(list(ls11_sections(bank))[27])
    return {str(i): row["source"].translate(GLYPHS) for i, row in enumerate(rows)}


def check_digest(path, expected, label):
    with path.open("rb") as stream:
        value = sha256()
        while chunk := stream.read(1024 * 1024):
            value.update(chunk)
    actual = value.hexdigest()
    if actual != expected:
        raise ValueError(f"{label}版本不符。實際 SHA-256：{actual}")


def case_child(directory, name):
    requested = directory / name
    if requested.exists():
        return requested
    for path in directory.iterdir():
        if path.name.casefold() == name.casefold():
            return path
    raise FileNotFoundError(requested)


def archive_from(disc, scratch):
    if disc.suffix.lower() != ".iso":
        return disc
    target = scratch / "S11PKRES.BIN"
    with target.open("wb") as stream:
        subprocess.run(["/usr/bin/bsdtar", "-xOf", str(disc), "S11PKRES.BIN"],
                       stdout=stream, check=True)
    return target


def copy_game(original, game, executable):
    game.mkdir()
    shutil.copytree(case_child(original, "Media"), game / "Media")
    for name in ("lua5.1.dll", "00000000.256"):
        try:
            source = case_child(original, name)
        except FileNotFoundError:
            continue
        shutil.copy2(source, game / name)
    (game / "san11pk.exe").write_bytes(executable)


def prepare(original, disc, translation, staging, output):
    exe_path = case_child(original, "san11pk.exe")
    check_digest(exe_path, STOCK_EXE_SHA256, "繁中 PC 威力加強版 san11pk.exe")
    media = case_child(original, "Media")
    case_child(media, "san11pkres.bin")
    exe = exe_path.read_bytes()
    expansion = output / "Expansion"
    expansion.mkdir(parents=True)
    messages = None
    if disc:
        stock_msg = original / PC_MESSAGE
        check_digest(stock_msg, PC_MESSAGE_SHA, "繁中 PC 訊息檔")
        reference = original / PC_TUTORIAL
        check_digest(reference, PC_TUTORIAL_SHA, "繁中 PC 教學資料")
        pc_data = reference.read_bytes()
        archive = archive_from(disc, staging)
        with archive.open("rb") as stream:
            entries = archive_entries(stream)
        translations = (json.loads(translation.read_text(encoding="utf-8"))
                        if translation else original_dialogue(archive))
        events, messages, _ = build(archive, stock_msg, translations)
        exe, events = build_runtime(exe, events)
        mapping = character_mapping(entries[24], pc_data)
        for index, (title, target) in enumerate(STAGE_TITLES):
            number = index + 20
            raw = entries[index + 34]
            data, _ = localize(raw, entries[24], pc_data, mapping, number, title, target)
            (expansion / f"TS{number:06d}.s11").write_bytes(data)
        (expansion / "00000100.eve").write_bytes(events)
    exe = bytearray(exe)
    replace(exe, 0x89A546, b"d3d9.dll\0", b"s11d.dll\0")
    game = output / "Game"
    copy_game(original, game, exe)
    if messages:
        (game / PC_MESSAGE).write_bytes(messages)
        stock = message_table(original / PC_MESSAGE)
        if message_table(game / PC_MESSAGE)[:len(stock)] != stock:
            raise ValueError("PC 原有訊息校驗失敗")
    required = (Path("san11pk.exe"), PC_MESSAGE) if disc else (Path("san11pk.exe"),)
    (output / "runtime.sha256").write_text("".join(
        f"{sha256((game / path).read_bytes()).hexdigest()}  {path.as_posix()}\n" for path in required
    ), encoding="utf-8")


def install(args):
    support = args.support.resolve()
    support.mkdir(parents=True, exist_ok=True)
    output = support / "Imported"
    with (support / "game.lock").open("a") as lock:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError as exc:
            raise ValueError("請先退出正在執行的遊戲，再匯入資料。") from exc
        with TemporaryDirectory(prefix="Import-", dir=support) as folder:
            staging = Path(folder)
            content = staging / "Prepared"
            prepare(args.pc.resolve(), args.ps2, args.translation, staging, content)
            previous = support / f"Imported.previous-{uuid4().hex}" if output.exists() else None
            if previous:
                output.rename(previous)
            try:
                content.rename(output)
            except OSError:
                if previous:
                    previous.rename(output)
                raise


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("pc", nargs="?", type=Path, help="Installed Windows game directory")
    parser.add_argument("--support", type=Path)
    parser.add_argument("--ps2", type=Path)
    parser.add_argument("--translation", type=Path)
    parser.add_argument("--export-dialogue", type=Path)
    args = parser.parse_args()
    if args.export_dialogue:
        if not args.ps2:
            parser.error("--export-dialogue requires --ps2")
        with TemporaryDirectory() as folder:
            rows = original_dialogue(archive_from(args.ps2, Path(folder)))
        with args.export_dialogue.open("x", encoding="utf-8") as stream:
            json.dump(rows, stream, indent=2, ensure_ascii=False)
        return
    if not args.pc or not args.support or (args.translation and not args.ps2):
        parser.error("a game directory and --support are required; --translation needs --ps2")
    try:
        install(args)
    except (OSError, ValueError, AssertionError, subprocess.CalledProcessError) as exc:
        sys.exit(str(exc) or "所選資料的遊戲版本不符。")


if __name__ == "__main__":
    main()
