#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Migrate a previous SmolVLM2-256M text or vision file without quantization."""
import argparse
from pathlib import Path
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[4] / 'tools' / 'zuf'))
import zuf


def component(data, entries):
    """Recognize the supported legacy schema from its contents, never its path."""
    if any(k in entries for k in zuf.IDENTITY):
        raise ValueError('This model is already named. No changes made.')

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


def upgrade(source, destination):
    """Re-emit typed records in order. Compare every output payload with its source."""
    original = Path(source).read_bytes()
    entries = zuf.index_zuf(original, allow_legacy=True)
    part = component(original, entries)
    with zuf.ZUF(destination, 'SmolVLM2', part) as z:
        for key, e in entries.items():
            raw = e.payload(original)
            z.item(e.kind, key, e.count, bytes(raw) if e.kind == zuf.STRING else raw)
    data, actual = zuf.read(destination, 'SmolVLM2', part)
    for key, old in entries.items():
        new = actual[key]
        if ((new.kind, new.count) != (old.kind, old.count) or
                new.payload(data) != old.payload(original)):
            raise ValueError('Payload verification failed for ' + key)
    print(f'SmolVLM2/{part}  {len(entries)} original records verified  {destination}')


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('source', type=Path)
    p.add_argument('destination', type=Path)
    args = p.parse_args()
    try:
        upgrade(args.source, args.destination)
    except (ValueError, OSError) as exc:
        p.error(str(exc))
