#!/usr/bin/env python3
"""生成 RK3588 板内网关打包目录（合并 defaults + RK3588 board overlay + wakeup_words 真源）。"""
import argparse
import importlib.util
from pathlib import Path

import yaml

DIRECTORY = Path(__file__).resolve().parent
REPO = DIRECTORY.parents[1]

# 复用 ports/rk3562/render-config.py 的合并与打包逻辑，避免双份维护
_spec = importlib.util.spec_from_file_location(
    "rk3562_render_config", REPO / "ports/rk3562/render-config.py"
)
_mod = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(_mod)


def main():
    parser = argparse.ArgumentParser(description="生成 RK3588 板内网关包")
    parser.add_argument("--output-dir", type=Path, required=True)
    parser.add_argument("--code-dir", type=Path, default=REPO / "board-server/pkg")
    args = parser.parse_args()
    config = _mod.render_config(
        _mod.load_mapping(REPO / "ports/rk3562/gateway-defaults.yaml"),
        _mod.load_mapping(DIRECTORY / "gateway-board.yaml"),
        _mod.load_mapping(REPO / "board-server/config/wakeup_words.xiaorui.yaml"),
    )
    _mod.package_gateway(args.code_dir.resolve(), args.output_dir, config)
    print(f"RK3588 网关包已生成: {args.output_dir}")


if __name__ == "__main__":
    main()
