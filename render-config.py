#!/usr/bin/env python3
"""Render a run config from its template.

@HOME@   -> this directory (where the engine lives; movable)
@MODELS@ -> config/models_dir.txt (the one place to edit if the weights move)

Usage:  ./render-config.py [MODELS_DIR]
        ./render-config.py --cfg config/strata-ud-q2_k_xl.json
        HALCYON_MODELS=/some/models ./render-config.py
"""
import json, os, sys

HERE = os.path.dirname(os.path.abspath(__file__))
CFG = os.path.join(HERE, "config")


def main() -> int:
    args = sys.argv[1:]
    cfg = os.path.join(CFG, "strata-halcyon.json")
    if "--cfg" in args:
        i = args.index("--cfg")
        cfg = args[i + 1]
        del args[i:i + 2]
    if not os.path.isabs(cfg):
        cfg = os.path.join(HERE, cfg)
    models = (args[0] if args else
              os.environ.get("HALCYON_MODELS") or
              open(os.path.join(CFG, "models_dir.txt")).read().strip())
    tpl_path = cfg[:-5] + ".json.tpl" if cfg.endswith(".json") else cfg + ".tpl"
    tpl = open(tpl_path, encoding="utf-8").read()
    out = tpl.replace("@HOME@", HERE).replace("@MODELS@", models)
    json.loads(out)  # fail early on a broken template
    open(cfg, "w", encoding="utf-8").write(out)
    print(f"config: {cfg}  (models={models})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
