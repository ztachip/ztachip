#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Combine existing text and vision exports into one SmolVLM2 model without requantizing."""
import argparse
from contextlib import ExitStack
import mmap
from pathlib import Path
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[4] / 'tools' / 'zuf'))
import zuf


def component(data, entries):
    """Recognize the supported legacy schema from its contents, never its path."""

    def u32s(key):
        e = entries.get(key)
        if not e or e.kind != zuf.U32:
            raise ValueError('Missing or invalid SmolVLM2 key ' + key)
        return struct.unpack('<%dI' % e.count, e.payload(data))

    layout = u32s('zta.weight_layout')
    if layout not in ((0,1,1,32), (1,8,8,32)):
        raise ValueError('Unsupported weight layout')
    if 'vision.schema' in entries and 'llama.embedding_length' not in entries:
        if (u32s('vision.schema') == (2,) and
                u32s('vision.config') == (512,16,768,3072,12,12,4,576,49190,49279) and
                u32s('vision.linear.layout') == layout[:1] and
                'embeddings.patch_embedding.weight.q' in entries and 'vision.prompt' in entries):
            return 'vision'
    elif ('vision.schema' not in entries and u32s('llama.embedding_length') == (576,) and
          u32s('llama.block_count') == (30,) and u32s('llama.vocab_size') == (49280,) and
          u32s('smolvlm.image_token_id') == (49190,) and
          all(k in entries for k in ('tokenizer.tokens', 'tokenizer.merges', 'blk.29.attn_q.weight.q'))):
        return 'text'
    raise ValueError('Expected the SmolVLM2-256M text decoder or vision encoder')


def combine(vision, text, directory):
    """Keep all typed tensors and a single layout marker. No nested containers."""
    # Map the two inputs and the result. Reading all three into bytes would
    # require an extra 432 MiB of host RAM when checking the default model.
    with ExitStack() as stack:
        def view(path):
            f = stack.enter_context(Path(path).open('rb'))
            return stack.enter_context(mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ))

        return merge(view(vision), view(text), directory, view)


def merge(vision, text, directory, view):
    parts = []
    for data, expected in ((vision, 'vision'), (text, 'text')):
        index = zuf.index_zuf(data, allow_legacy=True)
        if ('model.name' in index and zuf.identity(data, index) != ('SmolVLM2', expected)
                or component(data, index) != expected):
            raise ValueError(f'Expected the SmolVLM2 {expected} component')
        parts.append((data, index))
    layouts = [bytes(index['zta.weight_layout'].payload(data)) for data, index in parts]
    if layouts[0] != layouts[1]:
        raise ValueError('Both components must have the same weight layout')
    output = directory / ('SMOLVLM2.ZUF' if layouts[0][0] else 'SMOLVLM2_PC.ZUF')
    directory.mkdir(parents=True, exist_ok=True)
    with zuf.ZUF(output, 'SmolVLM2', 'vlm') as z:
        for data, index in parts:
            for key, entry in index.items():
                if key in zuf.IDENTITY or (key == 'zta.weight_layout' and key in z.keys):
                    continue
                with entry.payload(data) as raw:
                    z.item(entry.kind, key, entry.count, bytes(raw) if entry.kind == zuf.STRING else raw)

    # New offsets and padding can differ. Check every original tensor byte.
    merged = view(output)
    entries = zuf.index_zuf(merged)
    if zuf.identity(merged, entries) != ('SmolVLM2', 'vlm'):
        raise ValueError('Unexpected merged model identity')
    for data, index in parts:
        for key, old in index.items():
            if key in zuf.IDENTITY:
                continue
            new = entries[key]
            if ((new.kind, new.count) != (old.kind, old.count) or
                    new.payload(merged) != old.payload(data)):
                raise ValueError('Payload verification failed for ' + key)
    return output


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--vision', required=True, type=Path)
    p.add_argument('--text', required=True, type=Path)
    p.add_argument('--out-dir', type=Path, default=Path(__file__).resolve().parents[2]/'smolVLM2'/'generated')
    args = p.parse_args()
    try:
        print('Verified', combine(args.vision, args.text, args.out_dir))
    except (ValueError, OSError) as exc:
        p.error(str(exc))
