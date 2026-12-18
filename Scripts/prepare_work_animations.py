"""将本地 The Immersive Template 中的动作按骨名烘焙到 Quinn。"""
import json
from pathlib import Path
import shutil
import tempfile

MANNEQUIN = "Characters/Mannequins"
OUTPUT = MANNEQUIN + "/Anims/Construction"
ANIMS = "ImmersiveTemplate/Animations/"
CLIPS = {
    "Mine": "GatheringResourcesSystem/Animations/A_Gathering",
    "Pickup": ANIMS + "Pickup/AS_Pickup_Low_2Hand",
    "Carry": ANIMS + "Sequences/AS_Hold_Mid_2Hand",
    "Place": ANIMS + "PutDown/AS_Putdown_Mid_2Hand",
    "Roll": ANIMS + "Roll/AS_Roll",
}


def bake(u):
    poses = u.AnimPoseExtensions
    mesh = u.load_asset("/Game/" + MANNEQUIN + "/Meshes/SKM_Quinn_Simple")
    skeleton = mesh.get_editor_property("skeleton")
    ref = poses.get_reference_pose(skeleton)
    options = u.AnimPoseEvaluationOptions()
    options.set_editor_property("optional_skeletal_mesh", mesh)
    factory = u.AnimSequenceFactory()
    factory.set_editor_property("target_skeleton", skeleton)
    for name, path in CLIPS.items():
        source = u.load_asset("/Game/" + path)
        length = source.get_play_length()
        count = round(length * 30)
        frames = [poses.get_anim_pose_at_time(source, length * i / count, options)
                  for i in range(count + 1)]
        names = set(poses.get_bone_names(frames[0]))
        asset = u.AssetToolsHelpers.get_asset_tools().create_asset(
            "GH_" + name, "/Game/" + OUTPUT, u.AnimSequence, factory)
        controller = asset.get_editor_property("controller")
        controller.open_bracket("Quinn", False)
        try:
            controller.set_frame_rate(u.FrameRate(30, 1), False)
            controller.set_number_of_frames(u.FrameNumber(count), False)
            for bone in poses.get_bone_names(ref):
                # 根节点使用 Quinn 的参考姿态，位移完全由联机角色移动负责。
                if bone not in names or str(bone) == "root" or str(bone).startswith("VB "):
                    continue
                base = poses.get_bone_pose(ref, bone)
                keys = [poses.get_bone_pose(frame, bone) for frame in frames]
                positions = [base.translation] * len(keys)
                if str(bone) == "pelvis":
                    positions = [k.translation for k in keys]
                    if name == "Roll":
                        # 原片后半段骨盆中心最低到 -4 cm，给贴地翻身留出臀部厚度。
                        for pos in positions:
                            pos.z = max(pos.z, 14.0)
                controller.add_bone_curve(bone, False)
                if not controller.set_bone_track_keys(bone, positions, [k.rotation for k in keys],
                                                      [base.scale3d] * len(keys), False):
                    raise ValueError(f"{name}: {bone}")
        finally:
            controller.close_bracket(False)
        if not u.EditorAssetLibrary.save_loaded_asset(asset, False):
            raise ValueError(name)
        if asset.get_editor_property("skeleton") != skeleton or abs(asset.get_play_length() - length) > .02:
            raise ValueError(f"{name} 骨骼或时长不匹配")
        for i in range(count + 1):
            pose = poses.get_anim_pose_at_time(asset, asset.get_play_length() * i / count, options)
            root = poses.get_bone_pose(pose, "root")
            if root.translation.length() > .01:
                raise ValueError(f"{name} 第 {i} 帧根骨骼发生位移")


def prepare():
    import workspace
    root = workspace.ROOT
    config = json.loads((root / "dependencies.yaml").read_text(encoding="utf-8"))["unreal"]
    unreal = workspace.resolve(config, "UE_ROOT")
    host = workspace.host_platform()
    editor = workspace.engine(unreal, config) / "Binaries" / host.name / host.editor
    if host == workspace.Win64:
        editor = editor.with_name("UnrealEditor-Cmd.exe")
    workspace.prepare_mannequin(unreal)
    source = root.parent / "data/TheImmersiveTemplate/Content"
    # 在临时工程里保留来源包路径，避免引入模板蓝图、通知和其他玩法依赖。
    (root / "Intermediate").mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=root / "Intermediate") as directory:
        project = Path(directory) / "WorkAnims.uproject"
        project.write_text(json.dumps({"FileVersion": 3, "Plugins": [
            {"Name": "PythonScriptPlugin", "Enabled": True}]}), encoding="utf-8")
        content = project.parent / "Content"
        shutil.copytree(root / "Content" / MANNEQUIN, content / MANNEQUIN,
                        ignore=shutil.ignore_patterns("Construction"))
        for folder in ("ImmersiveTemplate", "GatheringResourcesSystem"):
            shutil.copytree(source / folder, content / folder)
        workspace.run(editor, project, "-run=pythonscript", f"-script={Path(__file__).resolve()}",
                      "-Multiprocess", "-unattended", "-nullrhi", "-nosound", "-nop4", "-NoShaderCompile")
        target = root / "Content" / OUTPUT
        target.mkdir(parents=True, exist_ok=True)
        for name in CLIPS:
            shutil.copyfile(content / OUTPUT / f"GH_{name}.uasset", target / f"GH_{name}.uasset")


if __name__ == "__main__":
    try:
        import unreal
    except ImportError:
        prepare()
    else:
        bake(unreal)
