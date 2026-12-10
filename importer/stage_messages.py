"""Project the original stage message entries into a translatable text form."""

from pathlib import Path
import json
import re
from struct import unpack_from
from unicodedata import normalize


ROOT = Path(__file__).resolve().parent
TOKEN = re.compile(r"\{(\d+)\}")
COLOR = re.compile(rb"\x02\x96\d+x")


def tokens(line):
    display = []
    controls = []
    cursor = 0
    assert line.endswith(b"\x05\x05\x05")
    line = line[:-3]
    while cursor < len(line):
        byte = line[cursor]
        if byte in (1, 2, 5, 0x1B):
            if byte == 1:
                assert line[cursor + 1] == ord("C")
                end = cursor + 4
            elif byte == 2:
                if line[cursor + 1] == 0x96:
                    color = COLOR.match(line, cursor)
                    assert color
                    end = color.end()
                else:
                    end = cursor + 3
            elif byte == 5:
                assert line[cursor:cursor + 3] == b"\x05\x05\x05"
                end = cursor + 3
            else:
                assert line[cursor + 1] in (ord("H"), ord("K"))
                end = cursor + 2
            display.append(f"{{{len(controls)}}}")
            controls.append(line[cursor:end].hex())
            cursor = end
        else:
            assert byte >= 0x20 or byte == 0x0A, (cursor, hex(byte))
            end = cursor + (2 if 0x81 <= byte <= 0x9F or 0xE0 <= byte <= 0xFC else 1)
            display.append(line[cursor:end].decode("cp932"))
            cursor = end
    japanese = normalize("NFKC", "".join(display))
    return {"source": japanese, "tokens": controls}


def source_table(data):
    count, = unpack_from("<H", data)
    starts = (*unpack_from(f"<{count}I", data, 2), len(data))
    assert starts[0] == 2 + 4 * count and tuple(sorted(starts)) == starts
    return [tokens(data[a:b]) for a, b in zip(starts, starts[1:])]


def encode_translation(source, translation):
    marks = TOKEN.findall(translation)
    if marks != [str(i) for i in range(len(source["tokens"]))]:
        raise ValueError(f"控制符序列不一致 {translation}")
    data = bytearray()
    last = 0
    for match in TOKEN.finditer(translation):
        data.extend(translation[last:match.start()].encode("cp950"))
        data.extend(bytes.fromhex(source["tokens"][int(match[1])]))
        last = match.end()
    data.extend(translation[last:].encode("cp950"))
    return bytes(data) + b"\x05\x05\x05"


if __name__ == "__main__":
    source = source_table((ROOT / "ps2-message-bank-27.decoded").read_bytes())
    (ROOT / "stage-dialogue-source.json").write_text(json.dumps(source, ensure_ascii=False, indent=2) + "\n")
    print(f"{len(source)} entries, {sum(len(x['source']) for x in source)} characters")
