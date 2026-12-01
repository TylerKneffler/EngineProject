"""Writes the engine's binary asset format (Engine/Core/Serialization/
BinaryAsset.cpp, AssetWriteBinary): a JSON tree as "EBIN" 1, a key table and
tagged values (varint integers, f32/f64 numbers). AssetParse reads it, and
plain JSON too; binary is about a third of the size for number-heavy data.
"""

import math
import struct

NULL, FALSE, TRUE, INTEGER, FLOAT32, FLOAT64, STRING, ARRAY, OBJECT = range(9)


def _var(out, value):
    while value >= 128:
        out.append((value & 127) | 128)
        value >>= 7
    out.append(value)


def _string(out, text):
    data = text.encode("utf-8")
    _var(out, len(data))
    out += data


def _keys(value, keys):
    if isinstance(value, dict):
        for key, item in value.items():
            keys.setdefault(key, len(keys))
            _keys(item, keys)
    elif isinstance(value, (list, tuple)):
        for item in value:
            _keys(item, keys)


def _value(out, value, keys):
    if value is None:
        out.append(NULL)
    elif value is True:
        out.append(TRUE)
    elif value is False:
        out.append(FALSE)
    elif isinstance(value, (int, float)):
        number = float(value)
        if math.isfinite(number) and number == math.trunc(number) and -2**31 <= number < 2**31 and \
                not (number == 0 and math.copysign(1, number) < 0):
            integer = int(number)
            out.append(INTEGER)
            _var(out, ((integer << 1) ^ (integer >> 31)) & 0xFFFFFFFFFFFFFFFF if integer < 0 else integer << 1)
        elif math.isfinite(number) and struct.unpack("<f", struct.pack("<f", number))[0] == number:
            out.append(FLOAT32)
            out += struct.pack("<f", number)
        else:
            out.append(FLOAT64)
            out += struct.pack("<d", number)
    elif isinstance(value, str):
        out.append(STRING)
        _string(out, value)
    elif isinstance(value, (list, tuple)):
        out.append(ARRAY)
        _var(out, len(value))
        for item in value:
            _value(out, item, keys)
    elif isinstance(value, dict):
        out.append(OBJECT)
        _var(out, len(value))
        for key, item in value.items():
            _var(out, keys[key])
            _value(out, item, keys)
    else:
        raise TypeError(f"cannot store {type(value).__name__}")


def dumps(value):
    keys = {}
    _keys(value, keys)
    out = bytearray(b"EBIN\x01")
    _var(out, len(keys))
    for key in keys:
        _string(out, key)
    _value(out, value, keys)
    return bytes(out)
