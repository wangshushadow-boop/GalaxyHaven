"""在临时 UE 工程验证本地授权动作并烘焙 Quinn 序列。--check 不启动 UE。"""
import argparse
import json
import math
from pathlib import Path
import re
import shutil
import tempfile

MANNEQUIN = "Characters/Mannequins"
MAPPING = "Source/GalaxyHavenClient/Private/Animation/GHAnimMap.inl"
BONES = ("root", "pelvis", "spine_01", "spine_02", "spine_03") + tuple(
    f"{joint}_{side}" for side in ("l", "r")
    for joint in ("clavicle", "upperarm", "lowerarm", "hand", "thigh", "calf", "foot"))


def mapping(manifest):
    """游戏端只有语义、目标软路径和采样选项，不引用素材工程。"""
    lines = ["// 由 Scripts/prepare_work_animations.py --write-map 生成，修改来源请编辑 Scripts/animations.json。"]
    seen = set()
    for clip in manifest["clips"]:
        name, target = clip["id"], clip["output"]
        if not re.fullmatch("[A-Za-z0-9_]+", name) or name.casefold() in seen:
            raise ValueError(f"重复或不合法的动作名 {name}")
        seen.add(name.casefold())
        if not re.fullmatch(f"{MANNEQUIN}/Anims/(Construction|Combat)/GH_{name}", target):
            raise ValueError(f"{name} 输出包路径错误")
        for key in ("sourcePack", "source", "sourceSkeleton"):
            if not re.fullmatch("[A-Za-z0-9_]+(?:/[A-Za-z0-9_]+)*", clip[key]):
                raise ValueError(f"{name} 无效来源路径")
        reaction = clip["retarget"] == "UE4Reaction" and clip["mask"] == "Upper" and name in (
            "HitFront", "HitBack", "HitLeft", "HitRight")
        if (clip["type"] != "AnimSequence" or (clip["retarget"] != "QuinnLocal" and not reaction) or
                clip["mask"] not in ("Upper", "Partial", "Full") or type(clip["loop"]) is not bool or
                not 0 <= clip["range"][0] < clip["range"][1] <= 1):
            raise ValueError(f"{name} 采样方式错误")
        fade_in, fade_out = clip.get("blendIn", 0), clip.get("blendOut", 0)
        if (not all(type(v) in (int, float) and 0 <= v <= 1 for v in (fade_in, fade_out))
                or fade_in + fade_out > 1):
            raise ValueError(f"{name} 混入与混出比例必须在有效区间且总和不超过 1")
        point = clip["contact"]
        if point is not None and not 0 < point < 1:
            raise ValueError(f"{name} 接触点必须在有效相位内")
        if clip.get("disabled"):
            continue
        peak = "-1.f" if point is None else f"{point:.6f}f"
        legs, loop = str(clip["mask"] != "Upper").lower(), str(clip["loop"]).lower()
        lines.append(f'{{TEXT("{name}"), TEXT("/Game/{target}"), {peak}, '
                     f'{fade_in:.6f}f, {fade_out:.6f}f, {legs}, {loop}}},')
    return "\n".join(lines) + "\n"


def check_reference(poses, source, target, result):
    # 比对两套参考姿势中的局部骨轴和骨长，不接受同名但骨轴不同的骨架。
    names = set(map(str, poses.get_bone_names(source))) & set(map(str, poses.get_bone_names(target)))
    missing = set(BONES) - names
    if missing:
        raise ValueError(f"缺少骨链 {sorted(missing)}")
    angles, ratios = [], []
    for name in BONES:
        a, b = (poses.get_bone_pose(ref, name) for ref in (source, target))
        dot = sum(getattr(a.rotation, k) * getattr(b.rotation, k) for k in "xyzw")
        angles.append(2 * math.degrees(math.acos(min(abs(dot), 1))))
        if b.translation.length() > 1:
            ratios.append(a.translation.length() / b.translation.length())
    result.update(max_degrees=round(max(angles), 3), scale=[round(v, 3) for v in (min(ratios), max(ratios))])
    if max(angles) > 15 or min(ratios) < .75 or max(ratios) > 1.25:
        raise ValueError("骨轴或骨长差异过大，需单独重定向")


def inspect_keys(u, frames, result):
    # 记录的是动画局部姿态指标，足部逐帧水平位移不代表移动角色在世界空间的实际滑步。
    poses = u.AnimPoseExtensions
    points = {bone: [poses.get_bone_pose(f, bone, u.AnimPoseSpaces.WORLD).translation for f in frames]
              for bone in ("hand_l", "hand_r", "foot_l", "foot_r", "pelvis")}
    result["end_jump_cm"] = {k: round((p[-1] - p[0]).length(), 2) for k, p in points.items()}
    result["foot_step_cm"] = {}
    result["max_height_cm"] = {k: round(max(p.z for p in path), 2) for k, path in points.items()}
    for name in ("foot_l", "foot_r"):
        path = points[name]
        floor = min(p.z for p in path)
        steps = [math.hypot(a.x-b.x, a.y-b.y) for a, b in zip(path, path[1:]) if max(a.z,b.z) <= floor + 3]
        result["foot_step_cm"][name] = round(max(steps, default=0), 2)
    # Quinn 面朝组件正 Y。保留相对骨盆的轨迹供标定，峰值不自动当成武器接触事件。
    result["forward_cm"] = {k: [round(p.y-c.y, 1) for p, c in zip(points[k], points["pelvis"])]
                            for k in ("hand_l", "hand_r", "foot_l", "foot_r")}


def bake_clip(u, manifest, clip, mesh, skeleton, ref, result):
    poses = u.AnimPoseExtensions
    name = clip["id"]
    path = "/Game/" + clip["source"]
    source = u.load_asset(path)
    if not source:
        raise ValueError("来源包无法加载")
    result["asset_type"] = source.get_class().get_name()
    if not isinstance(source, u.AnimSequence):
        raise ValueError("只允许普通序列，混合空间和蒙太奇需另行转换")
    additive = source.get_editor_property("additive_anim_type")
    if additive != u.AdditiveAnimationType.AAT_NONE:
        raise ValueError(f"不能把增量动画当成全姿态 {additive}")
    original = source.get_editor_property("skeleton")
    result["skeleton"] = original.get_path_name()
    if result["skeleton"].split(".")[0] != "/Game/" + clip["sourceSkeleton"]:
        raise ValueError("来源骨架与清单不符")
    reaction = clip["retarget"] == "UE4Reaction"
    options = u.AnimPoseEvaluationOptions()
    if not reaction:
        check_reference(poses, poses.get_reference_pose(original), ref, result)
        options.set_editor_property("optional_skeletal_mesh", mesh)
    start, end = [value * source.get_play_length() for value in clip["range"]]
    length = end - start
    rate = manifest["rate"]
    count = round(length * rate)
    if count < 1:
        raise ValueError("序列没有可播放的时间区间")
    frames = [poses.get_anim_pose_at_time(source, start + length * i / count, options)
              for i in range(count + 1)]
    names = set(poses.get_bone_names(frames[0]))
    if not set(BONES).issubset(map(str, names)):
        raise ValueError("不能用 Quinn 求值来源动画")
    factory = u.AnimSequenceFactory()
    factory.set_editor_property("target_skeleton", skeleton)
    folder, file = clip["output"].rsplit("/", 1)
    asset = u.AssetToolsHelpers.get_asset_tools().create_asset(file, "/Game/" + folder, u.AnimSequence, factory)
    controller = asset.get_editor_property("controller")
    controller.open_bracket("Quinn", False)
    try:
        controller.set_frame_rate(u.FrameRate(rate, 1), False)
        controller.set_number_of_frames(u.FrameNumber(count), False)
        for bone in poses.get_bone_names(ref):
            # 根节点使用 Quinn 的参考姿态，位移完全由联机角色移动负责。
            if bone not in names or str(bone) == "root" or str(bone).startswith("VB "):
                continue
            base = poses.get_bone_pose(ref, bone)
            keys = [poses.get_bone_pose(frame, bone) for frame in frames]
            positions = [base.translation] * len(keys)
            if reaction:
                # UE4 受击只取相对首帧的上身旋转，保留 Quinn 骨长和持械姿势。
                # 播放端以首帧为基准叠加，缺少的脊椎和颈部关节沿用角色姿势。
                if str(bone) not in ("spine_01", "spine_02", "spine_03", "neck_01", "head",
                                     "clavicle_l", "clavicle_r", "upperarm_l", "upperarm_r",
                                     "lowerarm_l", "lowerarm_r", "hand_l", "hand_r"):
                    continue
            elif str(bone) == "pelvis":
                positions = [k.translation for k in keys]
                if name == "Roll":
                    # 原片后半段骨盆中心最低到 -4 cm，给贴地翻身留出臀部厚度。
                    for pos in positions:
                        pos.z = max(pos.z, 14.0)
            controller.add_bone_curve(bone, False)
            if not controller.set_bone_track_keys(bone, positions, [k.rotation for k in keys],
                                                  [base.scale3d] * len(keys), False):
                raise ValueError(f"无法写入骨骼 {bone}")
    finally:
        controller.close_bracket(False)
    if not u.EditorAssetLibrary.save_loaded_asset(asset, False):
        raise ValueError("保存失败")
    if asset.get_editor_property("skeleton") != skeleton or abs(asset.get_play_length() - length) > .02:
        raise ValueError("目标骨骼或时长不匹配")
    output = [poses.get_anim_pose_at_time(asset, asset.get_play_length() * i / count, options)
              for i in range(count + 1)]
    result.update(duration=asset.get_play_length(), frames=count, root_cm=max(
        poses.get_bone_pose(pose, "root").translation.length() for pose in output))
    if result["root_cm"] > .01:
        raise ValueError("根骨骼发生位移")
    inspect_keys(u, output, result)
    registry = u.AssetRegistryHelpers.get_asset_registry()
    deps = u.AssetRegistryDependencyOptions(include_hard_package_references=True, include_soft_package_references=True)
    registry.scan_files_synchronous([str(Path(u.Paths.convert_relative_path_to_full(u.Paths.project_content_dir())) /
                                         (clip["output"] + ".uasset"))], True)
    result["source_dependencies"] = list(map(str, registry.get_dependencies(path, deps) or []))
    result["dependencies"] = list(map(str, registry.get_dependencies("/Game/" + clip["output"], deps) or []))
    packages = {p for p in result["dependencies"] if p.startswith("/Game/")}
    if packages != {"/Game/" + manifest["targetSkeleton"]}:
        raise ValueError(f"目标序列依赖异常 {packages}")


def bake(u):
    project = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir()))
    manifest = json.loads((project / "animations.json").read_text(encoding="utf-8"))
    mesh = u.load_asset("/Game/" + manifest["targetMesh"])
    skeleton = mesh.get_editor_property("skeleton")
    if skeleton.get_path_name().split(".")[0] != "/Game/" + manifest["targetSkeleton"]:
        raise ValueError("Quinn 骨架不符")
    ref = u.AnimPoseExtensions.get_reference_pose(skeleton)
    results = {}
    for clip in manifest["clips"]:
        row = results[clip["id"]] = {}
        try:
            bake_clip(u, manifest, clip, mesh, skeleton, ref, row)
        except Exception as ex:
            row["error"] = str(ex)
            u.log_warning(f'{clip["id"]}: {ex}')
    (project / "report.json").write_text(json.dumps(results, ensure_ascii=False, indent=2), encoding="utf-8")


def prepare():
    import workspace
    root = workspace.ROOT
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--only", nargs="+", help="只更新指定的动作，不替换其他本地资源")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--check", action="store_true", help="检查清单和运行时映射，显示本地资源可用性")
    mode.add_argument("--write-map", action="store_true", help="更新客户端只读映射")
    options = parser.parse_args()
    manifest = json.loads(Path(__file__).with_name("animations.json").read_text(encoding="utf-8"))
    generated = mapping(manifest)
    table = root / MAPPING
    if options.write_map:
        table.write_text(generated, encoding="utf-8")
        return
    if table.read_text(encoding="utf-8") != generated:
        raise ValueError("动作清单与客户端不一致，请检查后用 --write-map 更新")
    if options.only:
        missing = set(options.only) - {clip["id"] for clip in manifest["clips"]}
        if missing:
            raise ValueError(f"找不到动作 {sorted(missing)}")
        manifest["clips"] = [clip for clip in manifest["clips"] if clip["id"] in options.only]
    # 只复制来源项目中需要的根目录，保留包名。缺少可选来源不影响其他素材。
    folders = {}
    available = []
    for clip in manifest["clips"]:
        content = root.parent / "data" / clip["sourcePack"] / "Content"
        source = content / (clip["source"] + ".uasset")
        target = root / "Content" / (clip["output"] + ".uasset")
        if clip.get("disabled"):
            print(clip["id"], "仅检查", clip["disabled"])
        elif options.check:
            print(clip["id"], "来源", source.is_file(), "目标", target.is_file(), "缺片", clip["fallback"])
        if source.is_file():
            folder = clip["source"].split("/")[0]
            folders[folder] = content / folder
            available.append(clip)
        elif not options.check:
            print(f'{clip["id"]} 未找到来源 {source}，保留已有输出')
    if options.check:
        return
    if not available:
        raise ValueError("没有可烘焙的来源动作")
    manifest["clips"] = available
    config = json.loads((root / "dependencies.yaml").read_text(encoding="utf-8"))["unreal"]
    unreal = workspace.resolve(config, "UE_ROOT")
    host = workspace.host_platform()
    editor = workspace.engine(unreal, config) / "Binaries" / host.name / host.editor
    if host == workspace.Win64:
        editor = editor.with_name("UnrealEditor-Cmd.exe")
    workspace.prepare_mannequin(unreal)
    (root / "Intermediate").mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=root / "Intermediate") as directory:
        project = Path(directory) / "WorkAnims.uproject"
        project.write_text(json.dumps({"FileVersion": 3, "Plugins": [
            {"Name": "PythonScriptPlugin", "Enabled": True}]}), encoding="utf-8")
        (project.parent / "animations.json").write_text(json.dumps(manifest), encoding="utf-8")
        content = project.parent / "Content"
        shutil.copytree(root / "Content" / MANNEQUIN, content / MANNEQUIN,
                        ignore=shutil.ignore_patterns("Construction", "Combat"))
        for folder, source in folders.items():
            shutil.copytree(source, content / folder)
        workspace.run(editor, project, "-run=pythonscript", f"-script={Path(__file__).resolve()}",
                      "-Multiprocess", "-unattended", "-nullrhi", "-nosound", "-nop4", "-NoShaderCompile")
        report = root / "Saved" / "Logs" / "GHAnimationBake.json"
        report.parent.mkdir(parents=True, exist_ok=True)
        results = json.loads((project.parent / "report.json").read_text(encoding="utf-8"))
        for clip in available:
            row = results[clip["id"]]
            if "error" in row:
                print(clip["id"], row["error"], "保留已有输出")
                continue
            if clip.get("disabled"):
                row["disabled"] = clip["disabled"]
                continue
            target = root / "Content" / (clip["output"] + ".uasset")
            target.parent.mkdir(parents=True, exist_ok=True)
            try:
                # 同卷替换，防止包被占用时写出半截。其他已验证片段可单独安装。
                (content / target.relative_to(root / "Content")).replace(target)
            except OSError as exc:
                row["error"] = str(exc)
                print(clip["id"], exc)
                continue
            print(clip["id"], row["frames"], "帧", target)
        merged = json.loads(report.read_text(encoding="utf-8")) if options.only and report.exists() else {}
        merged.update(results)
        report.write_text(json.dumps(merged, ensure_ascii=False, indent=2), encoding="utf-8")
        print("动作验证报告", report)
        if any("error" in row for row in results.values()):
            raise SystemExit(1)


if __name__ == "__main__":
    try:
        import unreal
    except ImportError:
        unreal = None
    if unreal is None:
        prepare()
    else:
        bake(unreal)
