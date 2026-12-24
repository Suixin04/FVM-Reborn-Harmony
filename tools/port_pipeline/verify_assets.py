#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
FVM-Reborn → HarmonyOS 移植管线 Phase 1A：资产与引用完整性校验。

校验 entry/src/main/resources/rawfile/data/ 与只读上游（同根同源 Fork 根目录，
或旧布局 third_party/FVM-Reborn，由 extract_tables.py 自动探测）的一致性：
  * 全部 JSON 可解析；
  * 实测数量与上游 GML 注册调用逐一吻合（86 卡 / 172 敌 / 43 BOSS / 9 地图 / 18 武器等）；
  * 关卡 JSON 与上游逐字节一致，level_hashes.json 与磁盘重算值、上游 level_hashes.gml 100% 匹配；
  * 所有表中引用的 spr_* / mus_* / snd_* 资产均存在于 .yyp 资源清单；
  * manifest 的精灵→纹理组映射、音频清单与 .yyp 完全一致；
  * 跨表引用（关卡文件 / 卡牌 / 武器 / 宝石 / 时装 / 商品）完整性。

全量模式（默认）额外校验 rawfile/packs/*.fvmpak 存在且可按 FVMPAK01 格式解析
（格式定义见 entry/src/main/cpp/engine/AssetPack.h，只读参考）。

用法：
  python3 tools/port_pipeline/verify_assets.py --data-only   # 仅数据表
  python3 tools/port_pipeline/verify_assets.py               # 数据 + .fvmpak 纹理包

发现任何错误返回非零退出码。纯 Python 3 标准库。
"""

import argparse
import json
import os
import struct
import sys

sys.dont_write_bytecode = True  # 不在管线目录留下 __pycache__

import extract_tables as et

DATA = et.OUT_DIR
PACKS = os.path.join(et.ROOT, "entry", "src", "main", "resources", "rawfile", "packs")

TABLE_FILES = [
    "cards.json", "enemies.json", "bosses.json", "maps.json", "weapons.json",
    "attires.json", "cookbooks.json", "tasks.json", "shop.json", "info_island.json",
    "level_hashes.json", "manifest.json",
]

# 上游 v3.2.0 (18269af89) 实测精确规模
PINNED_COUNTS = {"cards": 86, "enemies": 172, "bosses": 43, "maps": 9, "weapons": 18}


class Report(object):
    def __init__(self):
        self.errors = []
        self.warnings = []
        self.checks = 0

    def error(self, msg):
        self.errors.append(msg)

    def warn(self, msg):
        self.warnings.append(msg)

    def ok(self, msg):
        self.checks += 1
        print("  [OK] %s" % msg)

    def check(self, cond, ok_msg, err_msg):
        self.checks += 1
        if cond:
            print("  [OK] %s" % ok_msg)
        else:
            self.errors.append(err_msg)
            print("  [ERR] %s" % err_msg)
        return cond


def load_json(path, rep):
    try:
        with open(path, encoding="utf-8") as f:
            return json.load(f)
    except (OSError, ValueError) as e:
        rep.error("JSON 不可解析 %s: %s" % (os.path.relpath(path, et.ROOT), e))
        return None


def upstream_counts():
    """以上游 GML 注册调用为唯一事实来源重算各表数量。"""
    g = et.read_gml
    return {
        "cards": len(et.extract_calls(g("cards_init/cards_init.gml"), {"register_plant_lite"})),
        "enemies": len(et.extract_calls(g("enemy_init/enemy_init.gml"), {"register_enemy"})),
        "bosses": len(et.extract_calls(g("boss_init/boss_init.gml"), {"register_boss"})),
        "maps": len(et.extract_calls(g("maps_init/maps_init.gml"), {"register_map"})),
        "weapons": len(et.extract_calls(g("weapons_init/weapons_init.gml"), {"register_weapon"})),
        "gems": len(et.extract_calls(g("weapons_init/weapons_init.gml"), {"register_gem"})),
        "attires": len(et.extract_calls(g("attire_init/attire_init.gml"), {"register_attire"})),
        "cookbooks": len(et.extract_calls(g("cookbook_init/cookbook_init.gml"), {"register_cookbook"})),
        "tasks": len(et.extract_calls(g("task_init/task_init.gml"), {"register_task"})),
        "shop_goods": len(et.extract_calls(g("shop_init/shop_init.gml"), {"register_goods"})),
        "info_island_cards": len(et.extract_calls(g("info_island_init/info_island_init.gml"),
                                                  {"register_card_info_island"})),
        "info_island_levels": len(et.extract_calls(g("levels_init/levels_init.gml"),
                                                   {"register_level_info_island"})),
        "info_island_enemies": len(et.extract_calls(g("enemy_info_island_init/enemy_info_island_init.gml"),
                                                    {"register_enemy_info_island"})),
    }


def walk_strings(obj):
    if isinstance(obj, str):
        yield obj
    elif isinstance(obj, dict):
        for v in obj.values():
            for s in walk_strings(v):
                yield s
    elif isinstance(obj, list):
        for v in obj:
            for s in walk_strings(v):
                yield s


def verify_tables(rep, tables, up):
    print("== 数据表数量与结构 ==")
    actual = {
        "cards": len(tables["cards.json"]["cards"]),
        "enemies": len(tables["enemies.json"]["enemies"]),
        "bosses": len(tables["bosses.json"]["bosses"]),
        "maps": len(tables["maps.json"]["maps"]),
        "weapons": len(tables["weapons.json"]["weapons"]),
        "gems": len(tables["weapons.json"]["gems"]),
        "attires": len(tables["attires.json"]["attires"]),
        "cookbooks": len(tables["cookbooks.json"]["cookbooks"]),
        "tasks": len(tables["tasks.json"]["tasks"]),
        "shop_goods": len(tables["shop.json"]["goods"]),
        "info_island_cards": len(tables["info_island.json"]["cards"]),
        "info_island_levels": len(tables["info_island.json"]["levels"]),
        "info_island_enemies": len(tables["info_island.json"]["enemies"]),
    }
    for key, want in sorted(up.items()):
        got = actual.get(key)
        rep.check(got == want, "%s = %d（与上游 GML 注册数一致）" % (key, got),
                  "%s 数量不符：JSON=%s 上游=%d" % (key, got, want))
    for key, want in sorted(PINNED_COUNTS.items()):
        rep.check(actual.get(key) == want, "%s 满足架构冻结规模 %d" % (key, want),
                  "%s 违反架构冻结规模：期望 %d，实际 %s" % (key, want, actual.get(key)))

    # 卡牌 17 星数组与形态完整性（上游个别数组 >17，运行时仅取前 17 项，告警保留）
    bad = []
    over = []
    shapes = 0
    for c in tables["cards.json"]["cards"]:
        for s in c["shapes"]:
            shapes += 1
            for k in ("hp", "cost", "atk", "range", "cooldown", "cycle"):
                v = s.get(k)
                if not isinstance(v, list) or len(v) < 17:
                    bad.append("%s/shape%s/%s" % (c["id"], s.get("shape"), k))
                elif len(v) > 17:
                    over.append("%s/shape%s/%s(len=%d)" % (c["id"], s.get("shape"), k, len(v)))
    rep.check(not bad, "全部 %d 个卡牌形态的 6 组星级数组 ≥17 项完整" % shapes,
              "卡牌星级数组异常：%s" % bad[:10])
    if over:
        rep.warn("上游星级数组超过 17 项（忠实保留，运行时取前 17 项）：%s" % over)

    # 敌人/BOSS id 唯一且与图鉴对应
    eids = [e["id"] for e in tables["enemies.json"]["enemies"]]
    bids = [b["id"] for b in tables["bosses.json"]["bosses"]]
    rep.check(len(set(eids)) == len(eids), "敌人 id 无重复", "敌人 id 存在重复")
    rep.check(len(set(bids)) == len(bids), "BOSS id 无重复", "BOSS id 存在重复")
    missing_boss = [b for b in bids if b not in set(eids)]
    rep.check(not missing_boss, "全部 BOSS 在敌人注册表中存在", "BOSS 缺少敌人注册：%s" % missing_boss)
    return actual


def verify_levels(rep, tables):
    print("== 关卡文件与哈希 ==")
    up_files = {}
    for full, key in et.iter_upstream_level_files():
        with open(full, "rb") as f:
            up_files[key] = f.read()
    up_hashes = et.parse_upstream_level_hashes()

    local_root = os.path.join(DATA, "level_data")
    local_files = {}
    if os.path.isdir(local_root):
        for dirpath, _dirs, files in os.walk(local_root):
            for name in sorted(files):
                if not name.lower().endswith(".json"):
                    continue
                full = os.path.join(dirpath, name)
                rel = os.path.relpath(full, local_root).replace("\\", "/")
                with open(full, "rb") as f:
                    local_files["level_data/" + rel] = f.read()

    rep.check(set(local_files) == set(up_files),
              "关卡文件集合与上游一致（%d 个 JSON）" % len(up_files),
              "关卡文件集合不一致：缺失=%s 多余=%s" % (
                  sorted(set(up_files) - set(local_files))[:5],
                  sorted(set(local_files) - set(up_files))[:5]))
    diff_bytes = [k for k in up_files if k in local_files and up_files[k] != local_files[k]]
    rep.check(not diff_bytes, "全部关卡文件与上游逐字节一致（含末尾 NUL）",
              "关卡字节不一致：%s" % diff_bytes[:5])

    tbl = tables["level_hashes.json"]
    rep.check(len(tbl) == len(up_files) == len(up_hashes),
              "level_hashes.json 条目数 = 磁盘关卡数 = 上游 GML 表条目数 = %d" % len(up_hashes),
              "哈希条目数不符：json=%d 磁盘=%d 上游GML=%d" % (len(tbl), len(up_files), len(up_hashes)))

    mismatches = []
    for key, raw in sorted(local_files.items()):
        want = et.level_hash(raw)
        if tbl.get(key) != want or up_hashes.get(key) != want:
            mismatches.append((key, want, tbl.get(key), up_hashes.get(key)))
    rep.check(not mismatches,
              "双 32 位哈希三方比对 0 差异（重算 = level_hashes.json = 上游 level_hashes.gml，%d 关）"
              % len(local_files),
              "哈希不匹配：%s" % mismatches[:5])

    # 关卡 JSON 本身可解析且含基本字段。
    # 注意：上游个别文件（tower/tower-19-2.json）含尾随逗号，GameMaker json_decode
    # 容忍此写法，故用宽松解析；复制产物保持原始字节不动以保证哈希一致。
    bad = []
    for key, raw in local_files.items():
        try:
            obj = et.loads_lenient_json(raw.rstrip(b"\x00").decode("utf-8"))
            if not isinstance(obj, dict) or "waves" not in obj:
                bad.append(key)
        except (ValueError, UnicodeDecodeError):
            bad.append(key)
    rep.check(not bad, "全部关卡 JSON 可解析（宽松口径）且含 waves 字段", "关卡 JSON 异常：%s" % bad[:5])
    return local_files, up_files


def verify_asset_refs(rep, tables, yyp_names, local_files):
    print("== 资产引用完整性（spr_* / mus_* / snd_*） ==")
    sprites, sounds, objects = yyp_names
    refs = {"spr": set(), "mus": set(), "snd": set()}
    for name, obj in tables.items():
        if name == "manifest.json":
            continue  # manifest 单独校验
        for s in walk_strings(obj):
            for p in refs:
                if s.startswith(p + "_"):
                    refs[p].add(s)
    missing = []
    for s in sorted(refs["spr"]):
        if s not in sprites:
            missing.append(s)
    for s in sorted(refs["mus"] | refs["snd"]):
        if s not in sounds:
            missing.append(s)
    rep.check(not missing,
              "表内引用 %d 个 spr_* 与 %d 个 mus_*/snd_* 全部存在于 .yyp"
              % (len(refs["spr"]), len(refs["mus"] | refs["snd"])),
              "引用了 .yyp 中不存在的资产：%s" % missing[:20])

    # 上游关卡 JSON 内的资产引用（逐字节复制，悬空属上游问题，仅告警）
    lvl_missing = set()
    for key, raw in local_files.items():
        try:
            obj = et.loads_lenient_json(raw.rstrip(b"\x00").decode("utf-8"))
        except (ValueError, UnicodeDecodeError):
            continue
        for s in walk_strings(obj):
            if s.startswith("spr_") and s not in sprites:
                lvl_missing.add(s)
            elif (s.startswith("mus_") or s.startswith("snd_")) and s not in sounds:
                lvl_missing.add(s)
    if lvl_missing:
        rep.warn("上游关卡文件引用了 .yyp 中不存在的资产（忠实保留）：%s" % sorted(lvl_missing)[:10])
    else:
        rep.ok("关卡文件内 spr_*/mus_* 引用全部存在于 .yyp")

    # obj_* 引用仅提示（运行时对象注册由 Phase 2 负责）
    obj_refs = set()
    for name, obj in tables.items():
        if name == "manifest.json":
            continue
        for s in walk_strings(obj):
            if s.startswith("obj_"):
                obj_refs.add(s)
    dangling_obj = sorted(o for o in obj_refs if o not in objects)
    if dangling_obj:
        rep.warn("obj_* 引用不在 .yyp 对象清单（仅提示）：%s" % dangling_obj[:10])
    return refs


def verify_manifest(rep, tables, yyp):
    print("== manifest 与 .yyp 一致性 ==")
    man = tables["manifest.json"]
    resources = yyp["resources"]
    sprites = sorted(r["id"]["name"] for r in resources if r["id"]["path"].startswith("sprites/"))
    sounds = sorted(r["id"]["name"] for r in resources if r["id"]["path"].startswith("sounds/"))
    groups = [g["name"] for g in yyp.get("TextureGroups", [])]

    s2g = man.get("sprite_to_group", {})
    rep.check(sorted(s2g) == sprites,
              "sprite_to_group 覆盖 .yyp 全部 %d 个精灵" % len(sprites),
              "sprite_to_group 与 .yyp 精灵清单不一致（缺失 %d / 多余 %d）" % (
                  len(set(sprites) - set(s2g)), len(set(s2g) - set(sprites))))
    bad_grp = sorted({g for g in s2g.values() if g not in groups})
    rep.check(not bad_grp and len(groups) > 0,
              "%d 个 TextureGroup 且映射值全部合法" % len(groups),
              "非法纹理组：%s（组数=%d）" % (bad_grp, len(groups)))
    audio_names = sorted(a["name"] for a in man.get("audio", []))
    rep.check(audio_names == sounds, "manifest 音频清单 = .yyp 全部 %d 个音频" % len(sounds),
              "音频清单与 .yyp 不一致")
    for a in man.get("audio", []):
        src = os.path.join(et.UPSTREAM, a["source"])
        if not os.path.isfile(src):
            rep.error("音频源文件缺失：%s" % a["source"])
            return
    rep.ok("全部音频源文件存在")


def verify_cross_refs(rep, tables, local_files, up_files):
    print("== 跨表引用完整性 ==")
    cards = {c["id"] for c in tables["cards.json"]["cards"]}
    weapons = {w["id"] for w in tables["weapons.json"]["weapons"]}
    gems = {g["id"] for g in tables["weapons.json"]["gems"]}
    attires = {a["id"] for a in tables["attires.json"]["attires"]}
    level_nodes = {}
    for m in tables["maps.json"]["maps"]:
        for lv in m.get("levels_data", []):
            level_nodes[lv["id"]] = lv

    # 地图关卡文件必须已复制（上游本身缺失的引用仅告警）
    missing_local, dangling_up = [], []
    for lid, lv in level_nodes.items():
        for field in ("level_file", "hard_level_file"):
            f = lv.get(field)
            if not f:
                continue
            key = "level_data/" + f
            if key not in local_files:
                (missing_local if key in up_files else dangling_up).append("%s:%s" % (lid, f))
    rep.check(not missing_local, "地图引用的全部关卡文件均已复制",
              "地图引用的关卡文件未复制：%s" % missing_local[:10])
    if dangling_up:
        rep.warn("上游地图引用了不存在的关卡文件（忠实保留）：%s" % dangling_up[:10])

    # 时装目标卡
    bad = [a["id"] for a in tables["attires.json"]["attires"]
           if a.get("target_card") not in cards and a.get("target_card") != "player"]
    rep.check(not bad, "时装 target_card 全部可解析", "时装 target_card 悬空：%s" % bad)

    # 食神谱修改的卡牌
    bad = []
    for cb in tables["cookbooks.json"]["cookbooks"]:
        for mod in cb.get("modif", []):
            for cid in mod.get("card_id", []):
                if cid not in cards:
                    bad.append("%s:%s" % (cb["id"], cid))
    rep.check(not bad, "食神谱 card_id 全部可解析", "食神谱引用未知卡牌：%s" % bad[:10])

    # 商店 unlock_item_id 按类型解析
    bad = []
    pools = {"card": cards, "weapon": weapons, "gem": gems,
             "card_attire": attires, "player_attire": attires}
    for g in tables["shop.json"]["goods"]:
        pool = pools.get(g.get("type"))
        if pool is not None and g.get("unlock_item_id") not in pool:
            bad.append("%s(%s)" % (g["id"], g.get("type")))
    rep.check(not bad, "商店 unlock_item_id 按类型全部可解析", "商店引用悬空：%s" % bad[:10])

    # 任务目标关卡（上游含未开放内容，悬空仅告警）
    bad = []
    for t in tables["tasks.json"]["tasks"]:
        for req in t.get("requirements", []):
            tl = req.get("target_level")
            if tl and tl not in level_nodes:
                bad.append("%s:%s" % (t["id"], tl))
    if bad:
        rep.warn("任务引用了地图中不存在的关卡（上游未开放内容，忠实保留）：%s" % bad[:10])
    else:
        rep.ok("任务 target_level 全部可解析")

    # 地图前置关卡引用
    bad = []
    for lid, lv in level_nodes.items():
        pre = lv.get("pre_level")
        if pre and pre != "none" and pre not in level_nodes:
            bad.append("%s:%s" % (lid, pre))
        for p in lv.get("pre_level_require", []):
            if p not in level_nodes:
                bad.append("%s:%s" % (lid, p))
    rep.check(not bad, "地图前置关卡引用全部可解析", "地图前置关卡悬空：%s" % bad[:10])

    # 地图奖励卡牌
    bad = []
    for lid, lv in level_nodes.items():
        for rw in lv.get("rewards", []):
            if rw.get("card_id") and rw["card_id"] not in cards:
                bad.append("%s:%s" % (lid, rw["card_id"]))
    rep.check(not bad, "地图奖励 card_id 全部可解析", "地图奖励卡牌悬空：%s" % bad[:10])

    # 关卡 JSON 内的敌人/初始植物引用（上游数据，悬空仅告警）
    eids = {e["id"] for e in tables["enemies.json"]["enemies"]}
    bad_enemy, bad_plant = set(), set()
    for key, raw in local_files.items():
        try:
            obj = et.loads_lenient_json(raw.rstrip(b"\x00").decode("utf-8"))
        except (ValueError, UnicodeDecodeError):
            continue
        for wave in obj.get("waves", []):
            for sub in wave.get("subwaves", []):
                for en in sub.get("enemy_list", []):
                    t = en.get("type")
                    if t and t not in eids:
                        bad_enemy.add(t)
        for row in obj.get("map", []):
            for cell in row:
                for pid in cell.get("plant", []):
                    if pid not in cards:
                        bad_plant.add(pid)
    if bad_enemy:
        rep.warn("关卡引用了未注册的敌人 id（上游忠实保留）：%s" % sorted(bad_enemy)[:10])
    else:
        rep.ok("关卡 enemy_list 引用全部在敌人注册表中")
    if bad_plant:
        rep.warn("关卡初始植物引用了未注册卡牌（上游忠实保留）：%s" % sorted(bad_plant)[:10])
    else:
        rep.ok("关卡初始 plant 引用全部在卡牌注册表中")


def verify_packs(rep):
    print("== FVMPAK01 纹理包 ==")
    if not os.path.isdir(PACKS):
        rep.error("packs 目录不存在：%s（请先运行 pack_atlases.py / convert_audio.py）"
                  % os.path.relpath(PACKS, et.ROOT))
        return
    packs = sorted(f for f in os.listdir(PACKS) if f.endswith(".fvmpak"))
    if not packs:
        rep.error("packs 目录中没有 .fvmpak 文件")
        return
    for fname in packs:
        path = os.path.join(PACKS, fname)
        size = os.path.getsize(path)
        with open(path, "rb") as f:
            blob = f.read()
        if size < 32 or blob[:8] != b"FVMPAK01":
            rep.error("%s: 魔数不是 FVMPAK01" % fname)
            continue
        version, entry_count, index_offset, _reserved = struct.unpack_from("<IIQ Q", blob, 8)
        if version != 1:
            rep.error("%s: 版本 %d ≠ 1" % (fname, version))
            continue
        if index_offset + entry_count * 20 > size:
            rep.error("%s: 索引越界（indexOffset=%d entries=%d fileSize=%d）"
                      % (fname, index_offset, entry_count, size))
            continue
        names = set()
        ok = True
        pos = index_offset
        for _ in range(entry_count):
            if pos + 20 > size:
                rep.error("%s: 索引条目越界（pos=%d fileSize=%d）" % (fname, pos, size))
                ok = False
                break
            name_len, flags, offset, esize, width, height = struct.unpack_from("<HHQIHH", blob, pos)
            pos += 20
            if pos + name_len > size:
                rep.error("%s: 索引条目名越界（pos=%d nameLen=%d）" % (fname, pos, name_len))
                ok = False
                break
            name = blob[pos:pos + name_len].decode("utf-8", "replace")
            pos += name_len
            if flags > 4:
                rep.error("%s: 条目 %s 非法 flags=%d" % (fname, name, flags))
                ok = False
            if offset + esize > index_offset:
                rep.error("%s: 条目 %s 数据区越界（offset=%d size=%d indexOffset=%d）"
                          % (fname, name, offset, esize, index_offset))
                ok = False
            if name in names:
                rep.error("%s: 条目名重复 %s" % (fname, name))
                ok = False
            names.add(name)
        if ok:
            rep.ok("%s: FVMPAK01 解析通过（%d 条目，%d 字节）" % (fname, entry_count, size))


def main():
    ap = argparse.ArgumentParser(description="FVM 移植资产完整性校验")
    ap.add_argument("--data-only", action="store_true",
                    help="只校验 rawfile/data/ 与上游一致性，跳过 .fvmpak")
    args = ap.parse_args()

    rep = Report()
    if not os.path.isdir(DATA):
        print("数据目录不存在：%s（请先运行 extract_tables.py）" % DATA, file=sys.stderr)
        return 2

    print("== JSON 可解析性 ==")
    tables = {}
    for name in TABLE_FILES:
        path = os.path.join(DATA, name)
        if not os.path.isfile(path):
            rep.error("缺少数据表 %s" % name)
            continue
        obj = load_json(path, rep)
        if obj is not None:
            tables[name] = obj
    if len(tables) != len(TABLE_FILES):
        print("数据表不完整，终止校验", file=sys.stderr)
        return 1
    rep.ok("%d 个顶层数据表全部可解析" % len(tables))

    yyp = et.read_yy("FVM-reborn.yyp")
    resources = yyp["resources"]
    sprites = {r["id"]["name"] for r in resources if r["id"]["path"].startswith("sprites/")}
    sounds = {r["id"]["name"] for r in resources if r["id"]["path"].startswith("sounds/")}
    objects = {r["id"]["name"] for r in resources if r["id"]["path"].startswith("objects/")}

    up = upstream_counts()
    actual = verify_tables(rep, tables, up)
    local_files, up_files = verify_levels(rep, tables)
    verify_asset_refs(rep, tables, (sprites, sounds, objects), local_files)
    verify_manifest(rep, tables, yyp)
    verify_cross_refs(rep, tables, local_files, up_files)

    if not args.data_only:
        verify_packs(rep)
    else:
        print("== --data-only：跳过 .fvmpak 校验 ==")

    print()
    print("校验完成：%d 项检查，%d 错误，%d 警告" % (rep.checks, len(rep.errors), len(rep.warnings)))
    for w in rep.warnings:
        print("  [WARN] %s" % w)
    if rep.errors:
        for e in rep.errors:
            print("  [ERR] %s" % e, file=sys.stderr)
        return 1
    print("全部通过 ✔")
    return 0


if __name__ == "__main__":
    sys.exit(main())
