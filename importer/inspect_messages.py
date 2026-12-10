"""Inspect the byte layout of the local LS11 message resources."""

from pathlib import Path
from struct import unpack_from


def ls11_sections(archive: bytes):
    if not archive.startswith(b"LS11"):
        raise ValueError("Expected an LS11 archive")
    dictionary = archive[16:272]
    table = 272
    while unpack_from(">I", archive, table)[0]:
        packed_size, expanded_size, start = unpack_from(">III", archive, table)
        data = archive[start : start + packed_size]
        if len(data) != packed_size:
            raise ValueError("Truncated data")
        if packed_size == expanded_size:
            yield data
        else:
            yield decompress(data, expanded_size, dictionary)
        table += 12


def decompress(data: bytes, size: int, dictionary: bytes) -> bytes:
    def codes():
        bits = ((byte >> shift) & 1 for byte in data for shift in range(7, -1, -1))
        for bit in bits:
            value, width = 0, 1
            while bit:
                value = (value << 1) | 1
                width += 1
                bit = next(bits)
            value <<= 1
            remainder = 0
            for _ in range(width):
                remainder = (remainder << 1) | next(bits)
            yield value + remainder

    stream = codes()
    output = bytearray()
    while len(output) < size:
        value = next(stream)
        if value < 256:
            output.append(dictionary[value])
            continue
        distance = value - 256
        length = next(stream) + 3
        if not 0 < distance <= len(output) or length + len(output) > size:
            raise ValueError("Invalid LS11 backreference")
        for _ in range(length):
            output.append(output[-distance])
    return bytes(output)


def main():
    root = Path(__file__).parent
    paths = [root / "ps2-message-bank.bin"]
    paths.extend(sorted((root / "Prefix/drive_c/San11PK/Media/msg").glob("*.s11")))
    for path in paths:
        for index, data in enumerate(ls11_sections(path.read_bytes())):
            print(path.name, index, len(data), data[:36].hex(" "))
            (root / f"{path.stem}-{index}.decoded").write_bytes(data)


if __name__ == "__main__":
    main()
