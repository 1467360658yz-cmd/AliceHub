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
       Audit (and with `--apply`, set) `Cache-Control: public, max-age=86400, no-transform`
       on `*/files/*` payload objects in an R2 bucket so Cloudflare edge caches
       206 Range slices cleanly without gzip-transforming binary `.afa`/`.ald` data.
  3. unpack-zip-manifest
       Unpack an `extract: true` monolithic ZIP inside a game manifest (e.g.
       `pascha3` `Data.zip`) into loose files on R2 and update `manifest.json`
       so Web Player can stream it on demand.
  4. repack-rar-mods
       Convert `.rar` mod releases in `<slug>/files/mods/index.json` (e.g.
       `rance10`) into Method-0 STORE `.zip` archives so Web Player mounts them
       with zero extraction via HTTP Range (`inspectRemoteZipLayout`).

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
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path
from typing import Any


IMMUTABLE_CACHE_CONTROL = "public, max-age=86400, no-transform"
MANIFEST_CACHE_CONTROL = "public, max-age=300, no-transform"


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
                "AllowedOrigins": ["https://alice.000.moe", "http://localhost:*", "http://127.0.0.1:*"],
                "AllowedMethods": ["GET", "HEAD"],
                "AllowedHeaders": ["Range", "If-Range", "If-None-Match", "Origin"],
                "ExposeHeaders": ["Content-Range", "Content-Length", "Accept-Ranges", "ETag"],
                "MaxAgeSeconds": 86400,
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
    norm = posixpath.normpath(raw.replace("\\", "/")).lstrip("/")
    if not norm or norm in (".", "..") or norm.startswith("../"):
        return ""
    parts = [p for p in norm.split("/") if p and p not in (".", "..")]
    return "/".join(parts)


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
            if "/files/" not in key:
                continue
            target_cc = MANIFEST_CACHE_CONTROL if key.endswith(".json") else IMMUTABLE_CACHE_CONTROL
            checked += 1
            head = client.head_object(Bucket=bucket, Key=key)
            current_cc = (head.get("CacheControl") or "").strip()
            if current_cc == target_cc:
                continue
            needs_update += 1
            if not args.apply:
                print(f"[DRY-RUN] {key}: {current_cc!r} -> {target_cc!r}")
                continue
            content_type = head.get("ContentType") or mimetypes.guess_type(key)[0] or "application/octet-stream"
            metadata = head.get("Metadata") or {}
            client.copy_object(
                Bucket=bucket,
                Key=key,
                CopySource={"Bucket": bucket, "Key": key},
                MetadataDirective="REPLACE",
                CacheControl=target_cc,
                ContentType=content_type,
                Metadata=metadata,
            )
            updated += 1
            if updated % 50 == 0:
                print(f"[APPLY] Updated {updated} objects…")

    mode = "APPLY" if args.apply else "DRY-RUN"
    print(f"[{mode}] Checked {checked} payload objects; needs_update={needs_update}, updated={updated}.")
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
    existing_paths = {str(f.get("path", "")).lower() for f in new_files}

    with tempfile.TemporaryDirectory(prefix="alicehub_r2_unpack_") as tmpdir:
        tmp = Path(tmpdir)
        for zentry in target_zips:
            zkey = f"{slug}/files/{zentry['key']}"
            local_zip = tmp / posixpath.basename(zentry["path"])
            print(f"Downloading s3://{bucket}/{zkey} ({zentry.get('size', 0)} bytes)…")
            client.download_file(bucket, zkey, str(local_zip))

            with zipfile.ZipFile(local_zip, "r") as zf:
                infos = [i for i in zf.infolist() if not i.is_dir()]
                print(f"Inspecting {zentry['path']}: {len(infos)} files")
                for info in infos:
                    rel = sanitize_rel_path(info.filename)
                    if not rel or rel.startswith("__MACOSX/"):
                        continue
                    out_path = tmp / "extracted" / rel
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
                    if rel.lower() not in existing_paths:
                        new_files.append(
                            {
                                "path": rel,
                                "key": rel,
                                "size": size,
                                "sha256": digest,
                                "extract": False,
                            }
                        )
                        existing_paths.add(rel.lower())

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
        ("unrar", ["unrar", "x", "-o+", "-idq"]),
        ("7z", ["7z", "x", "-y", "-bd"]),
        ("bsdtar", ["bsdtar", "-xf"]),
    ):
        if shutil.which(tool):
            return argv
    raise SystemExit("No RAR extractor found in PATH (install `unrar`, `7z`, or `bsdtar`).")


def repack_dir_as_store_zip(src_dir: Path, dst_zip: Path) -> int:
    count = 0
    with zipfile.ZipFile(dst_zip, "w", compression=zipfile.ZIP_STORED, allowZip64=True) as zf:
        for path in sorted(src_dir.rglob("*")):
            if not path.is_file():
                continue
            rel = sanitize_rel_path(path.relative_to(src_dir).as_posix())
            if not rel:
                continue
            zf.write(path, arcname=rel)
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

    candidates = [r for r in releases if str(r.get("fileName", "")).lower().endswith(".rar")]
    if not candidates:
        print(f"No .rar releases found in {index_key}.")
        return 0

    extractor = find_rar_extractor()
    added = 0

    with tempfile.TemporaryDirectory(prefix="alicehub_r2_rar_") as tmpdir:
        tmp = Path(tmpdir)
        for row in candidates:
            rar_name = str(row["fileName"])
            zip_name = rar_name[:-4] + ".zip"
            if zip_name.lower() in existing_names:
                print(f"Skipping {rar_name}: {zip_name} already present in index.json")
                continue
            rar_key = f"{slug}/files/{row['key']}"
            zip_rel_key = posixpath.join(posixpath.dirname(row["key"]), zip_name)
            zip_r2_key = f"{slug}/files/{zip_rel_key}"

            if not args.apply:
                print(f"[DRY-RUN] Would repack s3://{bucket}/{rar_key} -> s3://{bucket}/{zip_r2_key} (Method 0 STORE)")
                added += 1
                continue

            local_rar = tmp / rar_name
            extract_dir = tmp / ("extract_" + hashlib.md5(rar_name.encode()).hexdigest()[:8])
            extract_dir.mkdir(parents=True, exist_ok=True)
            local_zip = tmp / zip_name

            print(f"Downloading s3://{bucket}/{rar_key}…")
            client.download_file(bucket, rar_key, str(local_rar))

            if extractor[0] == "unrar":
                cmd = [*extractor, str(local_rar), str(extract_dir) + "/"]
            elif extractor[0] == "7z":
                cmd = [*extractor, f"-o{extract_dir}", str(local_rar)]
            else:
                cmd = [*extractor, str(local_rar), "-C", str(extract_dir)]
            subprocess.run(cmd, check=True)

            file_count = repack_dir_as_store_zip(extract_dir, local_zip)
            digest = sha256_file(local_zip)
            size = local_zip.stat().st_size
            print(f"Uploading {zip_r2_key} ({file_count} files, {size} B, STORE)…")
            client.upload_file(
                str(local_zip),
                bucket,
                zip_r2_key,
                ExtraArgs={"CacheControl": IMMUTABLE_CACHE_CONTROL, "ContentType": "application/zip"},
            )
            new_row = dict(row)
            new_row["fileName"] = zip_name
            new_row["key"] = zip_rel_key
            new_row["size"] = size
            new_row["sha256"] = digest
            releases.append(new_row)
            existing_names.add(zip_name.lower())
            added += 1

    if args.apply and added > 0:
        doc["releases"] = releases
        client.put_object(
            Bucket=bucket,
            Key=index_key,
            Body=json.dumps(doc, ensure_ascii=False, indent=2).encode("utf-8"),
            ContentType="application/json; charset=utf-8",
            CacheControl=MANIFEST_CACHE_CONTROL,
        )
        print(f"[APPLY] Added {added} Method-0 STORE .zip mod release(s) to {index_key}.")
    else:
        print(f"[DRY-RUN] {added} .rar release(s) ready to repack into Method-0 STORE .zip.")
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

    p_cc = sub.add_parser("cache-headers", help="Audit/update Cache-Control headers on */files/* objects")
    p_cc.add_argument("--prefix", default="", help="Optional S3 key prefix (e.g. rance10/)")
    p_cc.set_defaults(func=cmd_cache_headers)

    p_unpack = sub.add_parser("unpack-zip-manifest", help="Unpack monolithic extract:true ZIP in a game manifest")
    p_unpack.add_argument("--slug", required=True, help="Game slug on R2 (e.g. pascha3)")
    p_unpack.add_argument("--only-zip", default="", help="Optional single ZIP filename to unpack (e.g. Data.zip)")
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
