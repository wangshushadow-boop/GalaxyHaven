"""检查 UE 模块依赖和 GameTools 公开接口，不依赖引擎或编译产物。"""
from pathlib import Path
import posixpath
import re
import tempfile
import unittest


_LITERAL = re.compile(r""""(?:\\.|[^"\\\n])*"|'(?:\\.|[^'\\\n])+'""")
_COMMENTS = re.compile(_LITERAL.pattern + r'|//[^\n]*|/\*[\s\S]*?\*/')


def without_comments(text: str) -> str:
    """保留字符串、include 路径和行号。注释两侧的标识符不能拼接。"""
    return _COMMENTS.sub(lambda m: ' ' + '\n' * m[0].count('\n') if m[0].startswith('/') else m[0], text)


# UE 的 include 常省去模块名和 Public/Private。按真实文件归属检查，覆盖仅在测试中编译的代码。
GAME, PLAY, CLIENT, SERVER = "GalaxyHaven", "GalaxyHavenGameplay", "GalaxyHavenClient", "GalaxyHavenServer"
ALLOWED = {GAME: {PLAY}, PLAY: {"GameTools"}, CLIENT: {PLAY}, SERVER: {PLAY}}
MODULES = {name.lower(): name for name in (*ALLOWED, "GameTools")}


def game_violations(source):
    files = [path for name in ALLOWED for path in (source / name).rglob("*")
             if path.suffix.lower() in {".h", ".hpp", ".inl", ".cpp", ".cc", ".cxx", ".hh"}]
    headers = {}
    for path in files:
        owner, scope, *parts = path.relative_to(source).parts
        for key in (path.name, "/".join(parts)):
            headers.setdefault(key.lower(), set()).add((owner, scope))
    errors = []
    for path in sorted(files):
        file = path.relative_to(source)
        module = file.parts[0]
        code = without_comments(path.read_text(encoding="utf-8-sig"))
        for line, row in enumerate(code.splitlines(), 1):
            include = re.match(r'\s*#\s*include\s*[<"]([^>"]+)', row)
            if include:
                target = posixpath.normpath(include[1].replace("\\", "/")).lower()
                parts = target.split("/")
                owner = next((MODULES[t] for t in parts if t in MODULES), None)
                candidates = headers.get(target) or headers.get(parts[-1], set())
                if not owner and len(candidates) == 1:
                    owner = next(iter(candidates))[0]
                if not owner or owner == module:
                    continue
                if owner not in ALLOWED[module] or (owner, "Private") in candidates or "private" in parts:
                    errors.append(f"{file}:{line} 禁止引用 {owner} 的 {include[1]}")
            else:
                # 导出宏和按名称加载模块均可绕开直接 include。
                for ref in re.finditer(r'\b(GALAXYHAVEN(?:GAMEPLAY|CLIENT|SERVER)?)_API\b|"(GalaxyHaven(?:Client|Server|Gameplay))"', row):
                    owner = MODULES[(ref[1] or ref[2]).lower()]
                    if owner != module and owner not in ALLOWED[module]:
                        errors.append(f"{file}:{line} 禁止直接依赖 {owner}")
    return errors


# 仅看 include 会漏掉指针、前置声明以及通过宏引入的 UE 类型。
_ENGINE = re.compile(
    r'\b(?:[AEFIUST]?GH(?:[A-Z_]\w*)?|GalaxyHaven\w*|GALAXYHAVEN\w*|godot|godot_\w*|UE|UE_\w*|'
    r'UCLASS|USTRUCT|UPROPERTY|UENUM|UFUNCTION|GENERATED_BODY|UObject|UWorld|UActorComponent|'
    r'AActor|APawn|ACharacter|APlayerController|FVector\w*|FIntVector|FBox|FRotator|FQuat|FTransform|'
    r'FString|FName|FText|TArray|TMap|TSet|TOptional|TConstArrayView|T\w*ObjectPtr)\b')
_INCLUDE = re.compile(r'\s*#\s*include\b\s*(.*)')
_SYSTEM = re.compile(r'<(?:(?!godot|unreal)[a-z][a-z0-9_]*|(?:assert|ctype|errno|fenv|float|inttypes|limits|locale|math|'
                     r'setjmp|signal|stdarg|stddef|stdint|stdio|stdlib|string|time|uchar|wchar|wctype)\.h)>')


def tools_violations(root: Path) -> list[str]:
    # CMake 安装 modules/<名称>/include 整棵目录。私有实现和第三方源码不属于公开接口。
    headers = {p for p in root.glob('modules/*/include/**/*') if p.is_file()}
    if not headers:
        return ['modules/*/include:1: 未找到 GameTools 公开头，请检查依赖目录']
    errors = []
    manifest = root / 'cmake/Modules.cmake'
    if manifest.is_file():
        modules = {p.relative_to(root).parts[1] for p in headers}
        for number, line in enumerate(manifest.read_text(encoding='utf-8-sig').splitlines(), 1):
            match = re.match(r'\s*gametools_module\s*\(\s*(\w+)', line)
            if match and match[1].lower() not in modules:
                errors.append(f'cmake/Modules.cmake:{number}: {match[1]} 缺少公开头')
    for path in sorted(headers):
        include = root.joinpath(*path.relative_to(root).parts[:3])
        for number, line in enumerate(without_comments(path.read_text(encoding='utf-8-sig')).splitlines(), 1):
            directive = _INCLUDE.match(line)
            if directive:
                target = directive[1].strip()
                if _SYSTEM.fullmatch(target):
                    continue
                name = target.strip('<>"')
                if include / name in headers or (target.startswith('"') and path.parent / name in headers):
                    continue
                detail = f'公开头引用外部、私有或缺失头 {target}'
            elif match := _ENGINE.search(_LITERAL.sub('', line)):
                detail = f'公开接口泄漏引擎或游戏类型 {match[0]}'
            else:
                continue
            errors.append(f'{path.relative_to(root).as_posix()}:{number}: {detail}')
    return errors


class ToolsBoundaryTest(unittest.TestCase):
    def test_public_api(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            self.assertTrue(tools_violations(root))
            header = root / 'modules/math/include/gametools/math/value.hpp'
            header.parent.mkdir(parents=True)
            (header.parent / 'base.h').write_text('#include <cstdint>\n')
            valid = ('/* AActor\n#include <Engine/World.h> */\n# include "gametools/math/base.h"\n'
                     'const char* url = "https://example.org/FVector"; // GH::Stock\n')
            header.write_text(valid)
            manifest = root / 'cmake/Modules.cmake'
            manifest.parent.mkdir()
            manifest.write_text('gametools_module(Craft recipe.cpp)')
            self.assertIn('Modules.cmake:1:', '\n'.join(tools_violations(root)))
            manifest.write_text('gametools_module(Math value.cpp)')
            self.assertEqual(tools_violations(root), [])
            for bad in ('# include "CoreMinimal.h"', '#include <godot_cpp/classes/node.hpp>',
                        '#include "Inventory/GHStock.h"', '#include <SafeInt.hpp>',
                        '#include <gametools/math/missing.hpp>', 'struct FGHJournal;',
                        'void visit(const UWorld*);', 'using Point = godot::Vector3;'):
                with self.subTest(bad=bad):
                    header.write_text(valid + bad)
                    self.assertIn('value.hpp:5:', '\n'.join(tools_violations(root)))
