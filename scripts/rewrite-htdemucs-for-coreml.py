#!/usr/bin/env python3
#
# This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
# Copyright (C) 2026 The OpenDJ contributors.
#
# Rewrites htdemucs_v4.onnx so that Core ML runs all of it, for the Mac (#59).
#
# ONNX Runtime keeps from Core ML any convolution with a dimension over 16384
# (CheckShapeForConvMemoryLimit in onnxruntime's coreml/builders/helper.cc, a
# workaround from Core ML's older NeuralNetwork format, with no option to turn
# it off). htdemucs's waveform branch has 25 of them, as long as 343980 samples,
# so the model ran as 25 Core ML pieces with the CPU in between, and copies
# both ways at every seam. Each such convolution becomes the same convolution
# over overlapping chunks stacked on the batch axis:
#
#   Reshape -> Pad -> N overlapping Slices -> Concat on the batch axis
#   -> one Conv or ConvTranspose with no padding
#   -> [ConvTranspose: Slice the middle of each chunk, where every input is summed]
#   -> Transpose -> Reshape [1, Cout, N*S] -> Slice to the exact length
#
# Every dimension of each new convolution's input, weight and output is 16384
# or less. The arithmetic is the same, sample for sample: on ONNX Runtime's CPU
# the outputs match the original to the bit, and under Core ML the stems match
# the original model's to within float rounding (110 dB and more below them).
# On an A18 Pro the model is one Core ML piece, twice as fast, and about 1 GB
# smaller at its peak.
#
# The weights are written beside the graph, in files of under 100 MB each
# (htdemucs_v4_coreml.weights1, .weights2), which ONNX Runtime reads by itself
# from the graph's folder. git.interdo.me takes no upload over 100 MB, and
# that is where the model is published (the stem-model-onnx-1 release).
#
# Usage, in a venv with numpy, onnx and onnxruntime:
#   python scripts/rewrite-htdemucs-for-coreml.py htdemucs_v4.onnx htdemucs_v4_coreml.onnx

import os
import sys
import numpy as np
import onnx
from onnx import helper, numpy_helper, shape_inference, TensorProto
from onnx.external_data_helper import set_external_data

LIMIT = 16384
WEIGHTS_FILE_LIMIT = 95 * 1000 * 1000


def save_with_weights_beside(model, dst):
    """Writes the graph to dst, and every initializer of 1 KB or more to
    <dst without .onnx>.weights1, .weights2 ... in order, 64-byte aligned,
    each file under WEIGHTS_FILE_LIMIT."""
    folder = os.path.dirname(os.path.abspath(dst))
    stem = os.path.basename(dst)[:-len(".onnx")] if dst.endswith(".onnx") else os.path.basename(dst)
    part, offset, out = 1, 0, None

    def open_part(n):
        return open(os.path.join(folder, f"{stem}.weights{n}"), "wb")

    out = open_part(part)
    for tensor in model.graph.initializer:
        data = tensor.raw_data
        if len(data) < 1024:
            continue
        if offset + len(data) > WEIGHTS_FILE_LIMIT:
            out.close()
            part, offset = part + 1, 0
            out = open_part(part)
        padding = (-offset) % 64
        out.write(b"\0" * padding)
        offset += padding
        set_external_data(tensor, location=f"{stem}.weights{part}", offset=offset, length=len(data))
        out.write(data)
        offset += len(data)
        tensor.ClearField("raw_data")
        tensor.data_location = TensorProto.EXTERNAL
    out.close()
    onnx.save(model, dst)


def attrs(node):
    return {a.name: helper.get_attribute_value(a) for a in node.attribute}


def probe_shapes(model, names):
    """Actual shapes of the given tensors, from one ORT CPU run on zeros."""
    import onnxruntime as ort
    m = onnx.ModelProto()
    m.CopyFrom(model)
    have = {o.name for o in m.graph.output}
    for n in names:
        if n not in have:
            m.graph.output.append(helper.make_tensor_value_info(n, TensorProto.FLOAT, None))
    so = ort.SessionOptions()
    so.intra_op_num_threads = 4
    so.graph_optimization_level = ort.GraphOptimizationLevel.ORT_DISABLE_ALL
    sess = ort.InferenceSession(m.SerializeToString(), so, providers=["CPUExecutionProvider"])
    feeds = {}
    for i in sess.get_inputs():
        feeds[i.name] = np.zeros(i.shape, np.float32)
    outs = sess.run(list(names), feeds)
    return {n: list(o.shape) for n, o in zip(names, outs)}


class Builder:
    def __init__(self, prefix):
        self.prefix = prefix
        self.nodes = []
        self.inits = []
        self.vinfo = []
        self.k = 0

    def name(self, tag):
        self.k += 1
        return f"{self.prefix}/{tag}_{self.k}"

    def const(self, tag, arr):
        n = self.name(tag)
        self.inits.append(numpy_helper.from_array(np.asarray(arr), n))
        return n

    def node(self, op, inputs, shape, out=None, **kw):
        out = out or self.name(op.lower() + "_out")
        self.nodes.append(helper.make_node(op, inputs, [out], name=self.name(op), **kw))
        self.vinfo.append(helper.make_tensor_value_info(out, TensorProto.FLOAT, shape))
        return out

    def i64(self, tag, vals):
        return self.const(tag, np.array(vals, dtype=np.int64))

    def slice(self, x, start, end, axis, shape, out=None):
        return self.node("Slice", [x, self.i64("starts", [start]), self.i64("ends", [end]),
                                   self.i64("axes", [axis])], shape, out=out)


def chunked(b, x, C, L, pad_l, pad_r, starts, Lc):
    """Pin x to [1,C,L], zero-pad, cut chunks [s, s+Lc) and stack on batch."""
    x = b.node("Reshape", [x, b.i64("shape", [1, C, L])], [1, C, L])
    if pad_l or pad_r:
        x = b.node("Pad", [x, b.i64("pads", [0, 0, pad_l, 0, 0, pad_r]),
                           b.const("zero", np.array(0, np.float32))],
                   [1, C, L + pad_l + pad_r], mode="constant")
    parts = [b.slice(x, s, s + Lc, 2, [1, C, Lc]) for s in starts]
    if len(parts) == 1:
        return parts[0]
    return b.node("Concat", parts, [len(parts), C, Lc], axis=0)


def unchunk(b, y, N, Cout, S, total, out):
    """[N,Cout,S] -> [1,Cout,N*S] -> first `total` samples, named `out`."""
    y = b.node("Transpose", [y], [Cout, N, S], perm=[1, 0, 2])
    y = b.node("Reshape", [y, b.i64("shape", [1, Cout, N * S])], [1, Cout, N * S],
               out=None if N * S != total else out)
    if N * S != total:
        y = b.slice(y, 0, total, 2, [1, Cout, total], out=out)
    return y


def rewrite_conv(node, a, xshape, wshape, b):
    _, C, L = xshape
    Cout, _, K = wshape
    s = a.get("strides", [1])[0]
    d = a.get("dilations", [1])[0]
    p0, p1 = a.get("pads", [0, 0])
    g = a.get("group", 1)
    if a.get("auto_pad", b"NOTSET") not in (b"NOTSET", "NOTSET"):
        raise ValueError("auto_pad not handled")
    Ke = (K - 1) * d + 1
    Lp = L + p0 + p1
    Lout = (Lp - Ke) // s + 1
    Smax = (LIMIT - Ke) // s + 1           # outputs per chunk so input <= LIMIT
    N = -(-Lout // Smax)
    S = -(-Lout // N)                      # rebalance
    Lc = (S - 1) * s + Ke
    need = (N * S - 1) * s + Ke            # padded length the chunks read
    pad_r = p1 + max(0, need - Lp)
    starts = [j * S * s for j in range(N)]
    xc = chunked(b, node.input[0], C, L, p0, pad_r, starts, Lc)
    ins = [xc, node.input[1]] + ([node.input[2]] if len(node.input) > 2 and node.input[2] else [])
    y = b.node("Conv", ins, [N, Cout, S], kernel_shape=[K], strides=[s], dilations=[d],
               pads=[0, 0], group=g)
    unchunk(b, y, N, Cout, S, Lout, node.output[0])
    conv_shapes = ([N, C, Lc], list(wshape), [N, Cout, S])
    return N, conv_shapes, [1, Cout, Lout]


def rewrite_convtranspose(node, a, xshape, wshape, b):
    _, Cin, L = xshape
    _, Cog, K = wshape
    g = a.get("group", 1)
    Cout = Cog * g
    s = a.get("strides", [1])[0]
    d = a.get("dilations", [1])[0]
    p0, p1 = a.get("pads", [0, 0])
    if any(a.get("output_padding", [0])) or "output_shape" in a:
        raise ValueError("output_padding/output_shape not handled")
    if a.get("auto_pad", b"NOTSET") not in (b"NOTSET", "NOTSET"):
        raise ValueError("auto_pad not handled")
    Ke = (K - 1) * d + 1
    if Ke < s:
        raise ValueError("kernel shorter than stride not handled")
    T = (L - 1) * s + Ke                   # full (unpadded) output length
    h = (Ke - 1) // s                      # input frames of left halo
    # chunk of B+h input frames gives (B+h-1)*s+Ke outputs; keep both <= LIMIT
    Bmax = min(LIMIT - h, (LIMIT - Ke) // s + 1 - h)
    N = -(-T // (Bmax * s))
    B = -(-T // (N * s))
    Lc = B + h
    Lco = (Lc - 1) * s + Ke
    # global input frames -h .. N*B-1 ; zeros outside [0, L) add nothing
    pad_l, pad_r = h, max(0, N * B - L)
    starts = [j * B for j in range(N)]     # in padded coordinates
    xc = chunked(b, node.input[0], Cin, L, pad_l, pad_r, starts, Lc)
    ins = [xc, node.input[1]] + ([node.input[2]] if len(node.input) > 2 and node.input[2] else [])
    y = b.node("ConvTranspose", ins, [N, Cout, Lco], kernel_shape=[K], strides=[s],
               dilations=[d], pads=[0, 0], group=g)
    # local [h*s, h*s+B*s) of chunk j == global [j*B*s, (j+1)*B*s), fully summed
    y = b.slice(y, h * s, h * s + B * s, 2, [N, Cout, B * s])
    Lout = T - p0 - p1
    if p0 == 0:
        unchunk(b, y, N, Cout, B * s, Lout, node.output[0])
    else:
        full = unchunk(b, y, N, Cout, B * s, N * B * s, b.name("full"))
        b.slice(full, p0, p0 + Lout, 2, [1, Cout, Lout], out=node.output[0])
    conv_shapes = ([N, Cin, Lc], list(wshape), [N, Cout, Lco])
    return N, conv_shapes, [1, Cout, Lout]


def main(src, dst):
    model = onnx.load(src)
    g = model.graph
    inits = {i.name: i for i in g.initializer}

    inferred = shape_inference.infer_shapes(model, strict_mode=False)
    known = {}
    for vi in list(inferred.graph.value_info) + list(g.input) + list(g.output):
        dims = vi.type.tensor_type.shape.dim
        if dims and all(dd.HasField("dim_value") for dd in dims):
            known[vi.name] = [dd.dim_value for dd in dims]

    cands = [n for n in g.node if n.op_type in ("Conv", "ConvTranspose")
             and n.input[1] in inits and len(inits[n.input[1]].dims) == 3]
    missing = sorted({t for n in cands for t in (n.input[0], n.output[0]) if t not in known})
    if missing:
        print(f"onnx shape inference left {len(missing)} conv tensors unknown; probing with ORT CPU")
        probed = probe_shapes(model, missing)
        known.update(probed)

    cand_ids = {id(n) for n in cands}
    new_nodes, report = [], []
    for n in g.node:
        if id(n) not in cand_ids:
            new_nodes.append(n)
            continue
        a = attrs(n)
        x, w, y = known[n.input[0]], list(inits[n.input[1]].dims), known[n.output[0]]
        checked = (x, w, y) if n.op_type == "Conv" else (x, w)
        if all(dd <= LIMIT for sh in checked for dd in sh):
            new_nodes.append(n)
            continue
        if x[0] != 1:
            raise ValueError(f"{n.name}: batch {x[0]} != 1")
        b = Builder(n.name + "_chunked")
        fn = rewrite_conv if n.op_type == "Conv" else rewrite_convtranspose
        N, conv_shapes, out_shape = fn(n, a, x, w, b)
        assert out_shape == y, (n.name, out_shape, y)
        for sh in conv_shapes:
            assert all(dd <= LIMIT for dd in sh), (n.name, conv_shapes)
        new_nodes.extend(b.nodes)
        g.initializer.extend(b.inits)
        g.value_info.extend(b.vinfo)
        report.append((n.op_type, n.name, x, y, N, conv_shapes[0], conv_shapes[2]))

    before = len(g.node)
    del g.node[:]
    g.node.extend(new_nodes)
    onnx.checker.check_model(model)
    save_with_weights_beside(model, dst)
    print(f"nodes: {before} -> {len(g.node)}; rewrote {len(report)}")
    for op, name, x, y, N, ci, co in report:
        print(f"  {op:13s} {name:50s} in {x} out {y}  chunks {N:2d}  conv in {ci} out {co}")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
