"""检查 UE 模块依赖和 GameTools 公开接口，不依赖引擎或编译产物。"""
from graphlib import CycleError, TopologicalSorter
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
PRIVATE_DEPS = {GAME: {PLAY}, PLAY: {"GameTools"}, CLIENT: {PLAY}, SERVER: {PLAY}}
MODULES = {name.lower(): name for name in (*PRIVATE_DEPS, "GameTools")}


def build_violations(module, rules, extra=()):
    rules = without_comments(rules)
    errors = []
    private = set()
    for name, args in re.findall(r'\b(\w+)\s*\.\s*Add(?:Range)?\s*\(([^;]+)\)\s*;', rules):
        for part in re.findall(r'"([^"\n]+)"', args):
            target = MODULES.get(part.lower())
            if name == "PrivateDependencyModuleNames" and target:
                private.add(target)
            path = re.split(r'[/\\]', part.lower())
            if name.startswith("Public") and ("private" in path or any(t in MODULES for t in path)):
                errors.append(f"{name} 禁止公开项目私有依赖 {part}")
    if private != PRIVATE_DEPS[module]:
        errors.append(f"{module} 私有项目依赖应为 {PRIVATE_DEPS[module]}，实际 {private}")
    # 动态依赖、搜索路径和 .uproject 也不能指向其他层。
    for ref in [*re.findall(r'"([^"\n]+)"', rules), *extra]:
        path = re.split(r'[/\\]', ref.lower())
        for part in path:
            target = MODULES.get(part)
            if target and target != module and (target not in PRIVATE_DEPS[module] or "private" in path):
                errors.append(f"{module} 禁止依赖 {ref}")
    return errors


_MODULE_CALL = re.compile(
    r'\b(?:LoadModule\w*|GetModule\w*|IsModuleLoaded|ModuleExists|UnloadModule|ReloadModule)'
    r'\s*(?:<[^;{}]*?>\s*)?\(\s*(?:(?:TEXT|FName|FString)\s*\(\s*)*$')
_SCRIPT = re.compile(r'/Script/(\w+)\b', re.I)


def game_violations(source):
    files = [path for name in PRIVATE_DEPS for path in (source / name).rglob("*")
             if path.suffix.lower() in {".h", ".hpp", ".inl", ".cpp", ".cc", ".cxx", ".hh"}]
    headers = {}
    for path in files:
        owner, scope, *parts = path.relative_to(source).parts
        for key in (path.name, "/".join(parts)):
            domains = headers.setdefault(key.lower(), {}).setdefault((owner, scope), set())
            if len(parts) > 1:
                domains.add(parts[0])
    server = TopologicalSorter()
    errors = []
    for path in sorted(files):
        file = path.relative_to(source)
        module, scope = file.parts[:2]
        # 工程内依赖都由 PrivateDependencyModuleNames 声明，不得从 Public 重新导出。
        allowed = PRIVATE_DEPS[module] if scope != "Public" else set()
        code = without_comments(path.read_text(encoding="utf-8-sig"))
        for line, row in enumerate(code.splitlines(), 1):
            include = re.match(r'\s*#\s*include\s*[<"]([^>"]+)', row)
            if include:
                target = posixpath.normpath(include[1].replace("\\", "/")).lower()
                parts = target.split("/")
                owner = next((MODULES[t] for t in parts if t in MODULES), None)
                candidates = headers.get(target) or headers.get(parts[-1], {})
                if not owner and len(candidates) == 1:
                    owner = next(iter(candidates))[0]
                private = (owner, "Private") in candidates or "private" in parts
                if owner and ((owner != module and owner not in allowed) or
                              (private and (scope == "Public" or owner != module))):
                    errors.append(f"{file}:{line} 禁止引用 {owner} 的 {include[1]}")
                # 按头文件实际归属检查专服业务目录，排除同目录引用及无法消歧的短文件名。
                if module == owner == SERVER and scope == "Private" and len(file.parts) > 3:
                    domains = candidates.get((SERVER, scope), set())
                    if len(domains) == 1 and file.parts[2] not in domains:
                        server.add(file.parts[2], *domains)
                continue
            for ref in re.finditer(r'\b(\w+)_API\b', _LITERAL.sub('', row)):
                owner = MODULES.get(ref[1].lower())
                if owner and owner != module and owner not in allowed:
                    errors.append(f"{file}:{line} 禁止直接依赖 {owner}")
        # 只检查模块调用和 UE 对象路径。普通日志或标签出现同名字符串不产生依赖。
        for literal in _LITERAL.finditer(code):
            value = literal[0][1:-1]
            targets = _SCRIPT.findall(value)
            if value.lower() in MODULES and _MODULE_CALL.search(code[:literal.start()]):
                targets.append(value)
            for name in targets:
                owner = MODULES.get(name.lower())
                if owner and owner != module and owner not in allowed:
                    line = code.count('\n', 0, literal.start()) + 1
                    errors.append(f"{file}:{line} 禁止按名称引用 {owner}")
    try:
        server.prepare()
    except CycleError as cycle:
        errors.append("专服目录循环依赖 " + " → ".join(reversed(cycle.args[1])))
    return errors


# 仅看 include 会漏掉指针、前置声明以及通过宏引入的 UE 类型。
# 按 UE 类型前缀 + 大写开头的单词识别，保留一般名称、缩写和全大写常量。
_ENGINE = re.compile(
    r'\b(?:[AEFIUST]?GH(?:[A-Z_]\w*)?|GalaxyHaven\w*|GALAXYHAVEN\w*|godot|godot_\w*|UE|UE_\w*|'
    r'UCLASS|USTRUCT|UPROPERTY|UENUM|UFUNCTION|UINTERFACE|UDELEGATE|UPARAM|UMETA|GENERATED_\w*BODY|'
    r'[AEFIUST][A-Z][a-z]\w*|T\w*ObjectPtr|FCString|FTSTicker\w*|ESPMode)\b')
_INCLUDE = re.compile(r'\s*#\s*include\b\s*(.*)')
_HEADER = re.compile(r'"([^"]+)"|<([^>]+)>')
# 跨平台按 C++20 标准头检查，不能依赖宿主机的编译器搜索路径。
_SYSTEM = {f'<{name}>' for name in """
algorithm any array atomic barrier bit bitset cassert cctype cerrno cfenv cfloat charconv chrono
cinttypes climits clocale cmath codecvt compare complex concepts condition_variable coroutine csetjmp csignal
cstdarg cstddef cstdint cstdio cstdlib cstring ctime cuchar cwchar cwctype deque exception execution
filesystem format forward_list fstream functional future initializer_list iomanip ios iosfwd iostream
istream iterator latch limits list locale map memory memory_resource mutex new numbers numeric optional
ostream queue random ranges ratio regex scoped_allocator semaphore set shared_mutex source_location
span sstream stack stdexcept stop_token streambuf string string_view strstream syncstream system_error
thread tuple type_traits typeindex typeinfo unordered_map unordered_set utility valarray variant vector version
assert.h complex.h ctype.h errno.h fenv.h float.h inttypes.h iso646.h limits.h locale.h math.h setjmp.h
signal.h stdalign.h stdarg.h stdbool.h stddef.h stdint.h stdio.h stdlib.h string.h tgmath.h time.h
uchar.h wchar.h wctype.h
""".split()}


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
                if target in _SYSTEM:
                    continue
                if local := _HEADER.fullmatch(target):
                    if include / (local[1] or local[2]) in headers or (local[1] and path.parent / local[1] in headers):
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
            (header.parent / 'base.h').write_text(
                '#include <cstdint>\n#include <math.h>\n#include <concepts>\n#include <source_location>\n'
                'struct WorkTicket; struct FFTPlan; struct Frame; constexpr auto limit = UINT32_MAX;\n')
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
                        '#include <missingheader>', '#include <gametools/math/missing.hpp>', '#include HEADER',
                        'struct FGHJournal;', 'struct FWorkTicket;', 'using Hit = FHitResult;',
                        'void visit(const UWorld*);', 'class UPrimitiveComponent;', 'FGameplayTag tag;',
                        'UNetConnection* link;', 'using Text = FCString;', 'using Point = godot::Vector3;'):
                with self.subTest(bad=bad):
                    header.write_text(valid + bad)
                    self.assertIn('value.hpp:5:', '\n'.join(tools_violations(root)))
