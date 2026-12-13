# SmolVLM2 ZUF generator

`generate_zuf.py` builds **VISION_ZTA_Z.ZUF** and **TEXT_ZTA.ZUF** directly from the original SmolVLM2-256M checkpoint. It is self-contained: the earlier export scripts are not needed.

The default outputs were regenerated from the checkpoint and compared with the user's attached vision ZUF and the saved text ZUF. **Both are byte-for-byte identical**, including metadata, tokenizer, tensor payloads, record order, alignment, and padding. This is a file-generation test; inference on the FPGA was not rerun.

| Generated output | Saved reference | Bytes | Result |
|---|---|---:|---|
| VISION_ZTA_Z.ZUF | Uploaded VISION_ZTA_Z(1).ZUF | 105,502,337 | Exact match |
| TEXT_ZTA.ZUF | SMOLVLM2_TEXT_ZTA.ZUF | 121,099,489 | Exact match |

The saved SMOLVLM2_TEXT_ZTA_FTZ.ZUF has the same bytes as the text reference above. The output filename does not affect ZUF contents.

This revision corrects the vision reference used by the first generator package. That package generated a 103,142,993-byte version which omitted `embeddings.patch_embedding.weight` (the original FP32 patch tensor). The user's earlier distributed file retains this record as well as the INT16 patch weights and FP32 scales. All shared tensor and metadata payloads were identical, but the files were not. This generator now retains the FP32 record and verifies against the attached 105,502,337-byte file. The text output is unchanged.

## Install the Python environment

Use **64-bit Python 3.12**, the version used for testing. The generator requires Python 3.11 or newer. Extract the ZIP and keep `generate_zuf.py` and `requirements.txt` in the same folder. The test scripts are optional and are not needed to generate the models.

### Windows (Command Prompt)

1. If Python 3.12 is not already installed, install the **Python install manager** from [python.org/downloads](https://www.python.org/downloads/). Open a new Command Prompt and install the runtime:

   ```bat
   pymanager install 3.12
   ```

2. Open Command Prompt in the folder containing the extracted generator files. Check Python, create a virtual environment, activate it, and install the dependencies:

   ```bat
   py -3.12 --version
   py -3.12 -m venv .venv
   .venv\Scripts\activate.bat
   python -m pip install --upgrade pip
   python -m pip install -r requirements.txt
   ```

3. Run the recommended command in the next section from this same terminal. When opening a new Command Prompt later, return to the generator folder and run `.venv\Scripts\activate.bat` again. You do not need to reinstall the packages each time.

These activation commands are for **Command Prompt (`cmd.exe`)**. Python's [Windows installation instructions](https://docs.python.org/3/using/windows.html) describe the install manager.

### Linux (bash)

With Python 3.11 or newer and its `venv` support installed, open a terminal in the extracted generator folder:

```sh
python3 --version
python3 -m venv .venv
source .venv/bin/activate
python -m pip install --upgrade pip
python -m pip install -r requirements.txt
```

If Python or `venv` is unavailable, install them using your distribution's package manager before running these commands. Check that `python3 --version` reports at least 3.11. In later terminal sessions, activate the environment again with `source .venv/bin/activate`.

The virtual environment keeps this generator's packages separate from other Python projects. Run `deactivate` when finished. See Python's [virtual environment documentation](https://docs.python.org/3.12/library/venv.html) for details.

## Recommended options for the ztachip example

With the Python environment active, run:

```sh
python generate_zuf.py --out-dir generated --embedding INT8 --fp16-subnormals off
```

Use these settings for the ztachip VLM/LLM example:

| Setting | Reason |
|---|---|
| `--embedding INT8` | Store the text token embedding as INT8 with FLOAT16 scales; matches `LLM_TOKEN_EMBEDDING_INT8=1` in the example. |
| `--fp16-subnormals off` | Flush FLOAT16 subnormals to zero in both files because the target FPU does not support them. |
| `--out-dir generated` | Write the output files into the `generated` folder. |

This produces `generated/VISION_ZTA_Z.ZUF`, `generated/TEXT_ZTA.ZUF`, and `generated/build_report.json`. Configure the example's model-loading paths to these ZUF filenames. INT8 embedding and subnormals off are already the defaults; the command states them explicitly for clarity. The embedding option applies to the text token embedding, while the vision patch projection keeps its existing INT16/FP32 format.

`--verify-known` is **optional**. It only compares the generated files with the saved reference hashes and does not change the generated data. `test_generate_zuf.py` is also optional; neither is required for normal model generation.

## PC simulation

After activating the same Python environment, run this command from `SW/apps/llm/models`.

```sh
python generate_zuf.py --target sim_pc --out-dir generated_pc --verify-known
```

The [PC chatbot](../../../sim_pc/vlm/README.md) loads `generated_pc/VISION_SIM_PC.ZUF` and `generated_pc/TEXT_SIM_PC.ZUF`. Use a separate directory for each target so the two build reports stay independent. The default `--target zta` keeps the FPGA filenames and packed binary format.

| Target | Matrix values | FP16 scales | `vision.linear.layout` | `zta.weight_layout` |
|---|---|---|---|---|
| `zta` | 8-wide PCORE packing | [input/32, output] | 1 | [1,8,8,32] |
| `sim_pc` | Row-major [output, input] | [output, input/32] | 0 | [0,1,1,32] |

The layout marker records layout ID, vector width, lane group and quantization block size. The PC skips the hardware permutation for the 73 vision matrices, 210 decoder matrices and the output projection. Both targets keep adjacent INT4 nibbles paired, preserve the RoPE row permutation described below, and use the same patch projection and token embedding layouts. No weights are reordered during PC model loading.

## Checkpoint download or local input

Without `--checkpoint`, the script downloads this fixed checkpoint using `huggingface_hub`:

- Model: [HuggingFaceTB/SmolVLM2-256M-Video-Instruct](https://huggingface.co/HuggingFaceTB/SmolVLM2-256M-Video-Instruct/tree/067788b187b95ebe7b2e040b3e4299e342e5b8fd)
- Revision: `067788b187b95ebe7b2e040b3e4299e342e5b8fd`
- Original `model.safetensors`: 1,025,998,224 bytes.

To use an existing download, put its safetensors and JSON files together:

```sh
python generate_zuf.py --checkpoint /path/to/checkpoint --out-dir generated --embedding INT8 --fp16-subnormals off
```

On Windows, for example:

```bat
python generate_zuf.py --checkpoint "C:\models\SmolVLM2-256M" --out-dir generated --embedding INT8 --fp16-subnormals off
```

Required JSON files are `config.json`, `tokenizer.json`, `tokenizer_config.json`, `preprocessor_config.json`, and `chat_template.json`. Safetensors may be a single file or shards; F32, F16, and BF16 source tensors are accepted. No PyTorch, Transformers, or GGUF conversion is required. This exporter supports the 8-wide FPGA and row-major PC layouts for this model.

The output directory receives the two ZUFs and `build_report.json`, which records input hashes, dependency versions, output hashes, subnormal counts, and quantization statistics. Existing outputs are rejected; use a new directory for each build. Files are staged and validated before being moved to their final names.

## Options

| Option | Default | Meaning |
|---|---|---|
| `--target zta` | Yes | Pack values and scales for the FPGA |
| `--target sim_pc` | No | Preserve row-major values and scales for the reference kernels |
| `--embedding INT8` | Yes | Row-major signed INT8 token embeddings with one FLOAT16 scale per 32 weights |
| `--embedding FLOAT16` | No | Row-major FLOAT16 token embedding table |
| `--fp16-subnormals off` | Yes | Flush FLOAT16 subnormals to positive zero |
| `--fp16-subnormals on` | No | Retain FLOAT16 subnormals |
| `--verify-known` | No | Check both default SHA-256 hashes for the selected target |
| `--reference-vision FILE` | None | Additionally compare every record and the complete file with a supplied reference |
| `--reference-text FILE` | None | Same comparison for text |

Examples:

```sh
# FLOAT16 embedding, subnormals still off:
python generate_zuf.py --checkpoint checkpoint --out-dir float16 --embedding FLOAT16

# Preserve subnormals, keep INT8 embedding:
python generate_zuf.py --checkpoint checkpoint --out-dir gradual --fp16-subnormals on

# Compare against your own saved copies:
python generate_zuf.py --checkpoint checkpoint --out-dir checked --verify-known --reference-vision old/VISION_ZTA_Z.ZUF --reference-text old/SMOLVLM2_TEXT_ZTA.ZUF
```

`--verify-known` is only valid with INT8 embedding and subnormals off, because other settings intentionally change the files. A failed reference comparison writes diagnostic details but does not publish the staged model files.

The target selects the text filename, `TEXT_ZTA.ZUF` or `TEXT_SIM_PC.ZUF`. Match the runtime's `LLM_TOKEN_EMBEDDING_INT8` setting: `1` for INT8, `0` for FLOAT16. Configure the model-loading path to the generated filename; an older demo may select a differently named file for FLOAT16.

## Generation procedure and math

1. Read the checkpoint tensors and tokenizer. Check the model dimensions, RMS epsilon, RoPE base, vision activation, and image normalization.
2. Quantize vision matrices, the patch projection, text matrices, and the selected token embedding format using the same numerical rules as the earlier exporters.
3. Permute text Q/K output rows from Hugging Face's split-half RoPE convention to the adjacent-pair convention used by the decoder.
4. Apply matrix packing only for `--target zta`. Token embeddings and the patch projection retain their own row-major layouts.
5. Write aligned ZUF records, audit the written data, and optionally compare the complete files against known references.

For a matrix `W[r,c]`, `r` is the output row and `c` is the input column. A quantization group `g` covers columns `32*g` through `32*g+31` within one row. The reconstructed weight is:

```text
Wapprox[r,c] = q[r,c] * s[r,g]
```

| Weights | Stored representation |
|---|---|
| Vision attention/MLP and connector: 73 matrices | INT8 + IEEE FLOAT16 scales, block 32, selected layout |
| Vision patch projection | INT16 + FP32 scale per output channel, row-major; original FP32 patch tensor also retained |
| Text decoder: 210 matrices | INT4 + IEEE FLOAT16 scales, block 32, selected layout |
| Text output/logits matrix | INT8 + IEEE FLOAT16 scales, block 32, selected layout |
| Token embedding, default | INT8 + IEEE FLOAT16 scales, block 32, row-major |
| Token embedding, optional | FLOAT16, row-major |
| Norm weights, vision biases, position embedding | FP32 |

**Vision matrices and INT8 token embeddings.** For each group:

```text
a  = max(abs(W[r,32*g+k])) for k = 0..31
s0 = float16RNE(a / 127)
q  = clip(roundAway(W / s0), -127, 127)
```

Here, `float16RNE` means FLOAT16 round-to-nearest-even, and `s0` is decoded before division. `roundAway` rounds halfway values away from zero. The historical implementation uses FP32 division and `floor(abs(z)+0.5)` for integer rounding. All-zero groups remain zero. FTZ is applied to the encoded scale afterward. Vision integer bytes are retained when a scale is flushed, matching the saved file; their reconstructed values become zero. For INT8 embeddings, the associated integers are also set to zero because the latest LLM loader explicitly requires `scale==0` to imply `q==0`.

**Text matrices.** Use `Q=7` for decoder INT4 and `Q=127` for the output matrix. For each group, try these two scale candidates:

```text
s1 = a / Q
s2 = 0.9 * a / Q
```

Choose the candidate with the smaller FP32 sum of squared reconstruction errors; ties keep the first candidate. Quantize using the selected FP32 scale, then encode that scale with the historical `F2FP16` rule. INT4 stores consecutive signed two's-complement values with the first in the low nibble. This follows the earlier exporter derived from `GGUF::quantize()` in `SW/apps/llm/gguf/gguf.cpp`.

**Patch projection.** Flatten each `[3,16,16]` output-channel kernel to 768 values. For each nonzero output row `r`:

```text
a[r]   = max(abs(W[r,c])) for c = 0..767
t[r]   = max(FP32(a[r] / 21845), smallest positive normal FP32)
q[r,c] = clip(roundAway(FP64(W[r,c]) / FP64(t[r])), -21845, 21845)
s[r]   = FP32(t[r] / 127)
```

`t[r]` is the weight scale before input normalization, and `s[r]` is the stored FP32 scale. The division by 127 incorporates the input normalization expected by the projection kernel. Zero rows use zero weights and scale. This is the projection kernel's format, not generic block-32 INT16 quantization. Patch bias and position weights remain separate; the runtime performs its existing position/bias handling.

**Target layout.** Weight reorder follows the byte-axis mapping in `GGUF::quantize()`, with `VECTOR_WIDTH=8`, `LLM_GS=8`, and group size 32:

```python
# D output rows, N input columns. Q4 nibble pairs are already packed.
shape = (D//8, 8, N//32, 2, 4 if INT4 else 8, 2)
target_bytes = row_major_bytes.reshape(shape).transpose(3,2,0,4,1,5)
target_scales = row_major_scales.reshape(D,N//32).T
```

For `--target sim_pc`, the generator writes `row_major_bytes` and `row_major_scales` directly.

## FLOAT16 subnormals

IEEE FLOAT16's smallest positive normal value is `2^-14 = 0.00006103515625`. Subnormals have magnitude between `2^-24` and `1023*2^-24`: their exponent field is zero and their mantissa is nonzero. The option affects FLOAT16 values only; FP32 and BF16 are not flushed.

Because your target does not support FLOAT16 subnormals, leave the option **off**. A flushed scale makes the entire 32-weight block reconstruct as zero. A flushed FLOAT16 embedding element becomes zero individually. Turning the option on changes the file data; it does not add subnormal support to the FPU.

For exact compatibility, text scales and FLOAT16 embeddings preserve the old `SW/base/util.h::F2FP16` rounding of normal values. Its off mode also flushes source magnitudes below `2^-14` before rounding; this differs from IEEE rounding at the immediate normal/subnormal boundary. On mode extends this underflow range using IEEE gradual underflow while retaining the historical normal-value conversion. Vision and INT8-embedding scales use IEEE round-to-nearest-even first, then inspect the encoded half bits for FTZ. Replacing either historical conversion with a single generic converter would change the files.

Full checkpoint tests produced:

| Embedding | Subnormals | Vision subnormal values | Text subnormal values |
|---|---|---:|---:|
| INT8 | off | 0 | 0 |
| INT8 | on | 164 | 0 |
| FLOAT16 | off | 0 | 0 |
| FLOAT16 | on | 164 | 12,436 |

Thus the default flushes **164 vision scale values**. The saved INT8 text model needs no flushing. FLOAT16 embedding increases the text file size to **147,710,465 bytes**.

## ZUF format references

The container follows your `SW/apps/llm/gguf/zuf.cpp` and `zuf.h`. The matrix layout/quantization is a separate contract implemented by the model loaders and kernels.

| File structure | C++ reference |
|---|---|
| 44-byte header: `ZTACHIP!`, length, version, reserved bytes | `ZUF_HEADER` in `zuf.h`; `ZUF::Create()` / `CreateComplete()` |
| Record type, record byte length, NUL-terminated key, item count, alignment gap, payload | `ZUF::writeConfig()` |
| Every payload starts at an absolute file offset divisible by 16 | `BYTE_ALIGNMENT` and gap calculation in `writeConfig()` |
| Record lookup and type interpretation | `ZUF::findKey()` and `ReadItem*` / `ReadArray*` |
| Single zero byte terminates the records | `ZUF::CreateComplete()` |

The file length is big-endian. Record lengths, counts, and numeric payloads are little-endian, matching the PC/RISC-V builds. Preserve the unusual version field: `ver` is **uint32_t[4]**, not four bytes. Version 1 is encoded as four little-endian integers `[0,0,0,1]`, occupying 16 bytes. The header's final 16 bytes are reserved zeros.

Each record is `type:u8`, `length:u32`, `key:NUL string`, `count:u32`, `gap_tag:u8`, zero padding, then payload. `length` includes the complete record; `gap_tag=64+padding_bytes`, where padding is 0..15 bytes. Strings are NUL-terminated UTF-8. Types are UINT32=1, FP32=2, BF16=3, string=4, bytes=5, FLOAT16=6. INT16 patch values are little-endian signed 16-bit integers inside a type-5 byte record; its count is the number of bytes. Duplicate keys are forbidden because the C++ reader returns the first matching key.

## Verification

Run the small numeric and packing tests:

```sh
python -m unittest -v test_generate_zuf.py
```

Eight tests cover FLOAT16 boundaries and signs, zero-scale embeddings, FTZ across quantization chunks, INT4 nibble order, independent scalar target-address mapping, patch scaling, and binary framing. All four embedding/subnormal combinations were also built from the real checkpoint and audited. The actual supplied `zuf.cpp` opened both default outputs successfully. A small file written by that C++ writer was byte-identical to the Python writer's equivalent file.

`verification_report.json` includes the exact reference hashes, comparison results, input hashes, option-test results, and the tested source hashes. `check_zuf.cpp` is the optional C++ writer/reader check; compile it with your current ZUF source and headers using the `__WIN32__` PC loading branch. It accepts vision ZUF, INT8 text ZUF, and a path for its small output fixture.

Expected default SHA-256:

```text
VISION_ZTA_Z.ZUF
4db3efdb5718723a9892661557a77899a36d8268f767b2c13586032523cda66c

TEXT_ZTA.ZUF
e1f83c78d6ea15be695d6ca4af1de8f10d7f127a1ae6fbb40b96df185c5b1d44
```
