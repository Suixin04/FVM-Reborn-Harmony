#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
FVM-Reborn 纹理图集离线编译（Phase 1B）。

读取上游（同根同源 Fork 仓库根目录 FVM-reborn.yyp；若旧布局存在
third_party/FVM-Reborn 也自动兼容）中登记的全部精灵，按每个精灵 .yy 的
`textureGroupId` 归入纹理组（TextureGroup），对每一帧做 alpha 透明边界紧致裁剪（trim），
用 MaxRects 装箱进 2048x2048（超大帧自动升级到 4096）的 WebP 页面，并把 `meta.json` +
全部 `page_XX.webp` 打包为 `FVMPAK01` 二进制资源包：

    entry/src/main/resources/rawfile/packs/tg_<groupName>.fvmpak

FVMPAK01 布局（与 entry/src/main/cpp/engine/AssetPack.h 严格一致，小端）：
    Header (32B):  magic[8]="FVMPAK01", u32 version=1, u32 entryCount,
                   u64 indexOffset, u64 reserved=0
    Payload:       每个条目 8 字节对齐的 blob
    Index (indexOffset 处，连续 entryCount 项):
                   u16 nameLen, u16 flags, u64 offset, u32 size, u16 width,
                   u16 height, u8 name[nameLen] (UTF-8, 无结尾 NUL)
    flags: 0=Raw 1=WebpAtlas 2=Json 3=OggAudio 4=Astc4x4

警告：帧序必须按 .yy 里 `sequence.tracks[0].keyframes.Keyframes[].Key` 升序读取
      `Channels["0"].Id.name`；PNG 文件名是 GUID，和帧序无关。

meta.json 结构（每个纹理组一份）：
    {
      "group": "<groupName>",
      "pages": [{"file": "page_00.webp", "w": 2048, "h": 2048}],
      "sprites": {
        "<spr_name>": {
          "w": 108, "h": 104,              # 画布尺寸（= .yy width/height）
          "originX": 54, "originY": 104,   # = sequence.xorigin / yorigin
          "fps": 30.0,                     # = sequence.playbackSpeed
          "bbox": [left, top, right, bottom],
          "frames": [{"p": 0, "x": 1, "y": 1, "w": 88, "h": 95, "ox": 8, "oy": 5}]
          # p=页号, (x,y)=页内像素坐标, (w,h)=裁剪后尺寸, (ox,oy)=裁剪左上角相对画布左上角偏移
          # 全透明空帧: w=0,h=0
        }
      }
    }

用法（在项目根目录）：
    uv run --with pillow python3 tools/port_pipeline/pack_atlases.py --groups all --workers 8
    uv run --with pillow python3 tools/port_pipeline/pack_atlases.py --groups Default,UI,cards
"""

import argparse
import json
import os
import re
import shutil
import struct
import sys
import tempfile
import time
from multiprocessing import Pool

from PIL import Image, ImageChops, ImageMath

PROJECT_ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
REBORN_ROOT = (os.path.join(PROJECT_ROOT, "third_party", "FVM-Reborn")
               if os.path.isfile(os.path.join(PROJECT_ROOT, "third_party", "FVM-Reborn", "FVM-reborn.yyp"))
               else PROJECT_ROOT)
YYP_PATH = os.path.join(REBORN_ROOT, "FVM-reborn.yyp")
SPRITE_DIR = os.path.join(REBORN_ROOT, "sprites")
PACK_DIR = os.path.join(PROJECT_ROOT, "entry", "src", "main", "resources", "rawfile", "packs")

MAGIC = b"FVMPAK01"
VERSION = 1
HEADER = struct.Struct("<8sIIQQ")
INDEX_ITEM = struct.Struct("<HHQIHH")  # nameLen, flags, offset, size, width, height

FLAG_WEBP_ATLAS = 1
FLAG_JSON = 2

PAD = 1  # 每帧四周的透明边距（px），防止双线性采样渗色
GAME_FPS = 30.0  # playbackSpeedType == FramesPerGameFrame 时的换算基准


# --------------------------------------------------------------------------- #
# GameMaker JSON（.yyp / .yy）：带尾随逗号的伪 JSON
# --------------------------------------------------------------------------- #
def _strip_gm_json(text):
    """去掉 // 与 /* */ 注释，以及对象/数组里的尾随逗号。"""
    out = []
    i, n = 0, len(text)
    in_str = False
    while i < n:
        c = text[i]
        if in_str:
            out.append(c)
            if c == "\\":
                out.append(text[i + 1])
                i += 2
                continue
            if c == '"':
                in_str = False
            i += 1
            continue
        if c == '"':
            in_str = True
            out.append(c)
            i += 1
            continue
        if text.startswith("//", i):
            j = text.find("\n", i)
            i = n if j < 0 else j
            continue
        if text.startswith("/*", i):
            j = text.find("*/", i)
            i = n if j < 0 else j + 2
            continue
        out.append(c)
        i += 1
    return re.sub(r",(\s*[}\]])", r"\1", "".join(out))


def load_gm_json(path):
    with open(path, encoding="utf-8-sig") as f:
        return json.loads(_strip_gm_json(f.read()))


# --------------------------------------------------------------------------- #
# FVMPAK01 写入
# --------------------------------------------------------------------------- #
def write_fvmpak(path, entries):
    """entries: [(name, flags, bytes, width, height)]，按给定顺序写入。"""
    with open(path, "wb") as f:
        f.write(HEADER.pack(MAGIC, VERSION, len(entries), 0, 0))
        index = []
        offset = HEADER.size  # 32，天然 8 字节对齐
        for name, flags, data, width, height in entries:
            padding = (-offset) % 8
            if padding:
                f.write(b"\0" * padding)
                offset += padding
            f.write(data)
            raw_name = name.encode("utf-8")
            index.append(INDEX_ITEM.pack(len(raw_name), flags, offset, len(data), width, height) + raw_name)
            offset += len(data)
        padding = (-offset) % 8
        if padding:
            f.write(b"\0" * padding)
            offset += padding
        f.seek(0)
        f.write(HEADER.pack(MAGIC, VERSION, len(entries), offset, 0))
        f.seek(0, os.SEEK_END)
        f.write(b"".join(index))


# --------------------------------------------------------------------------- #
# 精灵解析
# --------------------------------------------------------------------------- #
def parse_sprite(name):
    """返回精灵描述：{name, group, w, h, originX, originY, fps, bbox, frames:[png 路径]}"""
    path = os.path.join(SPRITE_DIR, name, name + ".yy")
    yy = load_gm_json(path)
    seq = yy["sequence"]
    tracks = seq["tracks"]
    if len(tracks) != 1:
        raise RuntimeError("期望 1 个轨道，实际 %d 个" % len(tracks))
    keyframes = tracks[0]["keyframes"]["Keyframes"]

    frames = []
    warnings = []
    for kf in sorted(keyframes, key=lambda k: float(k["Key"])):
        channel = kf.get("Channels", {}).get("0")
        if channel is None:
            # 没有精灵帧通道的关键帧：沿用上一帧（GameMaker 运行时行为）
            if not frames:
                raise RuntimeError("第一个关键帧没有 Channels[\"0\"]")
            frames.append(frames[-1])
            continue
        frame_id = channel["Id"]["name"]
        frames.append((frame_id, os.path.join(SPRITE_DIR, name, frame_id + ".png")))

    yw, yh = int(yy["width"]), int(yy["height"])
    cw, ch = yw, yh
    if frames and os.path.isfile(frames[0][1]):
        with open(frames[0][1], "rb") as _pf:
            _hdr = _pf.read(24)
        if len(_hdr) >= 24 and _hdr[:8] == b"\x89PNG\r\n\x1a\n":
            cw, ch = struct.unpack(">II", _hdr[16:24])

    bbox_mode = int(yy["bboxMode"])
    if bbox_mode == 1:  # Full Image
        bbox = [0, 0, cw - 1, ch - 1]
    elif bbox_mode == 2:  # Manual
        sx = (cw / float(yw)) if yw > 0 else 1.0
        sy = (ch / float(yh)) if yh > 0 else 1.0
        bbox = [
            int(round(int(yy["bbox_left"]) * sx)),
            int(round(int(yy["bbox_top"]) * sy)),
            int(round(int(yy["bbox_right"]) * sx)),
            int(round(int(yy["bbox_bottom"]) * sy)),
        ]
    else:  # Automatic：稍后用第 0 帧的 alpha 包围盒填充
        bbox = None

    speed = float(seq["playbackSpeed"])
    if int(seq["playbackSpeedType"]) == 1:  # Frames Per Game Frame
        speed *= GAME_FPS

    return {
        "name": name,
        "group": yy["textureGroupId"]["name"],
        "w": cw,
        "h": ch,
        "originX": int(seq["xorigin"]),
        "originY": int(seq["yorigin"]),
        "fps": speed,
        "bboxMode": bbox_mode,
        "bbox": bbox,
        "frames": frames,  # [(frameId, png)]
    }


def load_project():
    yyp = load_gm_json(YYP_PATH)
    groups = [g["name"] for g in yyp.get("TextureGroups", [])]
    names = sorted(r["id"]["name"] for r in yyp["resources"] if r["id"]["path"].startswith("sprites/"))
    return groups, names


# --------------------------------------------------------------------------- #
# 帧分析（多进程）：解码 + alpha 包围盒
# --------------------------------------------------------------------------- #
def _unpremultiply(channel, alpha):
    expr = "convert(min(c * 255 / max(a, 1), 255), 'L')"
    fn = getattr(ImageMath, "unsafe_eval", None)  # Pillow >= 13
    if fn is not None:
        return fn(expr, c=channel, a=alpha)
    return ImageMath.eval(expr, {"c": channel, "a": alpha})  # Pillow <= 12


def resample_premultiplied(img, size):
    """预乘 alpha 后再缩放，避免透明像素的颜色渗入边缘。"""
    r, g, b, a = img.split()
    scaled = [c.resize(size, Image.LANCZOS) for c in (ImageChops.multiply(r, a), ImageChops.multiply(g, a), ImageChops.multiply(b, a), a)]
    a = scaled[3]
    return Image.merge("RGBA", tuple(_unpremultiply(c, a) for c in scaled[:3]) + (a,))


def load_frame_rgba(png, canvas_w, canvas_h):
    """解码帧并归一到画布尺寸。返回 (img, was_resampled)。"""
    img = Image.open(png)
    img.load()
    if img.mode != "RGBA":
        img = img.convert("RGBA")
    if img.size != (canvas_w, canvas_h):
        return resample_premultiplied(img, (canvas_w, canvas_h)), True
    return img, False


def analyze_chunk(sprites):
    """返回 [(spriteName, warnings, [(frameId, png, bbox)], resampledCount)]，bbox=(l,t,r,b) 或 None（全透明）。"""
    out = []
    for sp in sprites:
        warnings = []
        results = []
        resampled = 0
        for frame_id, png in sp["frames"]:
            try:
                img, was_resampled = load_frame_rgba(png, sp["w"], sp["h"])
            except Exception as exc:  # 文件缺失 / 损坏：保留占位帧并告警
                warnings.append("%s: 帧读取失败（%s）" % (frame_id, exc))
                results.append((frame_id, png, None))
                continue
            resampled += 1 if was_resampled else 0
            results.append((frame_id, png, img.getchannel("A").getbbox()))
        if resampled:
            warnings.append("%d 帧原始尺寸与画布 %dx%d 不一致，已预乘缩放到画布尺寸" % (resampled, sp["w"], sp["h"]))
        out.append((sp["name"], warnings, results, resampled))
    return out


# --------------------------------------------------------------------------- #
# MaxRects 装箱（Best Short Side Fit）
# --------------------------------------------------------------------------- #
class MaxRects:
    def __init__(self, width, height):
        self.free = [(0, 0, width, height)]
        self.max_short = min(width, height)  # 所有空闲矩形中 min(w, h) 的最大值，用于快速排除
        self.used_right = 0  # 已放置内容的右/下边界（含右侧/下侧透明边距）
        self.used_bottom = 0

    def find(self, w, h):
        """Best Short Side Fit。返回 (score, x, y) 或 None（不修改状态）。"""
        if min(w, h) > self.max_short:
            return None
        best = None
        for fx, fy, fw, fh in self.free:
            if w <= fw and h <= fh:
                score = (min(fw - w, fh - h), max(fw - w, fh - h))
                if best is None or score < best[0]:
                    best = (score, fx, fy)
        return best

    def insert(self, w, h):
        """返回 (x, y) 或 None（放不下）。"""
        best = self.find(w, h)
        if best is None:
            return None
        self._place(best[1], best[2], w, h)
        return (best[1], best[2])

    def _place(self, x, y, w, h):
        new_free = []
        for rx, ry, rw, rh in self.free:
            if x >= rx + rw or x + w <= rx or y >= ry + rh or y + h <= ry:
                new_free.append((rx, ry, rw, rh))
                continue
            if x > rx:
                new_free.append((rx, ry, x - rx, rh))
            if x + w < rx + rw:
                new_free.append((x + w, ry, rx + rw - x - w, rh))
            if y > ry:
                new_free.append((rx, ry, rw, y - ry))
            if y + h < ry + rh:
                new_free.append((rx, y + h, rw, ry + rh - y - h))
        self.free = self._prune(new_free)
        self.max_short = max([min(rw, rh) for rx, ry, rw, rh in self.free] or [0])
        self.used_right = max(self.used_right, x + w)
        self.used_bottom = max(self.used_bottom, y + h)

    @staticmethod
    def _prune(rects):
        kept = []
        for i, a in enumerate(rects):
            ax, ay, aw, ah = a
            contained = False
            for j, b in enumerate(rects):
                if i == j:
                    continue
                bx, by, bw, bh = b
                if bx <= ax and by <= ay and bx + bw >= ax + aw and by + bh >= ay + ah:
                    # 被其它矩形包含；完全相同的矩形只保留先出现的一个
                    if j < i or not (ax <= bx and ay <= by and ax + aw >= bx + bw and ay + ah >= by + bh):
                        contained = True
                        break
            if not contained:
                kept.append(a)
        return kept


# --------------------------------------------------------------------------- #
# 装箱
# --------------------------------------------------------------------------- #
def pack_frames(frames, page_size):
    """
    frames: [(key, png, box, w, h, canvasW, canvasH)]，按传入顺序装箱。
    返回 [{"w": pageW, "h": pageH, "items": [(key, png, box, dx, dy, canvasW, canvasH)]}]。
    常规帧进 page_size 方形页；单帧超过 page_size 的自动升级到 2 倍（最大 4096）的独立页。
    每页最终裁到实际用到的范围（见 meta.pages[].w/h），避免单帧页/末页浪费显存。
    """
    max_page = min(page_size * 2, 4096)
    normal, oversized = [], []
    for f in frames:
        if f[3] + 2 * PAD <= page_size and f[4] + 2 * PAD <= page_size:
            normal.append(f)
        else:
            oversized.append(f)

    pages = []  # 每项 {"w", "h", "items", "bins"}
    # 先放高帧，再放矮帧，提高空间利用率
    normal.sort(key=lambda f: (-f[4], -f[3], f[0]))
    for f in normal:
        key, png, box, w, h = f[:5]
        rw, rh = w + 2 * PAD, h + 2 * PAD
        # 在所有已开页里选放得下且最贴合的；都放不下才开新页
        best_page, best_score = None, None
        for page in pages:
            found = page["bins"].find(rw, rh)
            if found is not None and (best_score is None or found[0] < best_score):
                best_page, best_score = page, found[0]
        if best_page is None:
            best_page = {"w": page_size, "h": page_size, "items": [], "bins": MaxRects(page_size, page_size)}
            pages.append(best_page)
        x, y = best_page["bins"].insert(rw, rh)
        best_page["items"].append(f[:2] + (box, x + PAD, y + PAD) + f[5:])

    oversized.sort(key=lambda f: (-f[4], -f[3], f[0]))
    for f in oversized:
        key, png, box, w, h = f[:5]
        pw, ph = w + 2 * PAD, h + 2 * PAD
        if pw > max_page or ph > max_page:
            print("  ! 帧 %s 尺寸 %dx%d 超过 %d，按实际尺寸单独成页" % (key, w, h, max_page), file=sys.stderr)
        pages.append({"w": pw, "h": ph, "items": [f[:2] + (box, PAD, PAD) + f[5:]]})
    for page in pages:
        bins = page.pop("bins", None)
        if bins is not None:
            # 页面裁到实际用到的范围（已含四周 1px 透明边距），避免单帧页/末页浪费显存
            page["w"] = bins.used_right
            page["h"] = bins.used_bottom
    return pages


# --------------------------------------------------------------------------- #
# 页面渲染（多进程）
# --------------------------------------------------------------------------- #
def render_page(task):
    """task = (outPath, pageW, pageH, webpOpts, [(key, png, box, dx, dy, canvasW, canvasH)]) -> (outPath, pageW, pageH)"""
    out_path, page_w, page_h, webp_opts, items = task
    page = Image.new("RGBA", (page_w, page_h), (0, 0, 0, 0))
    cache = {}
    for _key, png, box, dx, dy, canvas_w, canvas_h in items:
        if png not in cache:
            cache[png] = load_frame_rgba(png, canvas_w, canvas_h)[0]
        page.paste(cache[png].crop(box), (dx, dy))
    page.save(out_path, format="WEBP", **webp_opts)
    return out_path, page_w, page_h


# --------------------------------------------------------------------------- #
# 主流程
# --------------------------------------------------------------------------- #
def fmt_bytes(n):
    return "%.1f MB" % (n / 1048576.0)


def main():
    ap = argparse.ArgumentParser(description="FVM-Reborn 纹理图集离线编译（FVMPAK01）")
    ap.add_argument("--groups", default="all", help="逗号分隔的纹理组名，或 all（默认）")
    ap.add_argument("--page-size", type=int, default=2048, help="图集页边长（默认 2048）")
    ap.add_argument("--webp-quality", type=int, default=90, help="WebP 质量 1-100（默认 90）")
    ap.add_argument("--webp-method", type=int, default=4, help="WebP 压缩方法 0-6（默认 4）")
    ap.add_argument("--lossless", action="store_true", help="改用无损 WebP")
    ap.add_argument("--workers", type=int, default=os.cpu_count() or 4, help="并发进程数（默认 CPU 核数）")
    ap.add_argument("--out-dir", default=PACK_DIR, help="输出目录")
    args = ap.parse_args()

    t0 = time.time()
    groups, names = load_project()
    if args.groups.strip().lower() == "all":
        selected = list(groups)
    else:
        selected = [g.strip() for g in args.groups.split(",") if g.strip()]
        unknown = [g for g in selected if g not in groups]
        if unknown:
            sys.exit("未知纹理组: %s（可选: %s）" % (", ".join(unknown), ", ".join(groups)))
    selected_set = set(selected)

    sprites, failed = [], []
    for name in names:
        try:
            sprites.append(parse_sprite(name))
        except Exception as exc:
            failed.append(name)
            print("  ! 跳过精灵 %s: %s" % (name, exc), file=sys.stderr)

    by_group = dict((g, []) for g in selected)
    skipped_other_group = 0
    unknown_groups = {}
    for sp in sprites:
        g = sp["group"]
        if g in selected_set:
            by_group[g].append(sp)
        elif g in groups:
            skipped_other_group += 1
        else:
            unknown_groups[g] = unknown_groups.get(g, 0) + 1
    total_sprites = sum(len(v) for v in by_group.values())
    print("精灵 %d 个（选中 %d 个），纹理组 %d/%d 个" % (len(sprites), total_sprites, len(selected), len(groups)))
    if failed:
        print("  ! %d 个精灵 .yy 解析失败: %s" % (len(failed), ", ".join(failed[:10])), file=sys.stderr)
    if unknown_groups:
        print("  ! 精灵引用了 .yyp 未登记的纹理组: %s" % unknown_groups, file=sys.stderr)

    webp_opts = {"lossless": True} if args.lossless else {"quality": args.webp_quality}
    webp_opts["method"] = args.webp_method

    # 第 1 步：多进程分析每帧的 alpha 包围盒
    selected_sprites = [sp for g in selected for sp in by_group[g]]
    print("分析帧 alpha 包围盒（%d 进程）..." % args.workers)
    chunk = max(1, len(selected_sprites) // (args.workers * 8) + 1)
    chunks = [selected_sprites[i:i + chunk] for i in range(0, len(selected_sprites), chunk)]
    analysis = {}
    warning_count = 0
    resampled_count = 0
    with Pool(args.workers) as pool:
        for chunk_result in pool.imap_unordered(analyze_chunk, chunks):
            for name, warnings, results, resampled in chunk_result:
                analysis[name] = results
                warning_count += len(warnings)
                resampled_count += resampled
                for w in warnings:
                    print("  ! %s: %s" % (name, w), file=sys.stderr)
    print("分析完成: %.1fs" % (time.time() - t0))
    if resampled_count:
        print("  共 %d 帧原始尺寸与画布不一致，已预乘缩放到画布尺寸" % resampled_count)

    # 第 2 步：逐组装箱
    group_plans = []  # (group, pages, meta)
    for g in selected:
        frames = []  # (key, png, box, w, h)
        meta_sprites = {}
        for sp in by_group[g]:
            records = []
            for idx, (frame_id, png) in enumerate(sp["frames"]):
                box = analysis[sp["name"]][idx][2]
                if box is None:
                    records.append({"p": 0, "x": 0, "y": 0, "w": 0, "h": 0, "ox": 0, "oy": 0})
                else:
                    l, t, r, b = box
                    records.append({"p": 0, "x": l, "y": t, "w": r - l, "h": b - t, "ox": l, "oy": t})
                    frames.append(((g, sp["name"], idx), png, box, r - l, b - t, sp["w"], sp["h"]))
            bbox = sp["bbox"]
            if bbox is None:  # Automatic：取第 0 帧的 alpha 包围盒
                box0 = analysis[sp["name"]][0][2] if analysis[sp["name"]] else None
                if box0 is None:
                    bbox = [0, 0, sp["w"] - 1, sp["h"] - 1]
                else:
                    bbox = [box0[0], box0[1], box0[2] - 1, box0[3] - 1]
            meta_sprites[sp["name"]] = {
                "w": sp["w"],
                "h": sp["h"],
                "originX": sp["originX"],
                "originY": sp["originY"],
                "fps": sp["fps"],
                "bbox": bbox,
                "frames": records,
            }
        pages = pack_frames(frames, args.page_size)
        for page_no, page in enumerate(pages):
            for key, png, box, dx, dy, _cw, _ch in page["items"]:
                meta_sprites[key[1]]["frames"][key[2]].update({"p": page_no, "x": dx, "y": dy})
        meta = {"group": g, "pages": [], "sprites": meta_sprites}
        group_plans.append((g, pages, meta))

    # 第 3 步：多进程渲染页面
    tmp_dir = tempfile.mkdtemp(prefix="fvm_atlas_")
    tasks = []
    for g, pages, _ in group_plans:
        for page_no, page in enumerate(pages):
            tasks.append((os.path.join(tmp_dir, "%s_page_%02d.webp" % (g, page_no)), page["w"], page["h"], webp_opts, page["items"]))
    page_results = {}
    print("渲染 %d 张图集页（%d 进程）..." % (len(tasks), args.workers))
    with Pool(args.workers) as pool:
        for out_path, w, h in pool.imap_unordered(render_page, tasks):
            page_results[out_path] = (w, h)

    # 第 4 步：写出 FVMPAK01
    if not os.path.isdir(args.out_dir):
        os.makedirs(args.out_dir)
    total_packed = 0
    total_raw = 0
    print("%-22s %8s %8s %6s %10s %10s" % ("纹理组", "精灵", "帧", "页", "原始RGBA", "包体积"))
    for g, pages, meta in group_plans:
        entries = []
        frame_count = sum(len(s["frames"]) for s in meta["sprites"].values())
        raw_bytes = 0
        for page_no, page in enumerate(pages):
            file_name = "page_%02d.webp" % page_no
            src = os.path.join(tmp_dir, "%s_%s" % (g, file_name))
            with open(src, "rb") as f:
                data = f.read()
            w, h = page_results[src]
            meta["pages"].append({"file": file_name, "w": w, "h": h})
            entries.append((file_name, FLAG_WEBP_ATLAS, data, w, h))
            raw_bytes += sum((it[2][2] - it[2][0]) * (it[2][3] - it[2][1]) * 4 for it in page["items"])
        entries.insert(0, ("meta.json", FLAG_JSON, json.dumps(meta, ensure_ascii=False, separators=(",", ":")).encode("utf-8"), 0, 0))
        out_path = os.path.join(args.out_dir, "tg_%s.fvmpak" % g)
        write_fvmpak(out_path, entries)
        packed = os.path.getsize(out_path)
        total_packed += packed
        total_raw += raw_bytes
        print("%-22s %8d %8d %6d %10s %10s" % (g, len(meta["sprites"]), frame_count, len(pages), fmt_bytes(raw_bytes), fmt_bytes(packed)))
    shutil.rmtree(tmp_dir, ignore_errors=True)
    print("完成: %d 个包，共 %s（裁剪后原始 RGBA %s），用时 %.1fs，警告 %d 条" % (
        len(group_plans), fmt_bytes(total_packed), fmt_bytes(total_raw), time.time() - t0, warning_count))


if __name__ == "__main__":
    main()
