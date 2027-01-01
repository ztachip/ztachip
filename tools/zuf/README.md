# Shared ZUF reader, writer and inspector

A ZUF is a typed, sequential container for a prepared ztachip model.
[zuf.py](zuf.py) uses only the Python standard library. [SW/base/zuf.cpp](../../SW/base/zuf.cpp)
reads the same records for C++ and MicroPython. Model-specific code belongs
to the [CNN](../../SW/models/tools/cnn/README.md) and
[SmolVLM2](../../SW/models/tools/vlm/README.md) converters.

## Inspect a model

Run from the repository root with Python 3.10 or newer.

```sh
python3 tools/zuf/zuf.py SW/models/mobilenetv3/generated/MOBILENETV3.ZUF --expect MobileNetV3 classification --list
python3 tools/zuf/zuf.py SW/models/yolov10/generated/YOLOV10.ZUF --expect YOLOv10 detection --list
python3 tools/zuf/zuf.py SW/models/smolVLM2/generated/SMOLVLM2.ZUF --expect SmolVLM2 vlm
python3 tools/zuf/zuf.py SW/models/smolVLM2/generated/SMOLVLM2_PC.ZUF --expect SmolVLM2 vlm
```

Without flags the command prints the model name, component, container
version, byte length and number of records. `--list` adds offsets, byte
lengths, element counts, types and keys. `--expect` checks two case-sensitive
strings and returns a nonzero status on mismatch. An invalid length, duplicate
key, wrong type width, broken alignment, missing identity or missing EOF
also fails. The inspector checks the container. The application checks its
own variant, schema, tensor shapes and matrix layout.

| File | `model.name` | `model.component` | Consumer |
| --- | --- | --- | --- |
| `MOBILENETV3.ZUF` | `MobileNetV3` | `classification` | `GraphNodeClassification` requires variant `small-1.0`, CNN schema 2 and 1,000 labels |
| `YOLOV10.ZUF` | `YOLOv10` | `detection` | `GraphNodeYolo` also requires variant `n` and CNN schema 1 or the original YOLO schema 3 |
| `SMOLVLM2.ZUF` or `SMOLVLM2_PC.ZUF` | `SmolVLM2` | `vlm` | `GraphNodeLLM` and `GraphNodeVisionEncoder` |

The application uses the uppercase folder name. The first two records identify
the file contents. Each node checks its own keys and layout. Neither field authenticates the source or measures accuracy.
Use a trusted export and check its distribution checksum.

## Write and read records in Python

This runnable example writes a small **test fixture**. Use a fresh path.
Run `python3` from the repository root.

```python
from pathlib import Path
from tools.zuf import zuf

path = Path("FIXTURE.ZUF")
with zuf.ZUF(path, "Fixture", "test") as out:
    out.u32("schema", 1)
    out.ints("shape", [2, 2])
    out.strings("labels", ["dark", "light"])
    offset = out.blob("values", bytes([0, 1, 2, 3]), alignment=4096)

data, records = zuf.read(path, "Fixture", "test")
entry = records["values"]
assert entry.kind == zuf.U8 and entry.count == 4
assert entry.offset == offset and offset % 4096 == 0
assert entry.payload(data).tolist() == [0, 1, 2, 3]
```

| Function | Contract |
| --- | --- |
| `ZUF(path, model, component)` | Exclusively create a new file and write both identity strings. The context manager finalizes the header on success and removes a partial write on error. |
| `u32`, `ints` | Write one or several unsigned 32-bit values. |
| `string`, `strings` | Encode NUL-terminated UTF-8 strings. Each value counts as one item. |
| `blob(key, data, alignment=16)` | Write an array of bytes and return the payload offset. For signed INT8 use the two’s complement bytes. |
| `item(kind, key, count, raw, alignment=16)` | Write pre-encoded little-endian bytes. Set count to the number of typed elements, including for FP16, BFLOAT and FLOAT. |
| `index_zuf(data)` | Validate the directory and return an ordered key-to-entry mapping. `allow_legacy=True` is reserved for migration of unnamed inputs. |
| `identity(data, entries)` and `string(data, entries, key)` | Read the identity pair or a scalar string. |
| `read(path, model, component)` | Read and validate the file, require the exact identity and return the backing bytes and entries. `Entry.payload(data)` returns a memory view into those bytes. |

Do all arithmetic and packing before serialization. Keep quantization constants,
layout markers and graph-specific offsets in the application schema. The
converter and consumer must agree on units. A byte offset into a parameter
record differs from an offset into the whole file.

## Read in C++

```cpp
ZUF file;
if (file.Open("FIXTURE", "Fixture", "test", 8192) != ZtaStatusOk)
    return ZtaStatusFail;
uint32_t count;
uint8_t *values;
if (!file.ReadArrayU8("values", count, &values) || count != 4)
    return ZtaStatusFail;
// Use values while file is open. Finish any outstanding jobs before Close().
file.Close();
```

The optional fourth argument bounds the model size in bytes. The reader
checks the header and both identifiers in the first 256 bytes. On FPGA, the reader
checks the model header and downloads the file to one page-aligned buffer.
The PC HAL tries `ID_PC.ZUF` before `ID.ZUF`. Live graph nodes using the
same ID share one buffer until the last view closes. All sources share the same record validation.
Keep the `ZUF` alive until the final user of its views has completed.
An attempted reopen invalidates previous views, even when the new open fails.

The optional C++ writer uses `Create(filename, model, component)`,
`WriteItem*` or `WriteItemArray*`, then `CreateComplete()`. The standalone
GGUF quantizer uses the input’s `general.name` for the text family. For
the supported SmolVLM2 model use its pinned Python generator.

## Binary contract

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 8 | ASCII `ZTACHIP!` |
| 8 | 4 | Big-endian total file length including EOF |
| 12 | 16 | Four little-endian U32 version words, `0, 0, 0, 1` |
| 28 | 16 | Reserved zeros |
| 44 | variable | Records beginning with `model.name` then `model.component` |
| Last byte | 1 | Type 0, end of file |

All record integers are little-endian. Each record contains a one-byte type,
four-byte total record length, NUL-terminated key, four-byte item count,
one-byte gap tag, gap bytes and payload. The length includes the record
header and padding. The gap tag is 64 plus a gap of 0 to 15 zero bytes.
The absolute payload offset is divisible by 16. Numeric counts times their
type width must equal the payload length. Keys are unique and use at most
1023 UTF-8 bytes. Each identity is one string of 1 to 63 printable ASCII
characters with at least one non-space.

| ID | Payload | Element width |
| --- | --- | --- |
| 1 | U32 | 4 |
| 2 | FLOAT | 4 |
| 3 | BFLOAT | 2 |
| 4 | STRING | NUL-terminated per element |
| 5 | U8 | 1 |
| 6 | FP16 | 2 |

For alignment up to 4096 choose a power of two. The writer inserts a normal
byte record named `zta.pad.<key>` if a 16-byte gap cannot reach the next
boundary. Consumers look up actual keys and ignore padding records. Keep
the `zta.pad.` prefix free when defining application keys.

The container version remains 1. Mandatory identity records are an application
compatibility change. Upgrade older [CNN](../../SW/models/tools/cnn/README.md#older-images) or
[SmolVLM2](../../SW/models/tools/vlm/README.md#upgrade-earlier-files) exports before loading them. The YOLO graph schema version is independent of the
container version.

## Regression checks

```sh
python3 -m unittest discover -s tools/zuf -v
python3 -m unittest discover -s SW/models/tools/vlm -v
```

With `c++` available, the first suite compiles [roundtrip.cpp](roundtrip.cpp)
against the real reader, counts model downloads, checks page alignment,
rejects wrong or malformed inputs and compares C++ and Python file bytes.
The second suite uses NumPy for the SmolVLM2 layout and quantization tests.
