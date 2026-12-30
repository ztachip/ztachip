#!/usr/bin/env python3
"""Build the tested SmolVLM2-256M vision and text ZUF from original safetensors.

Defaults: INT8 token embedding, FLOAT16 subnormals off, 8-wide ZTA layout.
Use --target sim_pc for row-major reference kernels.
See README.md for commands, quantization formulas, and zuf.cpp format references.
No PyTorch or Transformers required. The pinned checkpoint is about 1 GB.
"""
import argparse
import sys
import hashlib
import importlib.metadata
import json
import math
import os
from pathlib import Path
import struct
import tempfile
from types import SimpleNamespace

# requirements.txt selects the NumPy wheel for the interpreter running pip.
# Show that same interpreter in the recovery command, even inside a venv.
if __name__ == '__main__' and sys.version_info < (3, 10):
    raise SystemExit(f'Python 3.10 or newer is required. Found {sys.version.split()[0]}.')
try:
    import numpy as np
except ModuleNotFoundError as exc:
    if __name__ != '__main__' or exc.name != 'numpy':
        raise
    requirements = Path(__file__).resolve().with_name('requirements.txt')
    raise SystemExit(f'NumPy is missing from Python {sys.version.split()[0]}. Run\n'
                     f'"{sys.executable}" -m pip install -r "{requirements}"') from None

# This script owns the SmolVLM2 quantization and tensor naming rules.
# The same ZUF record codec is used by the independent YOLO converter.
sys.path.insert(0, str(Path(__file__).resolve().parents[4] / 'tools' / 'zuf'))
import zuf
from zuf import index_zuf
from upgrade_zuf import combine

MODEL = "HuggingFaceTB/SmolVLM2-256M-Video-Instruct"
REVISION = "067788b187b95ebe7b2e040b3e4299e342e5b8fd"
CONFIG = (512,16,768,3072,12,12,4,576)
BLOCK = 32
PATCH = "embeddings.patch_embedding.weight"
PATCH_WIDTH = 768
PATCH_LIMIT = 21845
MARKER = "zta.weight_layout"
PATCH_META = {"vision.patch.format":1, "vision.patch.layout":0,
              "vision.patch.weight_limit":21845, "vision.patch.input_divisor":127,
              "vision.patch.scale_format":32}
KNOWN = {
    "VISION_ZTA_Z.ZUF": "4db3efdb5718723a9892661557a77899a36d8268f767b2c13586032523cda66c",
    "TEXT_ZTA.ZUF": "e1f83c78d6ea15be695d6ca4af1de8f10d7f127a1ae6fbb40b96df185c5b1d44",
}

# Same pinned checkpoint and quantization, with the matrix packing disabled.
KNOWN_SIM_PC = {
    "VISION_SIM_PC.ZUF": "695e73b68cf1626bc05343ce7022f6d9e74d29138b4dcff607478147bd9a5e30",
    "TEXT_SIM_PC.ZUF": "096ef6afe126cfa7dde658151cf322e8dd3201b59f7b8e9780838436d3aff399",
}

def check(ok, message):
    if not ok:
        raise ValueError(message)

def shapes():
    expected = {'embeddings.patch_embedding.weight': (768,3,16,16),
                'embeddings.patch_embedding.bias': (768,),
                'embeddings.position_embedding.weight': (1024,768),
                'post_layernorm.weight': (768,), 'post_layernorm.bias': (768,),
                'connector.weight': (576,12288)}
    linear = {'connector.weight'}
    for i in range(12):
        p = 'encoder.layers.%d.' % i
        for n in ('layer_norm1','layer_norm2'):
            for suffix in ('weight','bias'): expected[p+n+'.'+suffix] = (768,)
        for n, dims in [('self_attn.'+x,(768,768)) for x in ('q_proj','k_proj','v_proj','out_proj')] + [('mlp.fc1',(3072,768)),('mlp.fc2',(768,3072))]:
            expected[p+n+'.weight'] = dims
            expected[p+n+'.bias'] = (dims[0],)
            linear.add(p+n+'.weight')
    return expected, linear

def exact(f,n):
    b=f.read(n); check(len(b)==n,'Truncated input'); return b

def from_checkpoint(path,metadata):
    from tokenizers import Tokenizer
    from jinja2 import Environment, StrictUndefined
    c=json.loads((metadata/'config.json').read_text(encoding='utf-8'));v=c['vision_config'];t=c['text_config']
    # Defaults from SmolVLMVisionConfig; omitted in this checkpoint's JSON.
    for key,value in [('intermediate_size',3072),('num_hidden_layers',12),('layer_norm_eps',1e-6)]:
        v.setdefault(key,value)
    tc=json.loads((metadata/'tokenizer_config.json').read_text(encoding='utf-8'))
    cfg=(v['image_size'],v['patch_size'],v['hidden_size'],v['intermediate_size'],v['num_attention_heads'],v['num_hidden_layers'],c['scale_factor'],t['hidden_size'])
    check(cfg==CONFIG,'Wrong model dimensions')
    check(c.get('model_type')=='smolvlm' and v.get('hidden_act','gelu_pytorch_tanh')=='gelu_pytorch_tanh'
          and v.get('num_channels',3)==3,'Unsupported vision architecture')
    pre=json.loads((metadata/'preprocessor_config.json').read_text(encoding='utf-8'))
    check(pre['image_mean']==[0.5]*3 and pre['image_std']==[0.5]*3,'Image normalization mismatch')
    tok=Tokenizer.from_file(str(metadata/'tokenizer.json'))
    eos=tc['eos_token'];eos=eos['content'] if isinstance(eos,dict) else eos
    eos_id=tok.token_to_id(eos);check(eos_id is not None,'Missing EOS token')
    cfg=cfg+(c['image_token_id'],eos_id,float(v['layer_norm_eps']))
    template=json.loads((metadata/'chat_template.json').read_text(encoding='utf-8'))['chat_template']
    prompt_text=Environment(undefined=StrictUndefined).from_string(template).render(
        messages=[{'role':'user','content':[{'type':'image'},{'type':'text','text':'What do you see?'}]}],add_generation_prompt=True)
    check(prompt_text.count('<image>')==1,'Unexpected chat template')
    # Official SmolVLM _prompt_single_image for do_image_splitting=False.
    prompt_text=prompt_text.replace('<image>','<fake_token_around_image><global-img>'+'<image>'*64+'<fake_token_around_image>')
    prompt=tok.encode(prompt_text,add_special_tokens=True).ids
    alphabet=list(range(33,127))+list(range(161,173))+list(range(174,256))
    codes=alphabet.copy();n=0
    for b in range(256):
        if b not in alphabet:alphabet.append(b);codes.append(256+n);n+=1
    inverse={chr(c):b for b,c in zip(alphabet,codes)}
    tokenizer_json=json.loads((metadata/'tokenizer.json').read_text(encoding='utf-8'))
    special={a['id'] for a in tokenizer_json['added_tokens'] if a['special']}
    pieces=[]
    for i in range(t['vocab_size']):
        token=tok.id_to_token(i)
        pieces.append(b'' if token is None or i in special else bytes(inverse[ch] for ch in token))
    tensors={}
    files=sorted(path.glob('*.safetensors')) if path.is_dir() else [path]
    for file in files:
        with file.open('rb') as f:
            n=struct.unpack('<Q',exact(f,8))[0];check(0<n<100000000,'Bad safetensors header')
            header=json.loads(exact(f,n))
        for key,info in header.items():
            if key.startswith('model.vision_model.'):name=key[len('model.vision_model.'):]
            elif key=='model.connector.modality_projection.proj.weight':name='connector.weight'
            else:continue
            check(name not in tensors,'Duplicate tensor '+name)
            dtype=info['dtype'];check(dtype in ('F32','F16','BF16'),'Unsupported dtype')
            a,b=info['data_offsets'];shape=tuple(info['shape']);itemsize=4 if dtype=='F32' else 2
            check(a>=0 and b-a==math.prod(shape)*itemsize and 8+n+b<=file.stat().st_size,'Invalid tensor offsets')
            x=np.memmap(file,mode='r',dtype={'F32':'<f4','F16':'<f2','BF16':'<u2'}[dtype],offset=8+n+a,shape=shape)
            if dtype=='BF16':x=(x.astype('<u4')<<16).view('<f4')
            elif dtype=='F16':x=x.astype('<f4')
            tensors[name]=x
    return cfg,prompt,pieces,tensors

class NumpyWeights:
    def __init__(self,directory):
        self.files={}
        for path in sorted(Path(directory).glob('*.safetensors')):
            with path.open('rb') as f:
                raw=f.read(8);check(len(raw)==8,'Truncated safetensors header')
                n=struct.unpack('<Q',raw)[0];check(0<n<100000000,'Invalid header size')
                raw=f.read(n);check(len(raw)==n,'Truncated header');header=json.loads(raw)
            for key,info in header.items():
                if key=='__metadata__':continue
                check(key not in self.files,'Duplicate tensor '+key);self.files[key]=(path,8+n,info)
        check(bool(self.files),'No safetensors files')
    def get(self,name):
        check(name in self.files,'Missing tensor '+name)
        path,base,info=self.files[name];kind=info['dtype'];a,b=info['data_offsets'];shape=info['shape']
        check(kind in ('F32','F16','BF16'),'Unsupported dtype')
        dtype={'F32':'<f4','F16':'<f2','BF16':'<u2'}[kind]
        check(a>=0 and b-a==math.prod(shape)*np.dtype(dtype).itemsize and base+b<=path.stat().st_size,'Invalid tensor bounds')
        x=np.memmap(path,dtype=dtype,mode='r',offset=base+a,shape=tuple(shape))
        if kind=='BF16':return (x.astype('<u4')<<16).view('<f4')
        return np.asarray(x,dtype='<f4')

class TokenizerAdapter:
    # Export needs token strings and merge pairs only; no tokenization is performed.
    def __init__(self,path):
        self.raw=json.loads(Path(path).read_text(encoding='utf-8'));check(self.raw['model']['type']=='BPE','Expected BPE')
        self.tokens={int(i):t for t,i in self.raw['model']['vocab'].items()}
        for t in self.raw.get('added_tokens',[]):self.tokens[int(t['id'])]=t['content']
        self.backend_tokenizer=self
    def convert_ids_to_tokens(self,i):return self.tokens.get(i)
    def to_str(self):return json.dumps(self.raw)

def flush_half(bits, subnormals):
    """Flush stored IEEE binary16 subnormals; never apply this to BF16/FP32."""
    bits = np.asarray(bits, dtype='<u2').copy()
    magnitude = bits & 0x7fff
    check(np.all(magnitude < 0x7c00), 'Nonfinite/overflowing FLOAT16 value')
    if not subnormals:
        bits[(magnitude > 0) & (magnitude < 0x400)] = 0
    return bits

def fp16_bits(x, subnormals=False):
    """Preserve historical F2FP16 rounding of normal values for reproducibility.

    Subnormals ON extends only the underflow range using IEEE binary16.
    OFF retains the original F2FP16 underflow behavior (positive zero).
    """
    bits = np.asarray(x, dtype="<f4").view("<u4")
    sign = (bits >> 16) & 0x8000
    exp = ((bits >> 23) & 255).astype(np.int32) - 127 + 15
    mant = (bits & 0x7fffff) >> 13
    round_up = ((bits >> 12) & 1) != 0
    mant = mant + (round_up & (mant != 0x3ff))
    result = sign | (exp.clip(0, 31).astype(np.uint32) << 10) | mant
    result = np.where(exp <= 0, 0, result)
    result = np.where(exp >= 31, sign | 0x7c00, result)
    if subnormals:
        # NumPy supplies gradual underflow, which the original F2FP16 lacks.
        small = np.abs(np.asarray(x, dtype='<f4')) < np.float32(2**-14)
        with np.errstate(over='ignore', under='ignore'):
            ieee = np.asarray(x, dtype='<f4').astype('<f2').view('<u2')
        result = np.where(small, ieee, result)
    return flush_half(result.astype('<u2'), subnormals)

def quantize_text(matrix, bits, subnormals=False):
    """Symmetric groups of 32; compare full scale and 90% scale, like gguf.cpp."""
    check(matrix.ndim == 2 and matrix.shape[1] % 32 == 0, "Bad matrix dimensions")
    limit = 7 if bits == 4 else 127
    groups = np.asarray(matrix, dtype=np.float32).reshape(-1, 32)
    scales_out, values_out = [], []
    # Chunking keeps temporary arrays small for the vocabulary projection.
    for start in range(0, len(groups), 16384):
        x = groups[start:start + 16384]
        base = np.max(np.abs(x), axis=1) / np.float32(limit)
        # A zero group must remain exactly zero, without division by zero.
        base = np.where(base == 0, np.float32(1), base)
        best_scale = base.copy()
        best_error = np.full(len(x), np.inf, dtype=np.float32)
        for factor in (1.0, 0.9):
            scale = base * np.float32(factor)
            v = x / scale[:, None]
            q = np.copysign(np.floor(np.abs(v) + np.float32(0.5)), v).clip(-limit, limit)
            error = np.sum((x - q * scale[:, None]) ** 2, axis=1, dtype=np.float32)
            better = error < best_error
            best_error[better] = error[better]
            best_scale[better] = scale[better]
        v = x / best_scale[:, None]
        q = np.copysign(np.floor(np.abs(v) + np.float32(0.5)), v).clip(-limit, limit).astype(np.int8)
        half = fp16_bits(best_scale, subnormals)
        check(np.all(np.isfinite(x)), "Nonfinite text weight")
        check(np.all((half & 0x7fff) < 0x7c00), "Weight scale overflows FP16")
        # The effective block is zero when the encoded scale is zero.
        q[(half & 0x7fff) == 0] = 0
        scales_out.append(half)
        if bits == 4:
            q = q.reshape(-1).view(np.uint8)
            values_out.append((q[0::2] & 15) | ((q[1::2] & 15) << 4))
        else:
            values_out.append(q.reshape(-1).view(np.uint8))
    return np.concatenate(values_out), np.concatenate(scales_out)

def quantize_q8(x,name,subnormals=False):
    x=np.asarray(x,dtype=np.float32);check(x.ndim==2 and x.shape[1]%32==0,'Invalid linear shape')
    check(np.all(np.isfinite(x)),'Nonfinite weights: '+name)
    groups=x.reshape(-1,32);q=np.empty(groups.shape,dtype=np.int8);bits=np.empty(len(groups),dtype='<u2')
    sse=energy=0.;maximum_error=0.;subnormal_count=0
    for start in range(0,len(groups),16384):
        a=groups[start:start+16384];maximum=np.max(np.abs(a),axis=1).astype(np.float64)
        ideal=maximum/127.
        with np.errstate(over='ignore',under='ignore'):s=ideal.astype('<f2')
        b=s.view('<u2');sub=(b>0)&(b<1024)
        bad=(b>=0x7c00)
        if np.any(bad):
            j=int(np.flatnonzero(bad)[0]);index=start+j
            raise ValueError('%s row=%d block=%d scale=%.12g FP16=0x%04x: unsupported scale; export aborted, no flush/clamp.'%(name,index//(x.shape[1]//32),index%(x.shape[1]//32),ideal[j],b[j]))
        scale=s.astype(np.float32);div=np.where(scale==0,np.float32(1),scale)
        z=a/div[:,None];v=np.copysign(np.floor(np.abs(z)+np.float32(.5)),z).clip(-127,127).astype(np.int8)
        # Quantize with the original rounded scale, then apply FTZ. This
        # preserves historical vision integer bytes, including flushed blocks.
        encoded = flush_half(b, subnormals)
        if name == 'token_embd.weight':
            # The latest LLM loader requires q=0 whenever embedding scale=0.
            v[encoded == 0] = 0
        scale = encoded.view('<f2').astype(np.float32)
        q[start:start+len(a)]=v;bits[start:start+len(a)]=encoded
        err=v.astype(np.float64)*scale[:,None].astype(np.float64)-a.astype(np.float64)
        sse+=float(np.sum(err*err));energy+=float(np.sum(a.astype(np.float64)**2));maximum_error=max(maximum_error,float(np.max(np.abs(err))))
        subnormal_count+=int(np.count_nonzero(sub))
    return q.reshape(x.shape),bits,dict(name=name,weights=x.size,subnormal_scales=subnormal_count,squared_error=sse,squared_weight=energy,relative_rms=math.sqrt(sse/energy) if energy else 0.,max_abs_error=maximum_error)

def quantize_patch(weights):
    """Match the former ProjectPixels C++ conversion, including round() ties.

    Compute scales in FP32, divide weights by those scales in FP64, round
    halfway away from zero, and include the image normalization /127 in s.
    This is the projection kernel format, NOT the generic INT16 linear format.
    """
    weights = np.asarray(weights, dtype='<f4')
    check(weights.shape == (PATCH_WIDTH, PATCH_WIDTH), 'Wrong patch matrix shape')
    check(np.isfinite(weights).all(), 'Non-finite patch weights')
    maximum = np.max(np.abs(weights), axis=1)
    weight_scale = np.where(maximum == 0, np.float32(0),
                           np.maximum(maximum / np.float32(PATCH_LIMIT),
                                      np.float32(np.finfo(np.float32).tiny)))
    ratio = np.zeros(weights.shape, dtype=np.float64)
    np.divide(weights.astype(np.float64), weight_scale.astype(np.float64)[:, None],
              out=ratio, where=weight_scale[:, None] != 0)
    # Avoid floor(abs(x)+0.5), which can round a value just below a tie upward.
    magnitude = np.abs(ratio)
    integral = np.floor(magnitude)
    rounded = np.copysign(integral + (magnitude - integral >= 0.5), ratio)
    values = np.clip(rounded, -PATCH_LIMIT, PATCH_LIMIT).astype('<i2')
    scales = (weight_scale / np.float32(127)).astype('<f4')
    return values.tobytes(), scales.tobytes()

def packing_shape(output, input_, quant, vector_width, llm_gs):
    check(quant in (0,1), 'Only INT4 and INT8 stored matrices supported')
    check(input_ % BLOCK == 0 and output % vector_width == 0, 'Incompatible matrix dimensions')
    # Byte-level axes copied from GGUF::quantize(). Q4 nibble pairs stay together.
    return (output//vector_width, vector_width, input_//BLOCK,
            BLOCK//llm_gs//2, llm_gs//2 if quant == 0 else llm_gs, 2)

def reorder_values(raw, output, input_, quant, vector_width, llm_gs):
    shape = packing_shape(output,input_,quant,vector_width,llm_gs)
    return np.frombuffer(raw,dtype=np.uint8).reshape(shape).transpose(3,2,0,4,1,5).copy().tobytes()

def restore_values(raw, output, input_, quant, vector_width, llm_gs):
    shape = packing_shape(output,input_,quant,vector_width,llm_gs)
    target_shape = tuple(shape[i] for i in (3,2,0,4,1,5))
    return np.frombuffer(raw,dtype=np.uint8).reshape(target_shape).transpose(2,4,1,0,3,5).copy().tobytes()

def reorder_scales(raw, output, input_):
    return np.frombuffer(raw,dtype='<u2').reshape(output,input_//BLOCK).T.copy().tobytes()

def restore_scales(raw, output, input_):
    return np.frombuffer(raw,dtype='<u2').reshape(input_//BLOCK,output).T.copy().tobytes()

def sha256(path):
    h = hashlib.sha256()
    with open(path,'rb') as f:
        for block in iter(lambda:f.read(4*1024*1024),b''):
            h.update(block)
    return h.hexdigest()

class SmolWriter(zuf.ZUF):
    """Add SmolVLM2 matrix quantization to the common ZUF writer."""
    def __init__(self, path, component, subnormals=False, target='zta'):
        check(target in ('zta', 'sim_pc'), 'Unsupported target')
        super().__init__(path, 'SmolVLM2', component)
        self.reorder = target == 'zta'
        self.subnormals = subnormals

    def f32(self, name, data):
        data = np.asarray(data, dtype="<f4")
        self.item(2, name, data.size, data.tobytes())

    def fp16(self, name, data):
        data = np.asarray(data, dtype="<u2")
        self.item(6, name, data.size, data.tobytes())

    def matrix(self, name, data, bits):
        q, s = quantize_text(data, bits, self.subnormals)
        self.quantized_matrix(name, data.shape, bits, q, s)

    def quantized_matrix(self, name, shape, bits, q, scales):
        """Write Q4/Q8 values and FP16 scales for either decoder or vision.

        For shape [D,N], sim_pc stores D rows of N signed weights and D rows
        of N/32 scales. The FPGA consumes packed weights and [N/32,D] scales.
        """
        # Quantization already produced row-major values and block scales.
        # Q4 byte pairs and the model's RoPE row permutation apply to both targets.
        fmt = 0 if bits == 4 else 1
        values = q.tobytes()
        factors = scales.tobytes()
        if self.reorder:
            output, input_ = shape
            values = reorder_values(values, output, input_, fmt, 8, 8)
            factors = reorder_scales(factors, output, input_)
        self.u32(name + ".f", fmt)
        self.item(5, name + ".q", len(values), values)
        self.item(6, name + ".s", scales.size, factors)

    def marker(self):
        # [layout, vector width, lane group, block size]. Scalar rows use
        # unit widths. The 32-weight quantization groups stay the same.
        self.ints(MARKER, [1,8,8,BLOCK] if self.reorder else [0,1,1,BLOCK])

def interleave_qk(weight, heads):
    # HF RoPE uses split halves. Your forward() rotates adjacent pairs.
    # This is the same row permutation required by GGUF's Llama representation.
    output, input_dim = weight.shape
    check(output % (2 * heads) == 0, "Invalid Q/K head width")
    return weight.reshape(heads, 2, output // heads // 2, input_dim).transpose(0, 2, 1, 3).reshape(output, input_dim)

def export_text(w, cfg, processor, out, embedding_bits=8, subnormals=False, target='zta'):
    bits = 4
    c = cfg.text_config
    with SmolWriter(out, 'text', subnormals, target) as z:
        for key, value in {
            "llama.embedding_length": c.hidden_size,
            "llama.feed_forward_length": c.intermediate_size,
            "llama.block_count": c.num_hidden_layers,
            "llama.attention.head_count": c.num_attention_heads,
            "llama.attention.head_count_kv": c.num_key_value_heads,
            "llama.vocab_size": c.vocab_size,
            "llama.context_length": c.max_position_embeddings,
            "smolvlm.image_token_id": cfg.image_token_id,
        }.items():
            z.u32(key, int(value))
        z.f32("llama.rope.freq_base", [c.rope_theta])
        for i in range(c.num_hidden_layers):
            print("Export decoder layer", i, flush=True)
            prefix = f"model.text_model.layers.{i}."
            for src, dst in (("input_layernorm", "attn_norm"), ("post_attention_layernorm", "ffn_norm")):
                z.f32(f"blk.{i}.{dst}.weight", w.get(prefix + src + ".weight"))
            for src, dst in (("self_attn.q_proj", "attn_q"), ("self_attn.k_proj", "attn_k"),
                             ("self_attn.v_proj", "attn_v"), ("self_attn.o_proj", "attn_output"),
                             ("mlp.gate_proj", "ffn_gate"), ("mlp.up_proj", "ffn_up"),
                             ("mlp.down_proj", "ffn_down")):
                weight = w.get(prefix + src + ".weight")
                if dst in ("attn_q", "attn_k"):
                    weight = interleave_qk(weight, c.num_attention_heads if dst == "attn_q" else c.num_key_value_heads)
                z.matrix(f"blk.{i}.{dst}.weight", weight, bits)
        z.f32("output_norm.weight", w.get("model.text_model.norm.weight"))
        # Use VLM's actual lm_head, not the old SmolLM2 model's head.
        head = "lm_head.weight"
        if head not in w.files:
            check(cfg.tie_word_embeddings, "Missing non-tied language head")
            head = "model.text_model.embed_tokens.weight"
        z.matrix("output.weight", w.get(head), 8)
        embedding = w.get("model.text_model.embed_tokens.weight")
        check(tuple(embedding.shape) == (c.vocab_size, c.hidden_size), "Wrong embedding shape")
        embedding_stats = None
        if embedding_bits == 8:
            q, scales, embedding_stats = quantize_q8(embedding, "token_embd.weight", subnormals)
            z.u32("token_embd.weight.f", 1)
            z.u32("token_embd.weight.block", 32)
            z.u32("token_embd.weight.layout", 0)
            z.u32("token_embd.weight.scale_format", 16)
            z.item(5, "token_embd.weight.q", q.size, q.tobytes())
            z.fp16("token_embd.weight.s", scales)
        else:
            check(embedding_bits == 16, "Embedding bits must be 8 or 16")
            z.fp16("token_embd.weight", fp16_bits(embedding, subnormals))
        tok = processor.tokenizer
        tokens = [tok.convert_ids_to_tokens(i) or f"<unused_{i}>" for i in range(c.vocab_size)]
        tokenizer_json = json.loads(tok.backend_tokenizer.to_str())
        check(tokenizer_json["model"]["type"] == "BPE", "Expected BPE tokenizer")
        merges = []
        for pair in tokenizer_json["model"]["merges"]:
            if isinstance(pair, str):
                pair = pair.split(" ")
            check(len(pair) == 2, "Invalid BPE merge")
            merges.extend(pair)
        z.u32("tokenizer.maxlen", max(len(s.encode("utf-8")) for s in tokens))
        z.strings("tokenizer.tokens", tokens)
        z.strings("tokenizer.merges", merges)
        z.marker()
        return embedding_stats

def inspect_fp16(data, entries):
    """Inspect binary16 payloads by bits; do not interpret BF16 as FP16."""
    total, subnormals, scale_subnormals, affected = 0, 0, 0, []
    for name, e in entries.items():
        if e.kind != 6:  # ZUF_TYPE_FP16 only.
            continue
        bits = np.frombuffer(data[e.offset:e.offset+e.size], dtype='<u2')
        magnitude = bits & 0x7fff
        check(not np.any(magnitude >= 0x7c00), 'Non-finite FP16 payload: '+name)
        count = int(np.count_nonzero((magnitude > 0) & (magnitude < 0x0400)))
        total += e.count
        subnormals += count
        if name.endswith('.s'):
            scale_subnormals += count
        if count:
            affected.append(dict(tensor=name, values=e.count, subnormal_values=count))
    return dict(fp16_values=total, subnormal_values=subnormals,
                subnormal_scale_values=scale_subnormals, affected_tensors=affected)


def export_vision(out, checkpoint, subnormals=False, target='zta'):
    """Write the schema-2 vision model with the selected linear matrix layout.

    Retain the original prompt/piece records for exact reproducibility, even
    though GraphNodeVisionEncoder only needs the tensors and configuration.
    Keep the original FP32 patch record in its original position, then append
    the INT16 patch weights and per-output FP32 scales after the target marker.
    The earlier distributed file contains both forms; omitting FP32 changes it.
    """
    cfg, prompt, pieces, tensors = from_checkpoint(checkpoint, checkpoint)
    expected, linear = shapes()
    check(set(tensors) == set(expected), 'Missing/unexpected vision tensors')
    for name, shape in expected.items():
        check(tuple(tensors[name].shape) == shape, 'Wrong tensor shape: '+name)
        check(np.isfinite(tensors[name]).all(), 'Nonfinite tensor: '+name)
    check(prompt.count(cfg[8]) == 64, 'Wrong image token count')
    patch_q, patch_s = quantize_patch(tensors[PATCH].reshape(768,768))
    stats = []
    with SmolWriter(out, 'vision', subnormals, target) as z:
        z.u32('vision.schema', 2)
        z.ints('vision.config', cfg[:10])
        z.f32('vision.norm_eps', [cfg[10]])
        z.u32('vision.linear.block', 32)
        z.u32('vision.linear.layout', int(z.reorder))
        z.u32('vision.linear.scale_format', 16)
        z.ints('vision.prompt', prompt)
        offsets, blob = [0], bytearray()
        for piece in pieces:
            blob.extend(piece)
            offsets.append(len(blob))
        z.ints('vision.pieces.offsets', offsets)
        z.item(5, 'vision.pieces.bytes', len(blob), bytes(blob))
        for name in sorted(tensors):
            x = tensors[name]
            z.ints(name+'.shape', x.shape)
            if name in linear:
                q, scales, stat = quantize_q8(x, name, subnormals)
                stats.append(stat)
                z.quantized_matrix(name, x.shape, 8, q, scales)
            else:
                z.f32(name, x)
        z.marker()
        for name, value in PATCH_META.items():
            z.u32(name, value)
        z.item(5, PATCH+'.q', len(patch_q), patch_q)
        z.item(2, PATCH+'.s', 768, patch_s)
    return stats


def validate_file(path, subnormals, target='zta'):
    """Validate the actual written bytes, alignment, finite values and embedding."""
    data = path.read_bytes()
    entries = index_zuf(data)
    component = 'vision' if 'vision.schema' in entries else 'text'
    check(zuf.identity(data, entries) == ('SmolVLM2', component), 'Wrong SmolVLM2 identity')
    packed = target == 'zta'
    known = KNOWN if packed else KNOWN_SIM_PC
    marker = entries[MARKER]
    layout = (1,8,8,BLOCK) if packed else (0,1,1,BLOCK)
    check(marker.count == 4 and struct.unpack_from('<4I', data, marker.offset) == layout,
          'Wrong matrix layout for '+target)
    if 'vision.linear.layout' in entries:
        entry = entries['vision.linear.layout']
        check(struct.unpack_from('<I', data, entry.offset)[0] == int(packed),
              'Wrong vision layout for '+target)
    for name, e in entries.items():
        raw = data[e.offset:e.offset+e.size]
        if e.kind == 4:
            check(raw.endswith(b'\0') and raw.count(b'\0') == e.count,
                  'Invalid string record: '+name)
        elif e.kind == 2:
            check(np.isfinite(np.frombuffer(raw, dtype='<f4')).all(),
                  'Nonfinite FP32: '+name)
    audit = inspect_fp16(data, entries)
    check(subnormals or audit['subnormal_values'] == 0, 'FTZ validation failed')
    if 'token_embd.weight.q' in entries:
        q, s = entries['token_embd.weight.q'], entries['token_embd.weight.s']
        values = np.frombuffer(data[q.offset:q.offset+q.size], dtype=np.int8).reshape(-1,32)
        bits = np.frombuffer(data[s.offset:s.offset+s.size], dtype='<u2')
        check(len(values) == len(bits) and not np.any(values == -128), 'Invalid embedding INT8')
        check(not np.any(bits & 0x8000), 'Negative embedding scale')
        check(not np.any(values[bits == 0]), 'Nonzero embedding q with zero scale')
    legacy = legacy_digest(data, entries)
    return dict(model='SmolVLM2', component=component, file_bytes=len(data),
                records=len(entries), sha256=sha256(path), fp16_audit=audit,
                original_payload_sha256=legacy, matches_saved_default=(legacy == known.get(path.name)))


def legacy_digest(data, entries):
    """Compare the original pinned export without weakening its reference hash.

    The new name records necessarily change file length and the first record's
    gap. Serialize the original record headers into a hash, borrowing the actual
    output payloads. This needs no second checkpoint-sized buffer.
    """
    pieces = []
    pos = zuf.HEADER_SIZE
    for key, e in entries.items():
        if key in zuf.IDENTITY:
            continue
        rec = zuf.record_header(pos, e.kind, key, e.count, e.size)
        pieces.extend((rec, e.payload(data)))
        pos += len(rec) + e.size
    digest = hashlib.sha256(zuf.header(pos+1))
    for piece in pieces:
        digest.update(piece)
    digest.update(b'\0')
    return digest.hexdigest()


def compare_files(generated, reference):
    """Compare whole files AND every typed payload; distinguish layout from data."""
    a, b = generated.read_bytes(), reference.read_bytes()
    ae, be = index_zuf(a), index_zuf(b, allow_legacy=True)
    missing = sorted(be.keys()-ae.keys())
    extra = sorted(ae.keys()-be.keys())
    different = []
    for name in sorted(ae.keys() & be.keys()):
        x, y = ae[name], be[name]
        if ((x.kind,x.count) != (y.kind,y.count) or
            a[x.offset:x.offset+x.size] != b[y.offset:y.offset+y.size]):
            different.append(name)
    return dict(reference=str(reference), reference_bytes=len(b),
                reference_sha256=hashlib.sha256(b).hexdigest(),
                byte_identical=(a == b),
                matches_reference=(a == b or ('model.name' not in be and
                                    legacy_digest(a, ae) == hashlib.sha256(b).hexdigest())),
                metadata_and_tensors_identical=not(missing or extra or different),
                missing=missing, extra=extra, different=different)


def text_configuration(checkpoint):
    raw = json.loads((checkpoint/'config.json').read_text(encoding='utf-8'))
    t = raw['text_config']
    check(raw['model_type'] == 'smolvlm', 'Expected SmolVLM2')
    check(tuple(t[k] for k in ('hidden_size','intermediate_size','num_hidden_layers',
                              'num_attention_heads','num_key_value_heads','vocab_size')) ==
          (576,1536,30,9,3,49280), 'Unsupported text dimensions')
    check(t['rms_norm_eps'] == 1e-5 and t['rope_theta'] == 100000 and
          not t.get('rope_scaling'), 'Unsupported normalization/RoPE')
    return SimpleNamespace(text_config=SimpleNamespace(**t), image_token_id=raw['image_token_id'],
                           tie_word_embeddings=raw.get('tie_word_embeddings',False))


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--target', choices=('zta', 'sim_pc'), default='zta',
                    help='Matrix layout: packed FPGA (default) or row-major PC reference')
    ap.add_argument('--checkpoint', type=Path, help='Local pinned checkpoint directory; otherwise download it')
    ap.add_argument('--out-dir', type=Path, default=Path(__file__).resolve().parents[2]/'smolVLM2'/'generated')
    ap.add_argument('--replace', action='store_true',
                    help='Refresh existing SmolVLM2 files only after both components pass verification')
    ap.add_argument('--embedding', type=str.upper, choices=('INT8','FLOAT16'), default='INT8')
    ap.add_argument('--fp16-subnormals', choices=('off','on'), default='off')
    ap.add_argument('--verify-known', action='store_true', help='Check original record hashes and the required model identity')
    ap.add_argument('--reference-vision', type=Path, help='Also compare every record with this reference ZUF')
    ap.add_argument('--reference-text', type=Path, help='Also compare every record with this reference ZUF')
    args = ap.parse_args()
    try:
        check(not args.verify_known or (args.embedding == 'INT8' and args.fp16_subnormals == 'off'),
              '--verify-known applies only to INT8 embedding / subnormals off')
        names = KNOWN if args.target == 'zta' else KNOWN_SIM_PC
        # The old two-file names only exist in staging for the original
        # per-component reference and hash checks. Publish one file.
        output = args.out_dir/('SMOLVLM2.ZUF' if args.target == 'zta' else 'SMOLVLM2_PC.ZUF')
        # Both layouts share one output directory. Each target keeps its own
        # diagnostics even when only one layout is regenerated.
        platform = 'fpga' if args.target == 'zta' else 'pc-sim'
        report_path = args.out_dir/f'smolvlm2-{platform}-report.json'
        for path in (output, report_path):
            if path.exists():
                check(args.replace and path.is_file(), 'Output already exists; use a fresh --out-dir: '+str(path))
        for reference in (args.reference_vision, args.reference_text):
            if reference is not None:
                check(reference.is_file(), 'Missing reference: '+str(reference))
        source = args.checkpoint
        if source is None:
            from huggingface_hub import snapshot_download
            source = Path(snapshot_download(MODEL, revision=REVISION,
                                            allow_patterns=['*.safetensors','*.json']))
        check(source.is_dir(), 'Checkpoint must be a directory')
        cfg = text_configuration(source)
        w = NumpyWeights(source)
        processor = SimpleNamespace(tokenizer=TokenizerAdapter(source/'tokenizer.json'))
        args.out_dir.mkdir(parents=True, exist_ok=True)
        subnormals = args.fp16_subnormals == 'on'
        report = dict(model=MODEL, revision=REVISION, checkpoint=str(source), target=args.target,
                      embedding=args.embedding, fp16_subnormals=args.fp16_subnormals,
                      input_files={p.name:sha256(p) for p in sorted(source.iterdir())
                                   if p.suffix in ('.json','.safetensors') and p.is_file()},
                      versions={k:importlib.metadata.version(k) for k in ('numpy','tokenizers','jinja2')},
                      components={}, outputs={}, target_hardware_tested=False)
        # Stage both files first. Failed export never replaces a user's model.
        with tempfile.TemporaryDirectory(prefix='zuf-build-', dir=args.out_dir) as directory:
            stage = Path(directory)
            parts = [stage/name for name in names]
            print('Export vision encoder and connector', flush=True)
            report['vision_quantization'] = export_vision(parts[0], source, subnormals, args.target)
            report['embedding_quantization'] = export_text(w, cfg, processor, parts[1],
                                                          8 if args.embedding == 'INT8' else 16, subnormals, args.target)
            passed = True
            for part, reference in zip(parts, (args.reference_vision,args.reference_text)):
                result = validate_file(part, subnormals, args.target)
                if reference:
                    result['comparison'] = compare_files(part, reference)
                    passed &= result['comparison']['matches_reference']
                if args.verify_known:
                    passed &= result['matches_saved_default']
                report['components'][result['component']] = result
                print('Verified component', result['component'], result['file_bytes'], result['sha256'], flush=True)
            report['requested_comparisons_passed'] = bool(passed)
            if passed:
                merged = combine(parts[0], parts[1], stage)
                check(merged.name == output.name, 'Unexpected combined layout')
                report['outputs'][output.name] = dict(file_bytes=merged.stat().st_size, sha256=sha256(merged))
            # Leave earlier successful builds intact on verification failure.
            staged_report = stage/report_path.name
            staged_report.write_text(json.dumps(report, indent=2)+'\n', encoding='utf-8')
            if not passed:
                failed = args.out_dir/f'smolvlm2-{platform}-failed.json'
                os.replace(staged_report, failed)
                raise ValueError(f'Reference comparison failed. See {failed}. Model outputs not published.')
            os.replace(merged, output)
            os.replace(staged_report, report_path)
            print('Generated', output)
        print('Completed. Report:', report_path)
    except (ValueError,OSError,KeyError,ImportError) as e:
        ap.exit(1, 'ERROR: '+str(e)+'\n')


if __name__ == '__main__':
    main()

