# SmolVLM2 ZUF generator

`generate_zuf.py` converts the pinned SmolVLM2-256M checkpoint to one
`SmolVLM2/vlm` container per layout using the [shared ZUF module](../../../../tools/zuf/README.md).
Each file contains the text decoder, tokenizer, vision encoder and projector.
Use the uppercase ID `SMOLVLM2` for both graph nodes. They share a single
in-memory copy. The [Makefile](../../smolVLM2/Makefile) documents the options.

| Platform | File | Matrix layout |
| --- | --- | --- |
| FPGA | `SMOLVLM2.ZUF` | Packed for PCORE |
| PC simulator | `SMOLVLM2_PC.ZUF` | Row-major |

## Build the models

The [installer](../../../../install-toolchain.sh) prepares the converter. To generate both layouts, select **smolVLM2** in **ZTA Control → Model** and click **Generate**, or run the following from the repository root.

```sh
cd SW/models/smolVLM2
make
```

| Command in this directory | Result |
| --- | --- |
| `make` | Both layouts in `generated/` |
| `make TARGET=fpga` | Only the packed file for Gen1 |
| `make TARGET=pc-sim` | Only the row-major file for the PC simulator |

From the repository root, `make MODEL=smolVLM2` has the same defaults.
Use `make MODEL=all` to also build the [YOLOv10n detector](../cnn/README.md).

The first build downloads the pinned snapshot. Default builds verify both components
against the saved hashes before publishing them. Look for `smolvlm2-fpga-report.json`
and `smolvlm2-pc-sim-report.json` beside the weights. A failed comparison writes
a separate `smolvlm2-<target>-failed.json` and preserves the previous file and
its success report. Only the ZUF files need to be deployed.

Use `PYTHON=python3.10` to choose an interpreter and `CHECKPOINT=/path/to/checkpoint`
for an existing snapshot. `OUT_DIR` names the final folder. For example, run
the following in the model directory to keep experimental weights separate.

```sh
make TARGET=pc-sim EMBEDDING=FLOAT16 OUT_DIR=generated/experiment
```

The default firmware expects INT8 token embeddings. Match the compile-time
setting described in [Options](#options) before using a different format.
The [Makefile](../../smolVLM2/Makefile) documents all overrides and when automatic hash
verification applies. The rest of this document covers direct Python use.
Run those commands from `SW/models/tools/vlm/`.

## Upgrade earlier files

With Python 3.10 or newer, migrate an existing **layout-marked** pair without
downloading a checkpoint or installing ML packages. Put the previous files
under `old/`. You can combine the original release or previously named files.

```sh
python3 upgrade_zuf.py --text old/TEXT_ZTA.ZUF --vision old/VISION_ZTA_Z.ZUF
python3 upgrade_zuf.py --text old/TEXT_SIM_PC.ZUF --vision old/VISION_SIM_PC.ZUF
python3 ../../../../tools/zuf/zuf.py ../../smolVLM2/generated/SMOLVLM2.ZUF --expect SmolVLM2 vlm
```

Run the command for each available pair. Use `--out-dir` to select a fresh
destination if you already have a combined file. Both components must come
from the same checkpoint and layout. The converter verifies the schema,
deduplicates the layout tag and compares every tensor after writing.

## Install the Python environment for manual conversion

Use 64-bit Python 3.12 or another supported Python 3.10+ installation with compatible dependency wheels. Keep the repository layout so `generate_zuf.py` can import the shared writer.

### Windows (Command Prompt)

1. If Python 3.12 is not already installed, install the **Python install manager** from [python.org/downloads](https://www.python.org/downloads/). Open a new Command Prompt and install the runtime:

   ```bat
   pymanager install 3.12
   ```

2. Open Command Prompt in `SW/models/tools/vlm`. Check Python, create a virtual environment, activate it, and install the dependencies:

   ```bat
   py -3.12 --version
   py -3.12 -m venv .venv
   .venv\Scripts\activate.bat
   python -m pip install --upgrade pip
   python -m pip install -r requirements.txt
   ```

3. Run the recommended command in the section on example settings from this same terminal. When opening a new Command Prompt later, return to the generator folder and run `.venv\Scripts\activate.bat` again. You do not need to reinstall the packages each time.

These activation commands are for **Command Prompt (`cmd.exe`)**. Python's [Windows installation instructions](https://docs.python.org/3/using/windows.html) describe the install manager.

### Linux (bash)

For manual conversion, use the environment prepared by the installer. From the repository root, run

```sh
source build/vlm-py$(python3 -c 'import sys; print("%d.%d" % sys.version_info[:2])')/bin/activate
cd SW/models/tools/vlm
```

The standard Make commands select this environment automatically.

## Recommended options for the ztachip example

With the Python environment active, run:

```sh
python generate_zuf.py --embedding INT8 --fp16-subnormals off --verify-known
```

Use these settings for the ztachip VLM/LLM example:

| Setting | Reason |
|---|---|
| `--embedding INT8` | Store the text token embedding as INT8 with FLOAT16 scales; matches `LLM_TOKEN_EMBEDDING_INT8=1` in the example. |
| `--fp16-subnormals off` | Flush FLOAT16 subnormals to zero in both components because the target FPU does not support them. |
| `--verify-known` | Check the default packed layout and weight hashes. |

This produces `SMOLVLM2.ZUF` and `smolvlm2-fpga-report.json` in `SW/models/smolVLM2/generated/`. From the repository root, use `make -C SW/models tftp MODEL=smolVLM2 TFTP_DIR="/path/to/tftp"` to copy the FPGA file. The embedding option applies to the text token embedding. The vision patch projection keeps its INT16/FP32 format.

`--verify-known` also checks the identity and the original per-target hashes. The option does not modify any weights.

## PC simulation

After activating the same Python environment, run this command from `SW/models/tools/vlm`.

```sh
python generate_zuf.py --target sim_pc --verify-known
```

The [PC simulator](../../../sim_pc/README.md) loads `SMOLVLM2_PC.ZUF` from `SW/models/smolVLM2/generated/`. To use an existing file in another directory, set `ZTA_MODELS` to the absolute path of that directory. The default `--target zta` keeps the FPGA filename and packed binary format.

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
python generate_zuf.py --checkpoint /path/to/checkpoint --embedding INT8 --fp16-subnormals off
```

On Windows, for example:

```bat
python generate_zuf.py --checkpoint "C:\models\SmolVLM2-256M" --embedding INT8 --fp16-subnormals off
```

Required JSON files are `config.json`, `tokenizer.json`, `tokenizer_config.json`, `preprocessor_config.json`, and `chat_template.json`. Safetensors may be a single file or shards; F32, F16, and BF16 source tensors are accepted. No PyTorch, Transformers, or GGUF conversion is required. This exporter supports the 8-wide FPGA and row-major PC layouts for this model.

The output directory receives one ZUF and a target-specific report with input hashes, dependency versions, output hashes, subnormal counts and quantization statistics. Direct Python runs reject existing outputs by default. Choose a new output directory or use `--replace` to refresh the verified model. The exporter validates both components before replacing the selected layout.

## Options

| Option | Default | Meaning |
|---|---|---|
| `--checkpoint DIR` | Hugging Face cache | Use a local pinned checkpoint instead of downloading it |
| `--out-dir DIR` | `SW/models/smolVLM2/generated/` | Final directory for outputs and per-target reports |
| `--replace` | No | Refresh both outputs after successful validation. Make enables this option |
| `--target zta` | Yes | Pack values and scales for the FPGA |
| `--target sim_pc` | No | Preserve row-major values and scales for the reference kernels |
| `--embedding INT8` | Yes | Row-major signed INT8 token embeddings with one FLOAT16 scale per 32 weights |
| `--embedding FLOAT16` | No | Row-major FLOAT16 token embedding table |
| `--fp16-subnormals off` | Yes | Flush FLOAT16 subnormals to positive zero |
| `--fp16-subnormals on` | No | Retain FLOAT16 subnormals |
| `--verify-known` | No | Check both original record digests and the mandatory identity for the selected target |
| `--reference-vision FILE` | None | Compare a named file byte for byte or verify the original records against an unnamed reference |
| `--reference-text FILE` | None | Same comparison for text |

Examples:

```sh
# FLOAT16 embedding with subnormals off
python generate_zuf.py --checkpoint checkpoint --out-dir float16 --embedding FLOAT16

# Preserve subnormals with INT8 embedding
python generate_zuf.py --checkpoint checkpoint --out-dir gradual --fp16-subnormals on

# Compare with saved copies
python generate_zuf.py --checkpoint checkpoint --out-dir checked --verify-known --reference-vision old/VISION_ZTA_Z.ZUF --reference-text old/SMOLVLM2_TEXT_ZTA.ZUF
```

`--verify-known` is only valid with INT8 embedding and subnormals off, because other settings intentionally change the files. A failed reference comparison writes diagnostic details and leaves the previous model files intact.

Match `LLM_TOKEN_EMBEDDING_INT8` in the runtime to the export. Set it to `1` for INT8 or `0` for FLOAT16. Both use the same model ID and platform filename.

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

Thus the default flushes **164 vision scale values**. The saved INT8 text model needs no flushing. FLOAT16 embedding increases the intermediate text export to **147,710,561 bytes**.

## Verification

For the default settings, `--verify-known` checks model identity and
reconstructs the original record digest without the new naming records.
Each platform report stores the current whole-file SHA-256 separately.
Use `--reference-text` and `--reference-vision` to compare local exports.
An unnamed reference can match every original record even though the
complete files differ. The new application requires both identity records.

```sh
python3 -m unittest -v test_generate_zuf.py
python3 -m unittest discover -s ../../../../tools/zuf -v
```

The numeric fixtures exercise FTZ, Q4 nibble order, packed and row-major
matrices, and component checking. The shared tests also compare the C++
and Python writers when a host C++ compiler is available.

See [the C++ reader](../../../base/zuf.cpp), [the common file contract](../../../../tools/zuf/README.md)
and [the deployment guide](../../../../Documentation/visionai_programmer_guide.md#45-install-and-verify-models).
