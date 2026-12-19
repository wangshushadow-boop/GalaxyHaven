"""从本机授权工程准备骑士剑、弓和箭。保留 Unreal 包路径，不覆盖其他版本的资产。"""
import argparse
import filecmp
from pathlib import Path
import re
import shutil

ROOT = Path(__file__).resolve().parents[1]
WEAPONS = ("SM_Knightly_Sword_A", "SM_Bow_C", "SM_Arrow_A")


def packages(source):
    pending = [Path("MRPGT/StaticMeshes/Weapons", name + ".uasset") for name in WEAPONS]
    files = set()
    while pending:
        path = pending.pop()
        if path in files:
            continue
        files.add(path)
        data = (source / path).read_bytes()
        for ref in re.findall(rb"/Game/(MRPGT/[a-zA-Z0-9_/]+)", data):
            pending.append(Path(ref.decode("ascii") + ".uasset"))
        for ext in (".uexp", ".ubulk"):
            sidecar = path.with_suffix(ext)
            if (source / sidecar).is_file():
                files.add(sidecar)
    return sorted(files)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    source = ROOT.parent / "data/MooresRPGTemplate/Content"
    destination = ROOT / "Content"
    missing = []
    files = packages(source)
    for path in files:
        target = destination / path
        if not target.exists():
            missing.append(path)
        elif not filecmp.cmp(source / path, target, shallow=False):
            raise SystemExit(f"本地存在不同版本，未覆盖 {path}")
    if args.check and missing:
        raise SystemExit(f"缺少 {len(missing)} 个资源，请运行 python Scripts/prepare_weapons.py")
    for path in missing:
        (destination / path).parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source / path, destination / path)
    print(f"已核对 {len(files)} 个武器及依赖文件，新增 {len(missing)} 个")


if __name__ == "__main__":
    main()
