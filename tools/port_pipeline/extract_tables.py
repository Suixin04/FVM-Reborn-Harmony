#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
FVM-Reborn → HarmonyOS 移植管线 Phase 1A：全量静态数据表抽取。

从只读上游（同根同源 Fork 仓库根目录；若旧布局存在 third_party/FVM-Reborn 也自动兼容）
的 GML 初始化脚本中解析全部静态配置，输出标准 JSON 到
entry/src/main/resources/rawfile/data/：

  cards.json        86 张卡（0/1/2 转形态 × 17 星 hp/cost/atk/range/cooldown/cycle）
  enemies.json      172 种敌人
  bosses.json       43 种 BOSS
  maps.json         9 张大地图及全部关卡节点
  weapons.json      18 武器 + 18 宝石
  attires.json      时装（卡片时装 + 玩家时装）
  cookbooks.json    食神谱
  tasks.json        任务（主线/支线/挑战）
  shop.json         商店/营地商店商品
  info_island.json  情报岛图鉴（卡牌/关卡/敌人描述整合）
  level_data/**     上游关卡 JSON 逐字节复制（含末尾 NUL，保证哈希一致）
  level_hashes.json 与 gen_level_hashes.py / LevelIntegrity.h 完全一致的双 32 位哈希
  manifest.json     表计数 + 2040 精灵→15 TextureGroup 映射 + 80 音频清单

纯 Python 3 标准库实现，/usr/bin/python3 可直接运行。
上游目录严格只读；本脚本只写 rawfile/data/ 下的生成产物。
上游根探测：优先 <repo>/third_party/FVM-Reborn（含 FVM-reborn.yyp），否则回退 <repo>/。

用法：
  python3 tools/port_pipeline/extract_tables.py
"""

import json
import math
import os
import shutil
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
UPSTREAM = (os.path.join(ROOT, "third_party", "FVM-Reborn")
            if os.path.isfile(os.path.join(ROOT, "third_party", "FVM-Reborn", "FVM-reborn.yyp"))
            else ROOT)
SCRIPTS = os.path.join(UPSTREAM, "scripts")
LEVEL_SRC = os.path.join(UPSTREAM, "datafiles", "level_data")
OUT_DIR = os.path.join(ROOT, "entry", "src", "main", "resources", "rawfile", "data")


class GmlError(Exception):
    pass


# ---------------------------------------------------------------------------
# GML 词法分析：// 与 /* */ 注释、双引号字符串（转义 + 字面换行）、
# 数字（含 0x / $ 十六进制）、标识符、标点。
# ---------------------------------------------------------------------------

_STR_ESCAPES = {
    "n": "\n", "r": "\r", "t": "\t", "\\": "\\", '"': '"', "'": "'",
    "0": "\0", "a": "\a", "b": "\b", "f": "\f", "v": "\v",
}


def tokenize(text):
    """返回 token 列表：(kind, value, line)，kind ∈ {'str','num','id','punct'}。"""
    toks = []
    i, n, line = 0, len(text), 1
    while i < n:
        c = text[i]
        if c in " \t\r\n":
            if c == "\n":
                line += 1
            i += 1
            continue
        if text.startswith("//", i):
            j = text.find("\n", i)
            i = n if j < 0 else j
            continue
        if text.startswith("/*", i):
            j = text.find("*/", i + 2)
            if j < 0:
                raise GmlError("line %d: 未闭合的块注释" % line)
            line += text.count("\n", i, j)
            i = j + 2
            continue
        if c == '"':
            i += 1
            buf = []
            while i < n:
                ch = text[i]
                if ch == "\\":
                    if i + 1 >= n:
                        raise GmlError("line %d: 字符串末尾悬空转义" % line)
                    nxt = text[i + 1]
                    if nxt == "u" and i + 5 < n:
                        try:
                            buf.append(chr(int(text[i + 2:i + 6], 16)))
                            i += 6
                            continue
                        except ValueError:
                            pass
                    buf.append(_STR_ESCAPES.get(nxt, nxt))
                    if nxt == "\n":
                        line += 1
                    i += 2
                    continue
                if ch == '"':
                    i += 1
                    break
                if ch == "\n":
                    line += 1  # GML 允许字符串内字面换行
                buf.append(ch)
                i += 1
            else:
                raise GmlError("line %d: 未闭合的字符串" % line)
            toks.append(("str", "".join(buf), line))
            continue
        if c.isdigit() or (c == "." and i + 1 < n and text[i + 1].isdigit()):
            j = i
            if c == "0" and i + 1 < n and text[i + 1] in "xX":
                j = i + 2
                while j < n and text[j] in "0123456789abcdefABCDEF":
                    j += 1
                toks.append(("num", int(text[i:j], 16), line))
                i = j
                continue
            while j < n and (text[j].isdigit() or text[j] == "."):
                j += 1
            if j < n and text[j] in "eE":
                k = j + 1
                if k < n and text[k] in "+-":
                    k += 1
                if k < n and text[k].isdigit():
                    j = k
                    while j < n and text[j].isdigit():
                        j += 1
            lit = text[i:j]
            toks.append(("num", float(lit) if ("." in lit or "e" in lit or "E" in lit) else int(lit), line))
            i = j
            continue
        if c == "$" and i + 1 < n and text[i + 1] in "0123456789abcdefABCDEF":
            j = i + 1
            while j < n and text[j] in "0123456789abcdefABCDEF":
                j += 1
            toks.append(("num", int(text[i + 1:j], 16), line))
            i = j
            continue
        if c.isalpha() or c == "_":
            j = i
            while j < n and (text[j].isalnum() or text[j] == "_"):
                j += 1
            toks.append(("id", text[i:j], line))
            i = j
            continue
        toks.append(("punct", c, line))
        i += 1
    return toks


# ---------------------------------------------------------------------------
# GML 表达式解析：字符串/数字/布尔/noone/undefined、裸标识符（spr_xxx 等资产名
# 与 ATTACK_TYPE.SHOOTER 枚举点号路径）转字符串、struct/array 字面量（允许尾随
# 逗号）、括号、一元 +/-/!、二元 + - * /（浮点结果贴近整数时归一为整数帧值）。
# ---------------------------------------------------------------------------

_CONSTANTS = {"true": True, "false": False, "noone": -4, "undefined": None, "pi": math.pi}


def _snap(v):
    if isinstance(v, float) and math.isfinite(v) and abs(v - round(v)) < 1e-9:
        return int(round(v))
    return v


def _arith(op, a, b):
    if op == "+":
        if isinstance(a, str) and isinstance(b, str):
            return a + b
        return _snap(a + b)
    if op == "-":
        return _snap(a - b)
    if op == "*":
        return _snap(a * b)
    if op == "/":
        if b == 0:
            raise GmlError("除零")
        return _snap(a / b)
    raise GmlError("不支持的运算符 %r" % op)


class Parser(object):
    def __init__(self, toks, start=0):
        self.toks = toks
        self.i = start

    def peek(self, off=0):
        j = self.i + off
        return self.toks[j] if j < len(self.toks) else (None, None, -1)

    def at_punct(self, v):
        k, val, _ = self.peek()
        return k == "punct" and val == v

    def take(self):
        t = self.peek()
        if t[0] is None:
            raise GmlError("意外的输入结尾")
        self.i += 1
        return t

    def expect_punct(self, v):
        k, val, line = self.take()
        if k != "punct" or val != v:
            raise GmlError("line %d: 期望 %r，得到 %r" % (line, v, val))

    def parse_expr(self):
        left = self.parse_mul()
        while True:
            k, v, _ = self.peek()
            if k == "punct" and v in ("+", "-"):
                self.take()
                left = _arith(v, left, self.parse_mul())
            else:
                return left

    def parse_mul(self):
        left = self.parse_unary()
        while True:
            k, v, _ = self.peek()
            if k == "punct" and v in ("*", "/"):
                self.take()
                left = _arith(v, left, self.parse_unary())
            else:
                return left

    def parse_unary(self):
        k, v, _ = self.peek()
        if k == "punct" and v in ("-", "+", "!"):
            self.take()
            val = self.parse_unary()
            if v == "-":
                return _snap(-val)
            if v == "+":
                return val
            return not val
        return self.parse_primary()

    def parse_primary(self):
        k, v, line = self.take()
        if k in ("str", "num"):
            return v
        if k == "id":
            name = v
            while self.at_punct("."):
                self.take()
                k2, v2, line2 = self.take()
                if k2 != "id":
                    raise GmlError("line %d: 点号后期望标识符" % line2)
                name += "." + v2
            if name in _CONSTANTS:
                return _CONSTANTS[name]
            if self.at_punct("("):
                raise GmlError("line %d: 数据字面量中不支持函数调用 %s(...)" % (line, name))
            return name  # 裸标识符（spr_/obj_/mus_/枚举路径）→ 字符串名
        if k == "punct" and v == "{":
            return self.parse_struct_body()
        if k == "punct" and v == "[":
            return self.parse_array_body()
        if k == "punct" and v == "(":
            val = self.parse_expr()
            self.expect_punct(")")
            return val
        raise GmlError("line %d: 无法解析的 token %r" % (line, v))

    def parse_struct_body(self):
        obj = {}
        while not self.at_punct("}"):
            k, v, line = self.take()
            if k == "str":
                key = v
            elif k == "id":
                key = v
            elif k == "num":
                key = str(v)
            else:
                raise GmlError("line %d: 非法 struct 键 %r" % (line, v))
            self.expect_punct(":")
            if key in obj:
                raise GmlError("line %d: struct 键重复 %r" % (line, key))
            obj[key] = self.parse_expr()
            if self.at_punct(","):
                self.take()
                continue
            break
        self.expect_punct("}")
        return obj

    def parse_array_body(self):
        arr = []
        while not self.at_punct("]"):
            arr.append(self.parse_expr())
            if self.at_punct(","):
                self.take()
                continue
            break
        self.expect_punct("]")
        return arr


def extract_calls(text, func_names):
    """扫描全文，抽取指定注册函数的调用实参（跳过函数定义与注释）。

    返回 [(func_name, [arg_values...]), ...]，保持源码顺序。
    """
    toks = tokenize(text)
    calls = []
    i, n = 0, len(toks)
    while i < n:
        k, v, _ = toks[i]
        if k == "id" and v in func_names and i + 1 < n and toks[i + 1][:2] == ("punct", "("):
            prev = toks[i - 1] if i > 0 else None
            if prev and prev[0] == "id" and prev[1] == "function":
                i += 1
                continue  # 函数定义，不是调用
            p = Parser(toks, i + 2)
            args = []
            if not p.at_punct(")"):
                while True:
                    args.append(p.parse_expr())
                    if p.at_punct(","):
                        p.take()
                        if p.at_punct(")"):
                            break  # 尾随逗号
                        continue
                    break
            p.expect_punct(")")
            calls.append((v, args))
            i = p.i
            continue
        i += 1
    return calls


def read_gml(rel):
    with open(os.path.join(SCRIPTS, rel), encoding="utf-8") as f:
        return f.read()


def register_entries(text, func, id_first=True):
    """register_xxx("id", {...}) → [{'id': id, **data}]，保持源码顺序。"""
    out = []
    seen = set()
    for name, args in extract_calls(text, {func}):
        if len(args) != 2:
            raise GmlError("%s 期望 2 个实参，得到 %d" % (func, len(args)))
        cid, data = args
        if not isinstance(cid, str):
            raise GmlError("%s 首参应为字符串 id，得到 %r" % (func, cid))
        if not isinstance(data, dict):
            raise GmlError("%s(%s) 第二参应为 struct" % (func, cid))
        if cid in seen:
            raise GmlError("%s 重复注册 id %r" % (func, cid))
        seen.add(cid)
        entry = {"id": cid}
        entry.update(data)
        out.append(entry)
    return out


# ---------------------------------------------------------------------------
# 宽松 JSON（.yyp / .yy 带尾随逗号）：字符串感知地剔除尾随逗号后标准解析。
# ---------------------------------------------------------------------------

def loads_lenient_json(text):
    out = []
    i, n = 0, len(text)
    in_str = esc = False
    while i < n:
        c = text[i]
        if in_str:
            out.append(c)
            if esc:
                esc = False
            elif c == "\\":
                esc = True
            elif c == '"':
                in_str = False
            i += 1
            continue
        if c == '"':
            in_str = True
            out.append(c)
            i += 1
            continue
        if c == ",":
            j = i + 1
            while j < n and text[j] in " \t\r\n":
                j += 1
            if j < n and text[j] in "}]":
                i += 1
                continue
        out.append(c)
        i += 1
    return json.loads("".join(out))


def read_yy(rel_path):
    with open(os.path.join(UPSTREAM, rel_path), encoding="utf-8") as f:
        return loads_lenient_json(f.read())


# ---------------------------------------------------------------------------
# 关卡哈希：与上游 tools/gen_level_hashes.py / GML level_integrity /
# C++ engine/LevelIntegrity.h 逐位一致（跳过空白、尾部 NUL 不计入、混入字节数）。
# ---------------------------------------------------------------------------

MASK = 0xFFFFFFFF
SEED1 = 0x811C9DC5
SEED2 = 0x9E3779B9
SKIP = (0x20, 0x09, 0x0A, 0x0D)


def rotl32(x, n):
    x &= MASK
    return ((x << n) | (x >> (32 - n))) & MASK


def level_hash(data):
    end = len(data)
    while end > 0 and data[end - 1] == 0:
        end -= 1
    h1, h2, count = SEED1, SEED2, 0
    for b in data[:end]:
        if b in SKIP:
            continue
        count += 1
        h1 = (h1 ^ b) & MASK
        h1 = rotl32(h1, 13)
        h1 = (h1 + (h1 << 5) + 0x7F4A7C15) & MASK
        h2 = (h2 + b + 0x165667B1) & MASK
        h2 = (h2 ^ (h2 >> 15)) & MASK
        h2 = (h2 * 3 + 0x85EBCA6B) & MASK
    h1 = (h1 + count) & MASK
    h2 = (h2 ^ count) & MASK
    return "%08x%08x" % (h1, h2)


def iter_upstream_level_files():
    """与 gen_level_hashes.py 相同口径：*.json（大小写不敏感），键含 level_data/ 前缀。"""
    for dirpath, _dirnames, filenames in os.walk(LEVEL_SRC):
        for name in sorted(filenames):
            if not name.lower().endswith(".json"):
                continue
            full = os.path.join(dirpath, name)
            rel = os.path.relpath(full, LEVEL_SRC).replace("\\", "/")
            yield full, "level_data/" + rel


def parse_upstream_level_hashes():
    """解析 scripts/level_hashes/level_hashes.gml 中 global.lvl_hash_tbl = {...}。"""
    toks = tokenize(read_gml("level_hashes/level_hashes.gml"))
    for i, (k, v, _) in enumerate(toks):
        if k == "id" and v == "lvl_hash_tbl":
            p = Parser(toks, i + 1)
            p.expect_punct("=")
            p.expect_punct("{")
            table = p.parse_struct_body()
            if not all(isinstance(x, str) for x in table.values()):
                raise GmlError("level_hashes.gml 哈希值应为字符串")
            return table
    raise GmlError("level_hashes.gml 中未找到 lvl_hash_tbl")


# ---------------------------------------------------------------------------
# 各表抽取
# ---------------------------------------------------------------------------

def extract_cards():
    entries = []
    seen = set()
    anomalies = []
    for _fn, args in extract_calls(read_gml("cards_init/cards_init.gml"), {"register_plant_lite"}):
        cid, shapes = args
        if not isinstance(cid, str) or not isinstance(shapes, list):
            raise GmlError("register_plant_lite(%r) 参数类型异常" % cid)
        if cid in seen:
            raise GmlError("卡牌重复注册 %r" % cid)
        seen.add(cid)
        for s in shapes:
            for key in ("hp", "cost", "atk", "range", "cooldown", "cycle"):
                arr = s.get(key)
                if not isinstance(arr, list) or len(arr) < 17:
                    raise GmlError("卡牌 %s shape %s 的 %s 应为 ≥17 星数组" % (cid, s.get("shape"), key))
                if len(arr) > 17:
                    # 上游数据瑕疵（如 double_water_pipe/ventilation_fan 二转 cost 多写一个元素）。
                    # 原版 add_plant_upgrade_lite 只读取 [0..16]，此处忠实保留原始数组并记录。
                    anomalies.append({
                        "table": "cards", "id": cid, "shape": s.get("shape"),
                        "field": key, "length": len(arr),
                        "note": "上游数组超过 17 星，运行时仅取前 17 项，忠实保留",
                    })
        entries.append({"id": cid, "shapes": shapes})
    return entries, anomalies


def extract_info_island():
    cards = {}
    for _fn, args in extract_calls(read_gml("info_island_init/info_island_init.gml"),
                                   {"register_card_info_island"}):
        cid, desc = args
        cards[cid] = desc
    levels = {}
    for _fn, args in extract_calls(read_gml("levels_init/levels_init.gml"),
                                   {"register_level_info_island"}):
        lid, data = args
        levels[lid] = data
    enemies = {}
    for _fn, args in extract_calls(read_gml("enemy_info_island_init/enemy_info_island_init.gml"),
                                   {"register_enemy_info_island"}):
        eid, desc = args
        enemies[eid] = desc
    return {"cards": cards, "levels": levels, "enemies": enemies}


def copy_levels_and_hash():
    """逐字节复制关卡 JSON（保留末尾 NUL），计算哈希并与上游 GML 表比对。"""
    dst_root = os.path.join(OUT_DIR, "level_data")
    if os.path.isdir(dst_root):
        shutil.rmtree(dst_root)  # 仅清理本管线生成目录，保证与上游严格一致
    hashes = {}
    total_bytes = 0
    for full, key in iter_upstream_level_files():
        with open(full, "rb") as f:
            raw = f.read()
        rel = key[len("level_data/"):]
        dst = os.path.join(dst_root, rel)
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        with open(dst, "wb") as f:
            f.write(raw)
        with open(dst, "rb") as f:
            if f.read() != raw:
                raise GmlError("关卡复制后字节不一致：%s" % key)
        hashes[key] = level_hash(raw)
        total_bytes += len(raw)
    hashes = dict(sorted(hashes.items()))

    upstream = parse_upstream_level_hashes()
    diffs = []
    for key in sorted(set(hashes) | set(upstream)):
        a, b = hashes.get(key), upstream.get(key)
        if a != b:
            diffs.append((key, a, b))
    return hashes, diffs, total_bytes


def build_manifest(counts, level_count, level_bytes, card_anomalies):
    yyp = read_yy("FVM-reborn.yyp")
    resources = yyp["resources"]
    by_kind = {}
    for r in resources:
        kind = r["id"]["path"].split("/", 1)[0]
        by_kind.setdefault(kind, []).append(r["id"])

    texture_groups = [g["name"] for g in yyp.get("TextureGroups", [])]
    audio_groups = [g["name"] for g in yyp.get("AudioGroups", [])]

    sprite_to_group = {}
    for sid in sorted(by_kind.get("sprites", []), key=lambda x: x["name"]):
        yy = read_yy(sid["path"])
        grp = yy.get("textureGroupId") or {}
        gname = grp.get("name")
        if gname not in texture_groups:
            raise GmlError("精灵 %s 的纹理组 %r 不在 .yyp TextureGroups 中" % (sid["name"], gname))
        sprite_to_group[sid["name"]] = gname
    group_counts = {g: 0 for g in texture_groups}
    for g in sprite_to_group.values():
        group_counts[g] += 1

    audio = []
    for snd in sorted(by_kind.get("sounds", []), key=lambda x: x["name"]):
        yy = read_yy(snd["path"])
        audio.append({
            "name": snd["name"],
            "source": snd["path"].rsplit("/", 1)[0] + "/" + yy["soundFile"],
            "file": yy["soundFile"],
            "audio_group": (yy.get("audioGroupId") or {}).get("name", "audiogroup_default"),
            "duration": yy.get("duration", 0.0),
            "volume": yy.get("volume", 1.0),
            "sample_rate": yy.get("sampleRate", 44100),
        })

    anomalies = list(card_anomalies)
    anomalies.append({
        "table": "level_data", "id": "tower/tower-19-2.json",
        "note": "上游 JSON 含尾随逗号（GameMaker json_decode 容忍），逐字节保留，解析需宽松口径",
    })
    anomalies.append({
        "table": "level_data", "id": "请不要修改这个文件夹中的文件",
        "note": "上游目录中的非 JSON 标记文件（0 字节），不属于关卡，未复制；关卡 JSON 实为 %d 个" % level_count,
    })

    return {
        "generator": "tools/port_pipeline/extract_tables.py",
        "upstream": "FVM-Reborn v3.2.0 (Spring-SG/FVM-Reborn, GPL-3.0 / CC BY-NC-SA; same-root fork or legacy third_party/FVM-Reborn)",
        "counts": counts,
        "upstream_anomalies": anomalies,
        "level_data": {"files": level_count, "total_bytes": level_bytes},
        "yyp": {
            "total_resources": len(resources),
            "by_kind": {k: len(v) for k, v in sorted(by_kind.items())},
            "included_files": len(yyp.get("IncludedFiles", [])),
        },
        "texture_groups": [{"name": g, "sprites": group_counts[g]} for g in texture_groups],
        "sprite_to_group": sprite_to_group,
        "audio_groups": audio_groups,
        "audio": audio,
    }


def write_json(name, obj):
    path = os.path.join(OUT_DIR, name)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        json.dump(obj, f, ensure_ascii=False, indent=2)
        f.write("\n")
    return path


def main():
    if not os.path.isdir(UPSTREAM):
        print("找不到上游目录：%s" % UPSTREAM, file=sys.stderr)
        return 2
    os.makedirs(OUT_DIR, exist_ok=True)

    cards, card_anomalies = extract_cards()
    enemies = register_entries(read_gml("enemy_init/enemy_init.gml"), "register_enemy")
    bosses = register_entries(read_gml("boss_init/boss_init.gml"), "register_boss")
    maps = register_entries(read_gml("maps_init/maps_init.gml"), "register_map")
    weapons = register_entries(read_gml("weapons_init/weapons_init.gml"), "register_weapon")
    gems = register_entries(read_gml("weapons_init/weapons_init.gml"), "register_gem")
    attires = register_entries(read_gml("attire_init/attire_init.gml"), "register_attire")
    cookbooks = register_entries(read_gml("cookbook_init/cookbook_init.gml"), "register_cookbook")
    tasks = register_entries(read_gml("task_init/task_init.gml"), "register_task")
    goods = register_entries(read_gml("shop_init/shop_init.gml"), "register_goods")
    info = extract_info_island()

    hashes, diffs, level_bytes = copy_levels_and_hash()
    if diffs:
        print("level_hashes 与上游 GML 表存在 %d 处差异：" % len(diffs), file=sys.stderr)
        for key, a, b in diffs[:20]:
            print("  %s: 本地=%s 上游=%s" % (key, a, b), file=sys.stderr)
        return 1

    map_nodes = sum(len(m.get("levels_data", [])) for m in maps)
    counts = {
        "cards": len(cards),
        "card_shapes": sum(len(c["shapes"]) for c in cards),
        "enemies": len(enemies),
        "bosses": len(bosses),
        "maps": len(maps),
        "map_level_nodes": map_nodes,
        "weapons": len(weapons),
        "gems": len(gems),
        "attires": len(attires),
        "cookbooks": len(cookbooks),
        "tasks": len(tasks),
        "shop_goods": len(goods),
        "info_island_cards": len(info["cards"]),
        "info_island_levels": len(info["levels"]),
        "info_island_enemies": len(info["enemies"]),
        "level_files": len(hashes),
    }
    manifest = build_manifest(counts, len(hashes), level_bytes, card_anomalies)

    write_json("cards.json", {"cards": cards})
    write_json("enemies.json", {"enemies": enemies})
    write_json("bosses.json", {"bosses": bosses})
    write_json("maps.json", {"maps": maps})
    write_json("weapons.json", {"weapons": weapons, "gems": gems})
    write_json("attires.json", {"attires": attires})
    write_json("cookbooks.json", {"cookbooks": cookbooks})
    write_json("tasks.json", {"tasks": tasks})
    write_json("shop.json", {"goods": goods})
    write_json("info_island.json", info)
    write_json("level_hashes.json", hashes)
    write_json("manifest.json", manifest)

    print("抽取完成 → %s" % os.path.relpath(OUT_DIR, ROOT))
    for k, v in counts.items():
        print("  %-20s %d" % (k, v))
    print("  %-20s %d（与上游 level_hashes.gml 比对 0 差异，合计 %d 字节）"
          % ("level_hashes", len(hashes), level_bytes))
    print("  %-20s %d 精灵 → %d 纹理组" % ("sprite_to_group",
          len(manifest["sprite_to_group"]), len(manifest["texture_groups"])))
    print("  %-20s %d" % ("audio", len(manifest["audio"])))
    for a in card_anomalies:
        print("  [注意] 上游瑕疵：%s shape %s 的 %s 数组长 %d（>17），忠实保留"
              % (a["id"], a["shape"], a["field"], a["length"]))
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except GmlError as e:
        print("GML 解析失败：%s" % e, file=sys.stderr)
        sys.exit(1)
