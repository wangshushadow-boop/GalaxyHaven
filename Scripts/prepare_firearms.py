"""从平级 GHAnimBrowser 的 Lyra 原片重建本地 Quinn 枪械动画。"""
import json
import math
from pathlib import Path

FOLDER = Path("Content/Characters/Mannequins/Anims/Firearms")
GRIPS = {"Rifle": [23.5, -5.6, 3.55], "Pistol": [-4.2, -7.5, -3], "LongPistol": [-4.1, -7.9, -3.3]}
SOURCES = {"Fire": "Fire", "Reload": "Reload", "Aim": "Idle_ADS", "Ready": "Idle_Hipfire"}


def rebuild():
    import shutil
    import workspace

    root = workspace.ROOT
    browser = root.parent / "GHAnimBrowser"
    cache = browser / "Saved/Browser"
    if not (cache / "Bake/Quinn.json").is_file() or not (cache / "clips.json").is_file():
        raise FileNotFoundError("动作浏览器缺少 Quinn 骨架或动作索引，请先准备本机资源库")
    config = json.loads((root / "dependencies.yaml").read_text(encoding="utf-8"))["unreal"]
    engine = workspace.engine(workspace.resolve(config, "UE_ROOT"), config)
    host = workspace.host_platform()
    editor = engine / "Binaries" / host.name / ("UnrealEditor-Cmd.exe" if host == workspace.Win64 else host.editor)
    workspace.run(editor, browser / "GHAnimBrowser.uproject", "-run=pythonscript",
                  f"-script={Path(__file__).resolve()}", "-EnablePlugins=PythonScriptPlugin,EditorScriptingUtilities",
                  "-NullRHI", "-NoSound", "-NoP4", "-NoSplash", "-NoShaderCompile", "-unattended", "-NoCrashDialog")
    (root / FOLDER).mkdir(exist_ok=True, parents=True)
    for model in GRIPS:
        for action in SOURCES:
            file = FOLDER / f"GH_{model}_{action}.uasset"
            shutil.copy2(browser / file, root / file)
            print("已同步", file)


try:
    import unreal as u
except ModuleNotFoundError:
    rebuild()
    raise SystemExit(0)

base = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir()))
folder = base / "Saved/Browser"
rig = json.loads((folder / "Bake/Quinn.json").read_text(encoding="utf-8-sig"))
library = json.loads((folder / "clips.json").read_text(encoding="utf-8-sig"))


def trs(t):
    p = t.translation
    q = t.rotation
    return [p.x, p.y, p.z, q.x, q.y, q.z, q.w]


def read_source(name):
    ext = u.AnimPoseExtensions
    row = next(x for x in library if x["name"] == name and x["pack"] == "LyraStarterGame")
    seq = u.load_asset(row["path"])
    opts = u.AnimPoseEvaluationOptions()
    frames = []
    count = round(seq.get_play_length() * 30)
    names = [r[0] for r in rig]
    for i in range(count + 1):
        sample = ext.get_anim_pose_at_time(seq, seq.get_play_length() * i / count, opts)
        if not i:
            missing = set(names + ["weapon_r"]) - set(map(str, ext.get_bone_names(sample)))
            if missing:
                raise ValueError(f"{name} 缺少骨骼 {missing}")
        frame = {n: trs(ext.get_bone_pose(sample, n)) for n in names}
        for bone in ["hand_r", "weapon_r"]:
            frame["world_" + bone] = trs(ext.get_bone_pose(sample, bone, u.AnimPoseSpaces.WORLD))
        frames.append(frame)
    return frames


# 刚体变换由三维坐标和 xyzw 四元数组成，单位厘米。
def scale(x, s):
    return [i * s for i in x]


def add(x, y):
    return [a + b for a, b in zip(x, y)]


def sub(x, y):
    return [a - b for a, b in zip(x, y)]


def dot(x, y):
    return sum(a * b for a, b in zip(x, y))


def norm(x):
    return math.sqrt(dot(x, x))


def unit(x):
    return scale(x, 1 / norm(x))


def cross(x, y):
    a, b, c = x[:3]
    d, e, f = y[:3]
    return [b*f-c*e, c*d-a*f, a*e-b*d]


def mul(x, y):
    vector = add(cross(x, y), add(scale(y[:3], x[3]), scale(x[:3], y[3])))
    return vector + [x[3]*y[3] - dot(x[:3], y[:3])]


def inv(q):
    return [-q[0], -q[1], -q[2], q[3]]


def rot(q, v):
    return add(v, scale(cross(q, add(cross(q, v), scale(v, q[3]))), 2))


def join(a, b):
    return add(a[:3], rot(a[3:], b[:3])) + unit(mul(a[3:], b[3:]))


def rel(a, b):
    return rot(inv(a[3:]), sub(b, a)) + mul(inv(a[3:]), b[3:])


def pose(frame):
    result = {}
    for name, parent, *ref in rig:
        local = frame[name] if name in ('root', 'pelvis') else ref[:3] + frame[name][3:]
        result[name] = join(result[rig[parent][0]], local) if parent  >= 0 else local
    return result


def grip(frame):
    return rel(frame["world_hand_r"], frame["world_weapon_r"])


def between(a, b):
    x, y = unit(a), unit(b)
    return unit(cross(x, y)+[1+dot(x, y)])


def blend(a, b, t):
    return add(scale(a, 1-t), scale(b, t))


def qblend(a, b, t):
    return unit(blend(a, b if dot(a, b)  >= 0 else scale(b, -1), t))


def reload_offset(frame, long_pistol):
    # 手枪换弹按原片 30 fps 标定。压入弹匣时托住柄底，拉套筒时从外侧绕过右手。
    # 以下偏移量位于枪的局部空间，不改变手指曲线和肘部弯曲方向。
    top = 3.6 if long_pistol else 2.2
    keys = [(0, [0, 0, 0]), (3, [1.2, -3.5, -1.4]), (7, [0, 0, 0]),
            (26, [0, 0, 0]), (30, [0, -2, -6]), (31, [0, -2.8, -9]),
            (32, [0, -3.8, -8]), (34, [0, -3, -2]), (36, [0, -3, top]),
            (41, [0, -2.5, top]), (46, [0, 0, 0]), (49, [0, -2, 0]), (52, [0, 0, 0])]
    for (a, start), (b, end) in zip(keys, keys[1:]):
        if a <= frame <= b:
            return blend(start, end, (frame-a)/(b-a))
    return [0, 0, 0]


def correct(f, fixed, support, weight, alignment, offset):
    p = pose(f)
    keys = {name:f[name][3:] for name, k, *v in rig}
    # 统一持枪基准方向，保留相对首帧的呼吸起伏和开火后坐。
    keys['spine_01'] = mul(inv(p['pelvis'][3:]), mul(alignment, p['spine_01'][3:]))
    if weight <= 0 and not any(offset):
        return keys
    # 将原片武器骨的瞄准和后坐转给右手，实际模型固定在右掌。
    right = p['hand_r']
    aim = join(right, grip(f))[3:]
    wrist = qblend(right[3:], mul(aim, inv(fixed[3:])), weight)
    keys['hand_r'] = mul(inv(p['lowerarm_r'][3:]), wrist)
    gun = join(right[:3]+wrist, fixed)
    target = join(gun, support)

    # 左肘沿原来的弯曲方向解两段 IK，不拉长骨骼。换弹中段保留原片的双手运动。
    a, b, c = [p[n][:3] for n in ('upperarm_l', 'lowerarm_l', 'hand_l')]
    ab, bc = sub(b, a), sub(c, b)
    free = add(c, rot(gun[3:], offset))
    reach = sub(blend(free, target[:3], weight), a)
    axis = unit(reach)
    length = min(norm(reach), norm(ab)+norm(bc)-.05)
    proj = (dot(ab, ab)-dot(bc, bc)+length*length)/(2*length)
    pole = unit(sub(ab, scale(axis, dot(ab, axis))))
    elbow = add(scale(axis, proj), scale(pole, math.sqrt(max(0, dot(ab, ab)-proj*proj))))
    upper = mul(between(ab, elbow), p['upperarm_l'][3:])
    lower = mul(between(bc, sub(scale(axis, length), elbow)), p['lowerarm_l'][3:])
    keys['upperarm_l'] = mul(inv(p['clavicle_l'][3:]), upper)
    keys['lowerarm_l'] = mul(inv(upper), lower)
    keys['hand_l'] = mul(inv(lower), qblend(p['hand_l'][3:], target[3:], weight))
    return keys


mesh = u.load_asset('/Game/Characters/Mannequins/Meshes/SKM_Quinn_Simple')
factory = u.AnimSequenceFactory()
factory.set_editor_property("target_skeleton", mesh.get_editor_property('skeleton'))
output = '/Game/Characters/Mannequins/Anims/Firearms'


def save(name, frames, keys):
    path = output+'/'+name
    existing = u.EditorAssetLibrary.does_asset_exist(path)
    if existing:
        asset = u.load_asset(path)
    else:
        asset = u.AssetToolsHelpers.get_asset_tools().create_asset(name, output, u.AnimSequence, factory)
    ctrl = asset.get_editor_property('controller')
    ctrl.open_bracket("Quinn", False)
    try:
        ctrl.set_frame_rate(u.FrameRate(30, 1), False)
        ctrl.set_number_of_frames(u.FrameNumber(len(keys)-1), False)
        for bone, k, *v in rig:
            if bone == 'root':
                continue
            pos = [u.Vector(*v[:3])]*len(keys)
            if bone == 'pelvis':
                pos = [u.Vector(*f[bone][:3]) for f in frames]
            rots = [u.Quat(*unit(q[bone])) for q in keys]
            if not existing:
                ctrl.add_bone_curve(bone, False)
            if not ctrl.set_bone_track_keys(bone, pos, rots, [u.Vector(1, 1, 1)]*len(keys), False):
                raise ValueError(bone)
    finally:
        ctrl.close_bracket(False)
    if not u.EditorAssetLibrary.save_loaded_asset(asset, False):
        raise ValueError(name)
    u.log('枪械动画 '+name+' '+str(asset.get_play_length()))


anims = {f"MM_{gun}_{source}": read_source(f"MM_{gun}_{source}")
         for gun in ("Pistol", "Rifle") for source in SOURCES.values()}
for model, offset in GRIPS.items():
    prefix = 'MM_'+('Rifle' if model == 'Rifle' else 'Pistol')+'_'
    first = anims[prefix+'Fire'][0]
    fixed = grip(first)
    p = pose(first)
    support = offset+rel(join(p['hand_r'], fixed), p['hand_l'])[3:]
    for action, source in SOURCES.items():
        frames = anims[prefix+source]
        start = frames[0]
        forward = rot(join(pose(start)['hand_r'], grip(start))[3:], [1, 0, 0])
        alignment = between(forward, [0, 1, 0])
        keys = []
        for i, f in enumerate(frames):
            w = 1
            shift = [0, 0, 0]
            if action == 'Reload':
                if model == 'Rifle':
                    w = max(0, 1-i/4, min(1, (i-55)/6))
                else:
                    shift = reload_offset(i, model == 'LongPistol')
                    w = max(0, 1-i/5, min(1, (i-47)/4))
            keys.append(correct(f, fixed, support, w*w*(3-2*w), alignment, shift))
        save('GH_'+model+'_'+action, frames, keys)
