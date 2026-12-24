#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
FVM-Reborn 音频离线编译（Phase 1B）。

把上游（同根同源 Fork 根目录；若旧布局存在 third_party/FVM-Reborn 也自动兼容）
sounds/ 下全部音频统一转为 48000Hz 立体声 OGG Vorbis
（`-ar 48000 -ac 2 -c:a libvorbis -q:a 5`），生成 `audio_manifest.json`，并与全部 `.ogg`
一起打包为 `FVMPAK01`：

    entry/src/main/resources/rawfile/packs/audio.fvmpak
        audio_manifest.json   flags=2 (Json)
        <name>.ogg            flags=3 (OggAudio)

FVMPAK01 布局（与 entry/src/main/cpp/engine/AssetPack.h 严格一致，小端）：
    Header (32B):  magic[8]="FVMPAK01", u32 version=1, u32 entryCount,
                   u64 indexOffset, u64 reserved=0
    Payload:       每个条目 8 字节对齐的 blob
    Index (indexOffset 处，连续 entryCount 项):
                   u16 nameLen, u16 flags, u64 offset, u32 size, u16 width,
                   u16 height, u8 name[nameLen] (UTF-8, 无结尾 NUL)
    flags: 0=Raw 1=WebpAtlas 2=Json 3=OggAudio 4=Astc4x4

audio_manifest.json：
    {
      "version": 1, "sampleRate": 48000, "channels": 2, "codec": "vorbis",
      "encoder": "libvorbis", "quality": 5,
      "sounds": [{"name", "audioGroup", "volume", "file", "durationSec"}, ...]
    }

用法（仅需系统 python3 + ffmpeg）：
    python3 tools/port_pipeline/convert_audio.py            # 全量
    python3 tools/port_pipeline/convert_audio.py --workers 8
"""

import argparse
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor

PROJECT_ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
REBORN_ROOT = (os.path.join(PROJECT_ROOT, "third_party", "FVM-Reborn")
               if os.path.isfile(os.path.join(PROJECT_ROOT, "third_party", "FVM-Reborn", "FVM-reborn.yyp"))
               else PROJECT_ROOT)
YYP_PATH = os.path.join(REBORN_ROOT, "FVM-reborn.yyp")
SOUND_DIR = os.path.join(REBORN_ROOT, "sounds")
PACK_DIR = os.path.join(PROJECT_ROOT, "entry", "src", "main", "resources", "rawfile", "packs")
FFMPEG = shutil.which("ffmpeg") or "/opt/homebrew/bin/ffmpeg"
FFPROBE = shutil.which("ffprobe") or "/opt/homebrew/bin/ffprobe"

MAGIC = b"FVMPAK01"
VERSION = 1
HEADER = struct.Struct("<8sIIQQ")
INDEX_ITEM = struct.Struct("<HHQIHH")  # nameLen, flags, offset, size, width, height

FLAG_JSON = 2
FLAG_OGG = 3

SAMPLE_RATE = 48000
CHANNELS = 2
VORBIS_QUALITY = 5


# --------------------------------------------------------------------------- #
# GameMaker JSON（.yyp / .yy）：带尾随逗号的伪 JSON
# --------------------------------------------------------------------------- #
def _strip_gm_json(text):
    """去掉 // 与 /* */ 注释，以及对象/数组里的尾随逗号（字符串内容保持不变）。"""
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
# FVMPAK01 写入（与 pack_atlases.py 保持一致）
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
# 音频
# --------------------------------------------------------------------------- #
def pick_encoder(ffmpeg, override=None):
    """优先 libvorbis；ffmpeg 未编译它时回退到内置 vorbis 编码器（输出同为标准 OGG Vorbis）。
    返回 (encoder, experimental, usedFallback)。"""
    if override:
        return override, override == "vorbis", False
    out = subprocess.run([ffmpeg, "-hide_banner", "-encoders"], capture_output=True, text=True, check=True).stdout
    if re.search(r"^\s*\S+\s+libvorbis\b", out, re.M):
        return "libvorbis", False, False
    if re.search(r"^\s*\S+\s+vorbis\b", out, re.M):
        return "vorbis", True, True
    raise RuntimeError("ffmpeg 没有任何 Vorbis 编码器（libvorbis / vorbis）")


def collect_sounds():
    """按 .yyp 登记收集音频：[{name, audioGroup, volume, src, srcBytes}]。"""
    yyp = load_gm_json(YYP_PATH)
    names = sorted(r["id"]["name"] for r in yyp["resources"] if r["id"]["path"].startswith("sounds/"))
    sounds = []
    for name in names:
        yy = load_gm_json(os.path.join(SOUND_DIR, name, name + ".yy"))
        src = os.path.join(SOUND_DIR, name, yy.get("soundFile") or "")
        if not yy.get("soundFile") or not os.path.isfile(src):
            raise RuntimeError("%s: 找不到音频源文件 %r" % (name, yy.get("soundFile")))
        sounds.append({
            "name": name,
            "audioGroup": (yy.get("audioGroupId") or {}).get("name", ""),
            "volume": float(yy.get("volume", 1.0)),
            "src": src,
            "srcBytes": os.path.getsize(src),
        })
    return sounds


def convert_one(task):
    """task = (name, src, outPath, quality, encoder, experimental, ffmpeg)。返回 (name, outPath)。"""
    name, src, out_path, quality, encoder, experimental, ffmpeg = task
    cmd = [
        ffmpeg, "-nostdin", "-hide_banner", "-loglevel", "error", "-y",
        "-i", src,
        "-ar", str(SAMPLE_RATE), "-ac", str(CHANNELS),
        "-c:a", encoder,
    ]
    if experimental:
        cmd += ["-strict", "experimental"]
    cmd += ["-q:a", str(quality), out_path]
    proc = subprocess.run(cmd, capture_output=True, text=True)
    if proc.returncode != 0 or not os.path.isfile(out_path):
        raise RuntimeError("%s: ffmpeg 失败: %s" % (name, proc.stderr.strip()[-300:]))
    return name, out_path


def probe_ogg(out_path, ffprobe):
    """返回 (durationSec, sampleRate, channels)。"""
    out = subprocess.run(
        [ffprobe, "-v", "error", "-select_streams", "a:0",
         "-show_entries", "stream=sample_rate,channels:format=duration",
         "-of", "json", out_path],
        capture_output=True, text=True, check=True,
    ).stdout
    info = json.loads(out)
    stream = info["streams"][0]
    return float(info["format"]["duration"]), int(stream["sample_rate"]), int(stream["channels"])


def main():
    ap = argparse.ArgumentParser(description="FVM-Reborn 音频离线编译（FVMPAK01）")
    ap.add_argument("--ffmpeg", default=FFMPEG, help="ffmpeg 路径")
    ap.add_argument("--ffprobe", default=FFPROBE, help="ffprobe 路径")
    ap.add_argument("--workers", type=int, default=8, help="并发转码线程数（默认 8）")
    ap.add_argument("--quality", type=float, default=VORBIS_QUALITY, help="Vorbis 质量 -1~10（默认 5）")
    ap.add_argument("--out-dir", default=PACK_DIR, help="输出目录")
    ap.add_argument("--encoder", default=None, choices=["libvorbis", "vorbis"], help="强制指定 Vorbis 编码器（默认自动探测）")
    args = ap.parse_args()

    for tool in (args.ffmpeg, args.ffprobe):
        if shutil.which(tool) is None:
            sys.exit("找不到 %s，请用 --ffmpeg / --ffprobe 指定路径" % tool)
    encoder, experimental, fell_back = pick_encoder(args.ffmpeg, args.encoder)
    if fell_back:
        print("  ! 警告：%s 未编译 libvorbis，回退到 ffmpeg 内置 vorbis 编码器（-strict experimental）。"
              "输出仍是标准 OGG Vorbis，但同码率下音质略低于 libvorbis；"
              "如需 libvorbis 请安装带 --enable-libvorbis 的 ffmpeg 后重跑。" % args.ffmpeg, file=sys.stderr)

    t0 = time.time()
    sounds = collect_sounds()
    print("音频 %d 路，转码为 %dHz %d 声道 OGG Vorbis（%s，q=%g，%d 线程）..." % (
        len(sounds), SAMPLE_RATE, CHANNELS, encoder, args.quality, args.workers))

    tmp_dir = tempfile.mkdtemp(prefix="fvm_audio_")
    try:
        tasks = [(s["name"], s["src"], os.path.join(tmp_dir, s["name"] + ".ogg"), args.quality, encoder,
                  experimental, args.ffmpeg)
                 for s in sounds]
        ogg_paths, failed = {}, []
        with ThreadPoolExecutor(max_workers=max(1, args.workers)) as pool:
            for future in [pool.submit(convert_one, t) for t in tasks]:
                try:
                    name, out_path = future.result()
                    ogg_paths[name] = out_path
                except Exception as exc:
                    failed.append(str(exc))
                    print("  ! %s" % exc, file=sys.stderr)
        if failed:
            sys.exit("%d 路音频转码失败" % len(failed))

        manifest = {"version": 1, "sampleRate": SAMPLE_RATE, "channels": CHANNELS, "codec": "vorbis",
                    "encoder": encoder, "quality": args.quality, "sounds": []}
        entries = []
        for s in sounds:
            ogg = ogg_paths[s["name"]]
            duration, sample_rate, channels = probe_ogg(ogg, args.ffprobe)
            if sample_rate != SAMPLE_RATE or channels != CHANNELS:
                print("  ! %s: 输出为 %dHz %d 声道，与预期不符" % (s["name"], sample_rate, channels), file=sys.stderr)
            manifest["sounds"].append({
                "name": s["name"],
                "audioGroup": s["audioGroup"],
                "volume": s["volume"],
                "file": s["name"] + ".ogg",
                "durationSec": round(duration, 3),
            })
            with open(ogg, "rb") as f:
                entries.append((s["name"] + ".ogg", FLAG_OGG, f.read(), 0, 0))
        entries.insert(0, ("audio_manifest.json", FLAG_JSON,
                           json.dumps(manifest, ensure_ascii=False, separators=(",", ":")).encode("utf-8"), 0, 0))
    finally:
        shutil.rmtree(tmp_dir, ignore_errors=True)

    if not os.path.isdir(args.out_dir):
        os.makedirs(args.out_dir)
    out_path = os.path.join(args.out_dir, "audio.fvmpak")
    write_fvmpak(out_path, entries)

    source_bytes = sum(s["srcBytes"] for s in sounds)
    print("写出 %s：%d 个条目，%.2f MB（源文件 %.2f MB），用时 %.1fs" % (
        os.path.relpath(out_path, PROJECT_ROOT), len(entries), os.path.getsize(out_path) / 1048576.0,
        source_bytes / 1048576.0, time.time() - t0))


if __name__ == "__main__":
    main()
