#!/usr/bin/env python3
"""
AliceHub Web Player — Phase 3 Cloudflare R2 Streaming Optimization CLI

Dry-run by default; pass `--apply` to mutate objects in Cloudflare R2.

Subcommands:
  1. cloudflare-rule
       Print a ready-to-paste Cloudflare Cache Rule & CORS recommendation for
       optimal HTTP Range streaming (`no-transform`, immutable `/files/*` TTL,
       short TTL for `manifest.json` / `index.json`).
  2. cache-headers
       Audit (and with `--apply`, set) `Cache-Control` headers on payload objects
       and `manifest.json` / `index.json` files in an R2 bucket (using multipart
       copy for objects >= 4 GiB and preserving ContentEncoding/ContentDisposition).
  3. unpack-zip-manifest
       Unpack an `extract: true` monolithic ZIP inside a game manifest (e.g.
       `pascha3` `Data.zip`) into loose files on R2 and update `manifest.json`
       so Web Player can stream it on demand.
  4. repack-rar-mods
       Convert `.rar` mod releases in `<slug>/files/mods/index.json` (e.g.
       `rance10`) into Method-0 STORE `.zip` archives and update `index.json`
       in-place so Web Player mounts them with zero extraction via HTTP Range.

Environment variables (S3-compatible R2 API):
  R2_ENDPOINT_URL       e.g. https://<account-id>.r2.cloudflarestorage.com
  R2_ACCESS_KEY_ID      R2 S3 API Access Key ID
  R2_SECRET_ACCESS_KEY  R2 S3 API Secret Access Key
  R2_BUCKET             Bucket name (optional if passed via `--bucket`)
"""

from __future__ import annotations

import argparse
import hashlib
import json
import mimetypes
import os
import posixpath
import shutil
import stat
import subprocess
import tempfile
import zipfile
from pathlib import Path
from typing import Any


IMMUTABLE_CACHE_CONTROL = "public, max-age=86400, no-transform"
MANIFEST_CACHE_CONTROL = "public, max-age=300, no-transform"
MULTIPART_COPY_THRESHOLD = 4 * 1024 * 1024 * 1024  # 4 GiB (below S3/R2 5 GiB single-copy limit)
MULTIPART_COPY_PART_SIZE = 256 * 1024 * 1024       # 256 MiB parts

KNOWN_GAME_SUBDIRS = frozenset({
    "data", "bgm", "cg", "movie", "music", "voice", "sound", "script",
    "font", "fonts", "nspic", "nspicdsr", "mai", "flat", "resource",
    "resources", "system", "se", "wav", "ogg", "midi", "savedata", "manual",
})

ROOT_GAME_ASSET_EXTS = (".ain", ".ini", ".afa", ".ald", ".ex", ".dat", ".chs", ".tbl")


def build_cloudflare_rule_doc(hostname: str) -> dict[str, Any]:
    return {
        "hostname": hostname,
        "recommended_cache_rules": [
            {
                "name": "AliceHub Web Range Payload Cache",
                "expression": f'(http.host eq "{hostname}" and contains(http.request.uri.path, "/files/") and not ends_with(http.request.uri.path, ".json"))',
                "action": "set_cache_settings",
                "action_parameters": {
                    "cache": True,
                    "edge_ttl": {"mode": "override_origin", "default": 86400},
                    "browser_ttl": {"mode": "respect_origin"},
                },
                "origin_cache_control": IMMUTABLE_CACHE_CONTROL,
            },
            {
                "name": "AliceHub Web Manifest Short Cache",
                "expression": f'(http.host eq "{hostname}" and (ends_with(http.request.uri.path, "/manifest.json") or ends_with(http.request.uri.path, "/index.json")))',
                "action": "set_cache_settings",
                "action_parameters": {
                    "cache": True,
                    "edge_ttl": {"mode": "override_origin", "default": 300},
                    "browser_ttl": {"mode": "respect_origin"},
                },
                "origin_cache_control": MANIFEST_CACHE_CONTROL,
            },
        ],
        "recommended_r2_cors": [
            {
                "AllowedOrigins": [
                    "https://alice.000.moe",
                    "http://localhost:8080",
                    "http://127.0.0.1:8080",
                ],
                "AllowedMethods": ["GET", "HEAD"],
                "AllowedHeaders": ["Range", "If-Range", "If-None-Match", "Origin"],
                "ExposeHeaders": ["Content-Range", "Content-Length", "Accept-Ranges", "ETag"],
                "MaxAgeSeconds": 86400,
                "_note": "Cloudflare R2 CORS rejects wildcard ports like localhost:*; list explicit dev ports.",
            }
        ],
    }


def make_r2_client(args: argparse.Namespace):
    try:
        import boto3  # type: ignore
        from botocore.config import Config  # type: ignore
    except ImportError as exc:
        raise SystemExit(
            "boto3 is required to connect to Cloudflare R2. Install with: pip install boto3"
        ) from exc

    endpoint = args.endpoint or os.environ.get("R2_ENDPOINT_URL", "").strip()
    access_key = args.access_key or os.environ.get("R2_ACCESS_KEY_ID", "").strip()
    secret_key = args.secret_key or os.environ.get("R2_SECRET_ACCESS_KEY", "").strip()
    if not endpoint or not access_key or not secret_key:
        raise SystemExit(
            "Missing R2 credentials. Set R2_ENDPOINT_URL, R2_ACCESS_KEY_ID, and R2_SECRET_ACCESS_KEY "
            "(or pass --endpoint / --access-key / --secret-key)."
        )
    return boto3.client(
        "s3",
        endpoint_url=endpoint,
        aws_access_key_id=access_key,
        aws_secret_access_key=secret_key,
        region_name="auto",
        config=Config(signature_version="s3v4"),
    )


def require_bucket(args: argparse.Namespace) -> str:
    bucket = (args.bucket or os.environ.get("R2_BUCKET", "")).strip()
    if not bucket:
        raise SystemExit("Missing bucket name. Pass --bucket <name> or set R2_BUCKET.")
    return bucket


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        while True:
            chunk = f.read(1024 * 1024)
            if not chunk:
                break
            h.update(chunk)
    return h.hexdigest()


def sanitize_rel_path(raw: str) -> str:
    """Strictly validate a relative POSIX archive/R2 key path (no traversal, drive letters, or control chars)."""
    if not isinstance(raw, str) or not raw:
        return ""
    if raw.startswith("/") or raw.startswith("\\") or ":" in raw:
        return ""
    if any(ord(ch) < 0x20 for ch in raw):
        return ""
    parts = raw.replace("\\", "/").split("/")
    clean: list[str] = []
    for seg in parts:
        if not seg:
            continue
        if seg in (".", ".."):
            return ""
        clean.append(seg)
    return "/".join(clean)


def sanitize_basename(raw: str) -> str:
    if not isinstance(raw, str) or not raw or raw.startswith("-"):
        return ""
    if "/" in raw or "\\" in raw or ":" in raw or raw in (".", ".."):
        return ""
    if any(ord(ch) < 0x20 for ch in raw):
        return ""
    return raw


def decode_zip_member_name(info: zipfile.ZipInfo) -> str:
    if info.flag_bits & 0x800:
        return info.filename
    try:
        return info.filename.encode("cp437").decode("cp932")
    except (UnicodeEncodeError, UnicodeDecodeError):
        return info.filename


def is_zip_symlink(info: zipfile.ZipInfo) -> bool:
    return stat.S_ISLNK((info.external_attr >> 16) & 0xFFFF)


def detect_wrapper_prefix(paths: list[str]) -> str:
    if not paths:
        return ""
    tops = {p.split("/", 1)[0] if "/" in p else "" for p in paths}
    if len(tops) != 1:
        return ""
    only_top = next(iter(tops))
    if not only_top or only_top.lower() in KNOWN_GAME_SUBDIRS:
        return ""
    prefix = f"{only_top}/"
    inner = [p[len(prefix):] for p in paths if p.startswith(prefix)]
    if len(inner) != len(paths):
        return ""
    if any("/" not in p and p.lower().endswith(ROOT_GAME_ASSET_EXTS) for p in inner):
        return prefix
    return ""


def _preserved_object_headers(head: dict[str, Any], key: str, target_cc: str) -> dict[str, Any]:
    extra: dict[str, Any] = {
        "CacheControl": target_cc,
        "ContentType": head.get("ContentType") or mimetypes.guess_type(key)[0] or "application/octet-stream",
        "Metadata": head.get("Metadata") or {},
    }
    for field in ("ContentEncoding", "ContentDisposition", "ContentLanguage", "Expires"):
        if head.get(field) is not None:
            extra[field] = head[field]
    return extra


def _copy_in_place_with_headers(client, bucket: str, key: str, size: int, extra: dict[str, Any]) -> None:
    if size < MULTIPART_COPY_THRESHOLD:
        client.copy_object(
            Bucket=bucket,
            Key=key,
            CopySource={"Bucket": bucket, "Key": key},
            MetadataDirective="REPLACE",
            **extra,
        )
        return

    mpu = client.create_multipart_upload(Bucket=bucket, Key=key, **extra)
    upload_id = mpu["UploadId"]
    parts: list[dict[str, Any]] = []
    try:
        offset = 0
        part_num = 1
        while offset < size:
            end = min(size - 1, offset + MULTIPART_COPY_PART_SIZE - 1)
            resp = client.upload_part_copy(
                Bucket=bucket,
                Key=key,
                UploadId=upload_id,
                PartNumber=part_num,
                CopySource={"Bucket": bucket, "Key": key},
                CopySourceRange=f"bytes={offset}-{end}",
            )
            parts.append({"ETag": resp["CopyPartResult"]["ETag"], "PartNumber": part_num})
            offset = end + 1
            part_num += 1
        client.complete_multipart_upload(
            Bucket=bucket,
            Key=key,
            UploadId=upload_id,
            MultipartUpload={"Parts": parts},
        )
    except Exception:
        client.abort_multipart_upload(Bucket=bucket, Key=key, UploadId=upload_id)
        raise


def cmd_cloudflare_rule(args: argparse.Namespace) -> int:
    doc = build_cloudflare_rule_doc(args.hostname)
    print(json.dumps(doc, ensure_ascii=False, indent=2))
    return 0


def cmd_cache_headers(args: argparse.Namespace) -> int:
    bucket = require_bucket(args)
    client = make_r2_client(args)
    paginator = client.get_paginator("list_objects_v2")
    list_kwargs: dict[str, Any] = {"Bucket": bucket}
    if args.prefix:
        list_kwargs["Prefix"] = args.prefix

    checked = 0
    needs_update = 0
    updated = 0

    for page in paginator.paginate(**list_kwargs):
        for obj in page.get("Contents", []):
            key = obj["Key"]
            if key.endswith("/"):
                continue
            is_manifest = key.endswith("/manifest.json") or key.endswith("/index.json") or key in ("manifest.json", "index.json")
            if "/files/" not in key and not is_manifest:
                continue
            target_cc = MANIFEST_CACHE_CONTROL if (is_manifest or key.endswith(".json")) else IMMUTABLE_CACHE_CONTROL
            checked += 1
            head = client.head_object(Bucket=bucket, Key=key)
            current_cc = (head.get("CacheControl") or "").strip()
            if current_cc == target_cc:
                continue
            needs_update += 1
            size = int(obj.get("Size") or head.get("ContentLength") or 0)
            if not args.apply:
                mp = " (multipart)" if size >= MULTIPART_COPY_THRESHOLD else ""
                print(f"[DRY-RUN] {key}{mp}: {current_cc!r} -> {target_cc!r}")
                continue
            extra = _preserved_object_headers(head, key, target_cc)
            _copy_in_place_with_headers(client, bucket, key, size, extra)
            updated += 1
            if updated % 50 == 0:
                print(f"[APPLY] Updated {updated} objects…")

    mode = "APPLY" if args.apply else "DRY-RUN"
    print(f"[{mode}] Checked {checked} objects; needs_update={needs_update}, updated={updated}.")
    return 0


def cmd_unpack_zip_manifest(args: argparse.Namespace) -> int:
    bucket = require_bucket(args)
    client = make_r2_client(args)
    slug = args.slug.strip("/")
    manifest_key = f"{slug}/manifest.json"
    obj = client.get_object(Bucket=bucket, Key=manifest_key)
    manifest = json.loads(obj["Body"].read().decode("utf-8"))
    files = list(manifest.get("files") or [])

    target_zips = [
        f
        for f in files
        if f.get("extract")
        and str(f.get("path", "")).lower().endswith(".zip")
        and posixpath.basename(str(f.get("path", ""))).lower() != "manual.zip"
    ]
    if args.only_zip:
        target_zips = [f for f in target_zips if posixpath.basename(f.get("path", "")).lower() == args.only_zip.lower()]

    if not target_zips:
        print(f"No extractable ZIP entries found in {manifest_key}.")
        return 0

    new_files = [f for f in files if f not in target_zips]
    index_by_lower: dict[str, int] = {str(f.get("path", "")).lower(): i for i, f in enumerate(new_files)}

    with tempfile.TemporaryDirectory(prefix="alicehub_r2_unpack_") as tmpdir:
        tmp = Path(tmpdir)
        extract_root = (tmp / "extracted").resolve()
        extract_root.mkdir(parents=True, exist_ok=True)

        for idx, zentry in enumerate(target_zips):
            safe_zkey = sanitize_rel_path(str(zentry.get("key", "")))
            if not safe_zkey:
                raise RuntimeError(f"Refusing unsafe manifest ZIP key: {zentry.get('key')!r}")
            zkey = f"{slug}/files/{safe_zkey}"
            local_zip = tmp / f"archive_{idx}.zip"
            print(f"Downloading s3://{bucket}/{zkey} ({zentry.get('size', 0)} bytes)…")
            client.download_file(bucket, zkey, str(local_zip))

            expected_size = int(zentry.get("size") or 0)
            if expected_size > 0 and local_zip.stat().st_size != expected_size:
                raise RuntimeError(f"Downloaded size mismatch for {zkey}: got {local_zip.stat().st_size}, expected {expected_size}")
            expected_sha = str(zentry.get("sha256") or "").strip().lower()
            if expected_sha and sha256_file(local_zip) != expected_sha:
                raise RuntimeError(f"Downloaded SHA-256 mismatch for {zkey}")

            with zipfile.ZipFile(local_zip, "r") as zf:
                raw_infos = [i for i in zf.infolist() if not i.is_dir() and not is_zip_symlink(i)]
                decoded: list[tuple[zipfile.ZipInfo, str]] = []
                for info in raw_infos:
                    rel = sanitize_rel_path(decode_zip_member_name(info))
                    if not rel or rel.startswith("__MACOSX/"):
                        continue
                    decoded.append((info, rel))

                strip_prefix = args.strip_prefix.strip("/") + "/" if args.strip_prefix else detect_wrapper_prefix([r for _, r in decoded])
                print(f"Inspecting {zentry['path']}: {len(decoded)} files (strip_prefix={strip_prefix!r})")

                for info, raw_rel in decoded:
                    rel = raw_rel[len(strip_prefix):] if (strip_prefix and raw_rel.startswith(strip_prefix)) else raw_rel
                    rel = sanitize_rel_path(rel)
                    if not rel:
                        continue
                    out_path = (extract_root / rel).resolve()
                    if not out_path.is_relative_to(extract_root):
                        raise RuntimeError(f"Refusing ZIP entry escaping extraction root: {rel!r}")
                    out_path.parent.mkdir(parents=True, exist_ok=True)
                    with zf.open(info, "r") as src, out_path.open("wb") as dst:
                        shutil.copyfileobj(src, dst, 1024 * 1024)
                    digest = sha256_file(out_path)
                    size = out_path.stat().st_size
                    r2_file_key = f"{slug}/files/{rel}"
                    if args.apply:
                        ctype = mimetypes.guess_type(rel)[0] or "application/octet-stream"
                        client.upload_file(
                            str(out_path),
                            bucket,
                            r2_file_key,
                            ExtraArgs={"CacheControl": IMMUTABLE_CACHE_CONTROL, "ContentType": ctype},
                        )
                    else:
                        print(f"  [DRY-RUN] upload {r2_file_key} ({size} B, sha256={digest[:12]}…)")
                    out_path.unlink(missing_ok=True)

                    entry_doc = {
                        "path": rel,
                        "key": rel,
                        "size": size,
                        "sha256": digest,
                        "extract": False,
                    }
                    low = rel.lower()
                    if low in index_by_lower:
                        new_files[index_by_lower[low]] = entry_doc
                    else:
                        index_by_lower[low] = len(new_files)
                        new_files.append(entry_doc)

            local_zip.unlink(missing_ok=True)

    manifest["files"] = new_files
    manifest["totalBytes"] = sum(int(f.get("size") or 0) for f in new_files)
    encoded = json.dumps(manifest, ensure_ascii=False, indent=2).encode("utf-8")
    if args.apply:
        client.put_object(
            Bucket=bucket,
            Key=manifest_key,
            Body=encoded,
            ContentType="application/json; charset=utf-8",
            CacheControl=MANIFEST_CACHE_CONTROL,
        )
        print(f"[APPLY] Updated {manifest_key} with {len(new_files)} files ({manifest['totalBytes']} bytes).")
    else:
        print(f"[DRY-RUN] Would update {manifest_key}: {len(files)} -> {len(new_files)} entries.")
    return 0


def find_rar_extractor() -> list[str]:
    for tool, argv in (
        ("unrar", ["unrar", "x", "-o+", "-ol-", "-idq"]),
        ("7z", ["7z", "x", "-y", "-bd"]),
        ("bsdtar", ["bsdtar", "-xf"]),
    ):
        if shutil.which(tool):
            return argv
    raise SystemExit("No RAR extractor found in PATH (install `unrar`, `7z`, or `bsdtar`).")


def validate_rar_archive_members(tool: str, rar_path: Path) -> None:
    """Reject traversal, absolute paths, and symlink/hardlink entries before extracting a remote .rar."""
    if tool == "unrar":
        res = subprocess.run(["unrar", "lb", str(rar_path)], check=True, capture_output=True, text=True)
        for line in res.stdout.splitlines():
            line = line.strip()
            if line and not sanitize_rel_path(line):
                raise RuntimeError(f"Refusing unsafe RAR member path: {line!r}")
    elif tool == "7z":
        res = subprocess.run(["7z", "l", "-slt", str(rar_path)], check=True, capture_output=True, text=True)
        for line in res.stdout.splitlines():
            if line.startswith("Path = "):
                p = line[len("Path = "):].strip()
                if p == str(rar_path):
                    continue
                if p and not sanitize_rel_path(p):
                    raise RuntimeError(f"Refusing unsafe RAR member path: {p!r}")
            elif line.startswith("Symbolic Link =") and line.split("=", 1)[1].strip():
                raise RuntimeError(f"Refusing symbolic link entry inside RAR archive: {line}")
            elif line.startswith("Hard Link =") and line.split("=", 1)[1].strip():
                raise RuntimeError(f"Refusing hard link entry inside RAR archive: {line}")
            elif line.startswith("Attributes = "):
                attr = line[len("Attributes = "):].strip()
                if "L" in attr or any(tok.startswith("l") for tok in attr.split()):
                    raise RuntimeError(f"Refusing link entry inside RAR archive: {line}")
    else:
        res = subprocess.run(["bsdtar", "-tvf", str(rar_path)], check=True, capture_output=True, text=True)
        for line in res.stdout.splitlines():
            if not line.strip():
                continue
            if line.startswith(("l", "h")):
                raise RuntimeError(f"Refusing link entry inside RAR archive: {line}")
            parts = line.split(None, 8)
            if len(parts) >= 9 and not sanitize_rel_path(parts[8].strip()):
                raise RuntimeError(f"Refusing unsafe RAR member path: {parts[8]!r}")


def repack_dir_as_store_zip(src_dir: Path, dst_zip: Path) -> int:
    root_resolved = src_dir.resolve()
    count = 0
    with zipfile.ZipFile(dst_zip, "w", compression=zipfile.ZIP_STORED, allowZip64=True) as zf:
        for path in sorted(src_dir.rglob("*")):
            if path.is_symlink() or not path.is_file():
                continue
            resolved = path.resolve()
            if not resolved.is_relative_to(root_resolved):
                raise RuntimeError(f"Refusing extracted file escaping temp dir: {path}")
            rel = sanitize_rel_path(path.relative_to(src_dir).as_posix())
            if not rel:
                continue
            zf.write(resolved, arcname=rel)
            count += 1
    return count


def cmd_repack_rar_mods(args: argparse.Namespace) -> int:
    bucket = require_bucket(args)
    client = make_r2_client(args)
    slug = args.slug.strip("/")
    rel_dir = "cn-patch" if args.cn_patch else "mods"
    index_key = f"{slug}/files/{rel_dir}/index.json"

    obj = client.get_object(Bucket=bucket, Key=index_key)
    doc = json.loads(obj["Body"].read().decode("utf-8"))
    releases = list(doc.get("releases") or [])
    existing_names = {str(r.get("fileName", "")).lower() for r in releases}

    rar_indices = [i for i, r in enumerate(releases) if str(r.get("fileName", "")).lower().endswith(".rar")]
    if not rar_indices:
        print(f"No .rar releases found in {index_key}.")
        return 0

    extractor = find_rar_extractor() if args.apply else []
    converted = 0

    with tempfile.TemporaryDirectory(prefix="alicehub_r2_rar_") as tmpdir:
        tmp = Path(tmpdir)
        for idx in rar_indices:
            row = releases[idx]
            rar_name = sanitize_basename(str(row.get("fileName", "")))
            safe_row_key = sanitize_rel_path(str(row.get("key", "")))
            if not rar_name or not safe_row_key:
                raise RuntimeError(f"Refusing unsafe release metadata: fileName={row.get('fileName')!r}, key={row.get('key')!r}")
            zip_name = rar_name[:-4] + ".zip"
            if zip_name.lower() in existing_names:
                print(f"Skipping {rar_name}: {zip_name} already present in index.json")
                continue
            rar_key = f"{slug}/files/{safe_row_key}"
            zip_rel_key = posixpath.join(posixpath.dirname(safe_row_key), zip_name)
            zip_r2_key = f"{slug}/files/{zip_rel_key}"

            if not args.apply:
                print(
                    f"[DRY-RUN] Would repack s3://{bucket}/{rar_key} -> s3://{bucket}/{zip_r2_key} "
                    f"(Method 0 STORE, replacing index row {idx} in-place)"
                )
                converted += 1
                continue

            local_rar = tmp / f"src_{idx}.rar"
            extract_dir = tmp / f"extract_{idx}"
            extract_dir.mkdir(parents=True, exist_ok=True)
            local_zip = tmp / f"out_{idx}.zip"

            print(f"Downloading s3://{bucket}/{rar_key}…")
            client.download_file(bucket, rar_key, str(local_rar))
            expected_size = row.get("size")
            if expected_size is not None:
                actual_size = local_rar.stat().st_size
                if actual_size != int(expected_size):
                    raise RuntimeError(
                        f"Downloaded RAR size mismatch for {rar_key}: got {actual_size}, expected {int(expected_size)}"
                    )
            expected_sha = str(row.get("sha256") or "").strip().lower()
            if expected_sha:
                actual_sha = sha256_file(local_rar).lower()
                if actual_sha != expected_sha:
                    raise RuntimeError(
                        f"Downloaded RAR sha256 mismatch for {rar_key}: got {actual_sha}, expected {expected_sha}"
                    )
            validate_rar_archive_members(extractor[0], local_rar)

            if extractor[0] == "unrar":
                cmd = [*extractor, str(local_rar), str(extract_dir) + "/"]
            elif extractor[0] == "7z":
                cmd = [*extractor, f"-o{extract_dir}", str(local_rar)]
            else:
                cmd = [*extractor, str(local_rar), "-C", str(extract_dir)]
            subprocess.run(cmd, check=True)

            file_count = repack_dir_as_store_zip(extract_dir, local_zip)
            if file_count <= 0:
                raise RuntimeError(f"Refusing to upload empty ZIP repacked from {rar_key}")
            digest = sha256_file(local_zip)
            size = local_zip.stat().st_size
            print(f"Uploading {zip_r2_key} ({file_count} files, {size} B, STORE)…")
            client.upload_file(
                str(local_zip),
                bucket,
                zip_r2_key,
                ExtraArgs={"CacheControl": IMMUTABLE_CACHE_CONTROL, "ContentType": "application/zip"},
            )
            # Replace row in-place to preserve newest-first ordering and unique fileId
            # (the original .rar object remains in R2 for rollback).
            updated_row = dict(row)
            updated_row["fileName"] = zip_name
            updated_row["key"] = zip_rel_key
            updated_row["size"] = size
            updated_row["sha256"] = digest
            releases[idx] = updated_row
            existing_names.add(zip_name.lower())
            converted += 1

            local_rar.unlink(missing_ok=True)
            local_zip.unlink(missing_ok=True)
            shutil.rmtree(extract_dir, ignore_errors=True)

    if args.apply:
        if converted > 0:
            doc["releases"] = releases
            client.put_object(
                Bucket=bucket,
                Key=index_key,
                Body=json.dumps(doc, ensure_ascii=False, indent=2).encode("utf-8"),
                ContentType="application/json; charset=utf-8",
                CacheControl=MANIFEST_CACHE_CONTROL,
            )
        print(f"[APPLY] Repacked {converted} .rar release(s) to Method-0 STORE .zip in {index_key}.")
    else:
        print(f"[DRY-RUN] {converted} .rar release(s) ready to repack into Method-0 STORE .zip.")
    return 0


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description="AliceHub Web Player — Cloudflare R2 Range-Streaming Optimization Tool (dry-run by default)"
    )
    parser.add_argument("--endpoint", default="", help="R2 S3 endpoint URL (or R2_ENDPOINT_URL)")
    parser.add_argument("--access-key", default="", help="R2 Access Key ID (or R2_ACCESS_KEY_ID)")
    parser.add_argument("--secret-key", default="", help="R2 Secret Access Key (or R2_SECRET_ACCESS_KEY)")
    parser.add_argument("--bucket", default="", help="R2 bucket name (or R2_BUCKET)")
    parser.add_argument("--apply", action="store_true", help="Apply changes to R2 (default is dry-run)")

    sub = parser.add_subparsers(dest="command", required=True)

    p_cf = sub.add_parser("cloudflare-rule", help="Print recommended Cloudflare Cache Rule & R2 CORS JSON")
    p_cf.add_argument("--hostname", default="alicehub.000.moe", help="Public CDN hostname")
    p_cf.set_defaults(func=cmd_cloudflare_rule)

    p_cc = sub.add_parser("cache-headers", help="Audit/update Cache-Control headers on payload & manifest objects")
    p_cc.add_argument("--prefix", default="", help="Optional S3 key prefix (e.g. rance10/)")
    p_cc.set_defaults(func=cmd_cache_headers)

    p_unpack = sub.add_parser("unpack-zip-manifest", help="Unpack monolithic extract:true ZIP in a game manifest")
    p_unpack.add_argument("--slug", required=True, help="Game slug on R2 (e.g. pascha3)")
    p_unpack.add_argument("--only-zip", default="", help="Optional single ZIP filename to unpack (e.g. Data.zip)")
    p_unpack.add_argument("--strip-prefix", default="", help="Optional wrapper prefix to strip inside ZIP")
    p_unpack.set_defaults(func=cmd_unpack_zip_manifest)

    p_rar = sub.add_parser("repack-rar-mods", help="Convert .rar mod releases to Method-0 STORE .zip")
    p_rar.add_argument("--slug", required=True, help="Game slug on R2 (e.g. rance10)")
    p_rar.add_argument("--cn-patch", action="store_true", help="Target cn-patch/index.json instead of mods/index.json")
    p_rar.set_defaults(func=cmd_repack_rar_mods)

    return parser


def main(argv: list[str] | None = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
    return int(args.func(args))


if __name__ == "__main__":
    raise SystemExit(main())
