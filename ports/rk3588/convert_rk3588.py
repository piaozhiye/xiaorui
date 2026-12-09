#!/usr/bin/env python3
"""把 HuggingFace 模型转成 RK3588 专用 .rkllm (RKLLM-Toolkit 1.3.1)。

RK3588 具备 3 核 6 TOPS NPU 与充裕内存（8GB+），推荐 Qwen2.5-1.5B-Instruct +
w8a8 量化（3 核并行）。转换在 PC 上跑(CPU)，产物推到板子由 RKLLM runtime 在 NPU 上推理。

用法:
  convert_rk3588.py <local_hf_model_dir> <out_rkllm>
  # 若传入 HF repo ID（如 Qwen/Qwen2.5-1.5B-Instruct），会先经 hf-mirror 下载到 --cache-dir
"""
import os
import sys
import time

os.environ.setdefault("HF_ENDPOINT", "https://hf-mirror.com")
os.environ.setdefault("HF_HUB_DISABLE_XET", "1")

from rkllm.api import RKLLM  # noqa: E402

QUANT_DTYPE = os.environ.get("XR_RKLLM_QUANT", "w8a8")
NUM_NPU_CORE = int(os.environ.get("XR_RKLLM_NPU_CORE", "3"))
OPT_LEVEL = int(os.environ.get("XR_RKLLM_OPT_LEVEL", "1"))
LOAD_DTYPE = os.environ.get("XR_RKLLM_LOAD_DTYPE", "float16")


def resolve_model_dir(model_arg: str) -> str:
    if os.path.isdir(model_arg):
        return model_arg
    from huggingface_hub import snapshot_download

    local_dir = os.environ.get(
        "XR_HF_LOCAL_DIR",
        os.path.join("models", model_arg.split("/")[-1].lower()),
    )
    print(f"[conv] downloading {model_arg} -> {local_dir} ...", flush=True)
    snapshot_download(repo_id=model_arg, local_dir=local_dir)
    return local_dir


def main():
    if len(sys.argv) < 3:
        print(f"usage: {sys.argv[0]} <hf_model_dir_or_repo> <out_rkllm>", file=sys.stderr)
        sys.exit(2)
    model_dir = resolve_model_dir(sys.argv[1])
    out = sys.argv[2]
    t0 = time.time()
    llm = RKLLM()
    print(f"[conv] load_huggingface {model_dir} (cpu/{LOAD_DTYPE})...", flush=True)
    ret = llm.load_huggingface(
        model=model_dir,
        model_lora=None,
        device="cpu",
        dtype=LOAD_DTYPE,
        custom_config=None,
        load_weight=True,
    )
    if ret != 0:
        raise RuntimeError(f"load_huggingface failed: {ret}")
    print(
        f"[conv] load done {time.time() - t0:.0f}s; build({QUANT_DTYPE}, rk3588, cores={NUM_NPU_CORE})...",
        flush=True,
    )
    ret = llm.build(
        do_quantization=True,
        optimization_level=OPT_LEVEL,
        quantized_dtype=QUANT_DTYPE,
        quantized_algorithm="normal",
        target_platform="rk3588",
        num_npu_core=NUM_NPU_CORE,
    )
    if ret != 0:
        raise RuntimeError(f"build failed: {ret}")
    print(f"[conv] build done {time.time() - t0:.0f}s; export {out} ...", flush=True)
    ret = llm.export_rkllm(out)
    if ret != 0:
        raise RuntimeError(f"export_rkllm failed: {ret}")
    if not os.path.isfile(out) or os.path.getsize(out) < 1024 * 1024:
        raise RuntimeError(f"exported file missing or too small: {out}")
    print(f"[conv] exported {out} ({os.path.getsize(out) // (1024 * 1024)} MB) in {time.time() - t0:.0f}s", flush=True)


if __name__ == "__main__":
    main()
