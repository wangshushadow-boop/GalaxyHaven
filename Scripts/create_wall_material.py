"""用 UE PythonScript 构建墙面材质。与 GHWallSurface.h 的固定编号对应。"""

import unreal

EDITOR = unreal.MaterialEditingLibrary
NAME = "M_GHWallSurface"
FOLDER = "/Game/GalaxyHaven/Building"
PATH = FOLDER + "/" + NAME

# 沿用家园的无光照表现。墙面 UV 是局部厘米坐标，缝线用屏幕导数做抗锯齿。
SHADER = """
struct FWallPattern
{
    float hash(float2 p)
    {
        float3 v = frac(p.xyx * float3(.1031, .1030, .0973));
        v += dot(v, v.yzx + 33.33);
        return frac((v.x + v.y) * v.z);
    }
    float noise(float2 p)
    {
        float2 i = floor(p);
        float2 t = frac(p);
        t = t * t * (3 - 2 * t);
        return lerp(lerp(hash(i), hash(i + float2(1, 0)), t.x),
                    lerp(hash(i + float2(0, 1)), hash(i + 1), t.x), t.y);
    }
    float stripe(float d, float radius, float aa)
    {
        return 1 - smoothstep(radius - aa, radius + aa, d);
    }
    float2 seam(float2 p, float2 pitch)
    {
        return abs(frac(p / pitch + .5) - .5) * pitch;
    }
};
FWallPattern m;
float2 p = WallUV.xy;
float aa = clamp(max(fwidth(p.x), fwidth(p.y)) * .55, .035, 3.5);
int kind = int(FinishIndex + .5);
float coarse = m.noise(p * .033);
float grain = m.noise(p * .32);
float fine = (m.hash(floor(p * 2.5)) - .5) * saturate(1 - aa * 2);
float3 c = 0;
if (kind <= 2 || kind == 6)
{
    // 石块、红砖、包铁砖与薄板岩。砖缝错开半砖，岩板边缘随层变化。
    bool brick = kind == 1 || kind == 2;
    bool slate = kind == 6;
    float2 size = brick ? float2(40, 16.25) : slate ? float2(50, 10) : float2(66.6667, 32.5);
    float2 q = p + (grain - .5) * (brick ? .35 : 1.25);
    float row = floor(q.y / size.y);
    q.x += size.x * (brick ? frac(row * .5) : m.hash(float2(row, 17)));
    float2 tile = floor(q / size);
    float2 d = m.seam(q, size);
    float edge = min(d.x, d.y);
    float randomTone = m.hash(tile);
    float3 lo = brick ? float3(.47,.16,.095) : slate ? float3(.14,.23,.30) : float3(.34,.40,.45);
    float3 hi = brick ? float3(.85,.40,.21) : slate ? float3(.35,.45,.52) : float3(.67,.70,.68);
    c = lerp(lo, hi, randomTone * .73 + .27 * coarse);
    float bevel = m.stripe(edge, slate ? .95 : 1.55, aa);
    c += bevel * (frac(q.y / size.y) > .5 ? .12 : -.09);
    c = lerp(c, brick ? float3(.72,.63,.51) : float3(.11,.14,.17),
             m.stripe(edge, slate ? .32 : .69, aa));
    if (kind == 2)
    {
        float2 straps = m.seam(p, float2(100, 65));
        float band = min(straps.x, straps.y);
        c = lerp(c, float3(.17,.21,.23) + .19 * m.stripe(abs(band - 3.2), .38, aa),
                 m.stripe(band, 4, aa));
        c += .38 * m.stripe(length(straps), 1.95, aa);
    }
}
else if (kind == 3 || kind == 5)
{
    // 长木板与木骨灰泥。木纹随板条变化，框架沿横、竖、斜三向布置。
    bool frame = kind == 5;
    float2 grid = m.seam(p, float2(100, 130));
    float diag = abs(grid.x * 1.30 - grid.y) * .61;
    float2 q = frame && grid.x < grid.y ? p.yx : p;
    float2 board = float2(200, 20);
    q.x += frac(floor(q.y / board.y) * .5) * 100;
    float shade = m.hash(floor(q / board));
    float2 uv = q * float2(.031,.51);
    uv.y += 1.2 * m.noise(q * .044) + .40 * sin(uv.x * 2.4);
    float bands = m.noise(uv) * .70 + .30 * m.noise(uv * 2.1);
    c = lerp(float3(.28,.125,.055), float3(.87,.61,.31), .46 * shade + .54 * bands);
    if (frame)
    {
        float beam = max(m.stripe(min(grid.x, grid.y), 6, aa), m.stripe(diag, 3.5, aa));
        c = lerp(float3(.91,.84,.67) * (.91 + .09 * coarse), c * .63, beam);
    }
    else
    {
        float2 d = m.seam(q,board);
        c *= 1 - .67 * m.stripe(min(d.x,d.y), .56, aa);
        c += .10 * m.stripe(abs(d.y - .95), .29, aa);
        c *= 1 - .62 * m.stripe(length(abs(d - float2(4,4))), .64, aa);
    }
}
else if (kind == 4)
{
    // 夯土按压实层次横向分色。
    float h = p.y + 3.7 * m.noise(p * float2(.014,.028)) + .55 * grain;
    float stratum = m.hash(float2(floor(h / 13), 11));
    c = lerp(float3(.62,.34,.18), float3(.90,.70,.46), .64 * stratum + .36 * coarse);
    c *= 1 - .19 * m.stripe(abs(frac(h / 13 + .5) - .5) * 13, .38, aa);
}
else if (kind == 7 || kind == 8)
{
    // 铜包板带铜绿，钢板使用冷色拉丝、板缝和角铆钉。
    bool copper = kind == 7;
    float2 size = copper ? float2(50, 130) : float2(100, 65);
    float2 d = m.seam(p, size);
    float edge = min(d.x, d.y);
    float glint = pow(saturate(.5 + .5 * sin(.044 * p.x + .019 * p.y)), 6);
    float brushed = m.noise(p * float2(.011, 1.65)) - .5;
    c = copper ? lerp(float3(.69,.35,.20), float3(.21,.49,.44),
                       smoothstep(.48, .75, .76 * coarse + .24 * grain)) : float3(.28,.38,.47);
    c += .14 * glint + .07 * brushed + .07 * m.hash(floor(p / size));
    c *= 1 - .72 * m.stripe(edge, .60, aa);
    c += .22 * m.stripe(abs(edge - 1.30), .33, aa);
    float bolt = length(d - float2(4,4));
    c *= 1 - .6 * m.stripe(bolt, 1.55, aa);
    c += .48 * m.stripe(bolt, 1.12, aa);
}
else if (kind == 9)
{
    // 旋转的陶砖与间隔镶嵌的釉面花砖。
    float2 q = float2(p.x+p.y, p.y-p.x);
    float2 tile = floor(q / 20);
    float2 d = m.seam(q,float2(20,20));
    c = frac((tile.x+tile.y)*.5) < .25 ? float3(.15,.42,.44) : float3(.87,.81,.62);
    if (frac(tile.x * .25) < .2 && frac(tile.y * .25) < .2) c = float3(.88,.49,.17);
    c *= .89 + .16 * m.hash(tile);
    c = lerp(c, float3(.14,.20,.21), m.stripe(min(d.x,d.y), .81, aa * 1.41));
}
else
{
    // 交错碎石和菱形金属网。
    float2 q = p + (coarse - .5) * 7;
    q.x += m.hash(float2(floor(q.y / 13),8)) * 25;
    float2 d = m.seam(q,float2(25,13));
    c = lerp(float3(.28,.26,.25),float3(.62,.59,.51),m.hash(floor(q/float2(25,13))));
    c *= 1 - .58 * m.stripe(min(d.x,d.y),1.05,aa);
    float2 wire = m.seam(float2(p.x+p.y,p.y-p.x),float2(20,20));
    c = lerp(c, float3(.14,.19,.23),m.stripe(min(wire.x,wire.y),.85,aa));
}
c = saturate(c + (grain - .5) * .074 + fine * .10);
return c * c * FaceColor.r;
"""


def make_material():
    if unreal.EditorAssetLibrary.does_asset_exist(PATH):
        material = unreal.EditorAssetLibrary.load_asset(PATH)
        EDITOR.delete_all_material_expressions(material)
    else:
        material = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
            NAME, FOLDER, unreal.Material, unreal.MaterialFactoryNew())
    material.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    material.set_editor_property("two_sided", True)
    inputs = {
        "WallUV": unreal.MaterialExpressionTextureCoordinate,
        "FaceColor": unreal.MaterialExpressionVertexColor,
        "FinishIndex": unreal.MaterialExpressionScalarParameter,
    }
    custom = EDITOR.create_material_expression(material, unreal.MaterialExpressionCustom, -420, 0)
    custom.set_editor_property("description", "墙面铺装和材质纹理")
    custom.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    custom.set_editor_property("code", SHADER)
    pins = []
    for name in inputs:
        pin = unreal.CustomInput()
        pin.set_editor_property("input_name", name)
        pins.append(pin)
    custom.set_editor_property("inputs", pins)
    for i, (name, cls) in enumerate(inputs.items()):
        node = EDITOR.create_material_expression(material, cls, -840, i * 220 - 200)
        if cls == unreal.MaterialExpressionScalarParameter:
            node.set_editor_property("parameter_name", name)
        if not EDITOR.connect_material_expressions(node, "", custom, name):
            raise RuntimeError(f"未连接墙面材质输入 {name}")
    if not EDITOR.connect_material_property(custom, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR):
        raise RuntimeError("未连接墙面颜色")
    EDITOR.recompile_material(material)
    if not unreal.EditorAssetLibrary.save_loaded_asset(material):
        raise RuntimeError("保存墙面材质失败")
    unreal.log("GHWallSurface saved")


make_material()
