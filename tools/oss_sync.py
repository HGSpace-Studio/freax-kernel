#!/usr/bin/env python3
"""Publish Freax release artifacts to an OSS bucket, dry-run by default.

Credentials are read from an oss.env file (KEY=VALUE lines) and are never
printed, logged or embedded here. Every object key must live below the
"freax/" prefix; anything else aborts before a single byte is sent.

    python3 tools/oss_sync.py --env oss.env build/repo-m8-real artifacts/0.1.6
    python3 tools/oss_sync.py --env oss.env --apply build/repo-m8-real

--dry-run is the default. --apply performs signed PUT requests with the
standard OSS V1 (HMAC-SHA1) header signature.
"""
import argparse
import base64
import hashlib
import hmac
import os
import sys
import urllib.error
import urllib.request
from datetime import datetime, timezone
from email.utils import format_datetime
from pathlib import Path

REQUIRED = ("OSS_ACCESS_KEY_ID", "OSS_ACCESS_KEY_SECRET",
            "OSS_ENDPOINT", "OSS_BUCKET")
PREFIX = "freax/"
DEFAULT_ENV = os.path.expanduser("~/.config/freax/oss.env")
SECRET_KEYS = ("OSS_ACCESS_KEY_ID", "OSS_ACCESS_KEY_SECRET")


class OssError(Exception):
    pass


def load_env(path):
    path = Path(path)
    if not path.is_file():
        raise OssError("missing %s: no credentials, refusing to publish" % path)
    values = {}
    for number, raw in enumerate(path.read_text().splitlines(), 1):
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        key, sep, value = line.partition("=")
        if not sep or not key.strip():
            raise OssError("%s:%d: expected KEY=VALUE" % (path, number))
        values[key.strip()] = value.strip().strip('"').strip("'")
    missing = [name for name in REQUIRED if not values.get(name)]
    if missing:
        raise OssError("%s: missing required keys: %s" % (path, ", ".join(missing)))
    endpoint = values["OSS_ENDPOINT"]
    if "://" not in endpoint:
        endpoint = "https://" + endpoint
    values["OSS_ENDPOINT"] = endpoint.rstrip("/")
    return values


def check_key(key, prefix=PREFIX):
    if not key.startswith(prefix):
        raise OssError("refusing object key outside %s: %s" % (prefix, key))
    if ".." in key.split("/") or key.endswith("/") or "//" in key:
        raise OssError("refusing unsafe object key: %s" % key)
    if any(ord(ch) < 0x20 or ord(ch) > 0x7E for ch in key):
        raise OssError("refusing non-ASCII object key: %s" % key)
    return key


def iter_files(path):
    path = Path(path)
    if path.is_file():
        yield path
        return
    if not path.is_dir():
        raise OssError("missing source path: %s" % path)
    for child in sorted(path.rglob("*")):
        if child.is_file() and not child.name.startswith("."):
            yield child


def plan(sources, prefix):
    objects = []
    for spec in sources:
        path, sep, suffix = spec.partition("=")
        base = Path(path)
        if not base.exists():
            raise OssError("missing source path: %s" % path)
        root_name = base.name if base.is_dir() else ""
        for item in iter_files(base):
            if base.is_dir():
                rel = item.relative_to(base).as_posix()
                if sep:
                    clean = suffix.strip("/")
                    key = (clean + "/" + rel) if clean else rel
                else:
                    key = root_name + "/" + rel
            else:
                key = suffix.strip("/") if sep else item.name
            full = prefix + key
            objects.append({"key": check_key(full, prefix), "path": item,
                            "size": item.stat().st_size,
                            "sha256": digest(item)})
    seen = set()
    for entry in objects:
        if entry["key"] in seen:
            raise OssError("duplicate object key: " + entry["key"])
        seen.add(entry["key"])
    return objects


def digest(path):
    value = hashlib.sha256()
    with open(path, "rb") as handle:
        for chunk in iter(lambda: handle.read(1 << 20), b""):
            value.update(chunk)
    return value.hexdigest()


def signature(secret, verb, content_md5, content_type, date, resource):
    text = "\n".join([verb, content_md5, content_type, date, resource])
    raw = hmac.new(secret.encode(), text.encode("utf-8"), hashlib.sha1).digest()
    return base64.b64encode(raw).decode("ascii")


def put(env, entry):
    body = entry["path"].read_bytes()
    md5 = base64.b64encode(hashlib.md5(body).digest()).decode()
    content_type = "application/octet-stream"
    date = format_datetime(datetime.now(timezone.utc), usegmt=True)
    resource = "/%s/%s" % (env["OSS_BUCKET"], entry["key"])
    auth = "OSS %s:%s" % (env["OSS_ACCESS_KEY_ID"],
                          signature(env["OSS_ACCESS_KEY_SECRET"], "PUT", md5,
                                    content_type, date, resource))
    url = "%s/%s" % (env["OSS_ENDPOINT"], entry["key"])
    request = urllib.request.Request(url, data=body, method="PUT", headers={
        "Date": date, "Content-MD5": md5, "Content-Type": content_type,
        "Authorization": auth})
    try:
        with urllib.request.urlopen(request, timeout=60) as response:
            return response.status
    except urllib.error.HTTPError as error:
        detail = error.read(200).decode("utf-8", "replace")
        raise OssError("PUT %s: HTTP %d %s" % (entry["key"], error.code, detail))


def main(argv):
    parser = argparse.ArgumentParser(prog="oss_sync.py")
    parser.add_argument("sources", nargs="+", metavar="PATH[=KEY]",
                        help="file or directory to publish; optional key suffix")
    parser.add_argument("--env", default=os.environ.get("OSS_ENV_FILE", DEFAULT_ENV),
                        help="credential file, default oss.env")
    parser.add_argument("--prefix", default=PREFIX,
                        help="object key prefix, must stay inside freax/")
    parser.add_argument("--apply", action="store_true",
                        help="perform the upload (default is a dry run)")
    parser.add_argument("--plan-out", default=None,
                        help="write the object plan as JSON to this path")
    args = parser.parse_args(argv)
    prefix = args.prefix if args.prefix.endswith("/") else args.prefix + "/"
    if not prefix.startswith(PREFIX) or ".." in prefix.split("/"):
        raise SystemExit("oss_sync: --prefix must stay inside " + PREFIX)
    try:
        env = load_env(args.env)
        objects = plan(args.sources, prefix)
    except OssError as error:
        print("oss_sync: error: %s" % error, file=sys.stderr)
        print("oss_sync: no upload performed", file=sys.stderr)
        return 2
    total = sum(entry["size"] for entry in objects)
    print("oss_sync: endpoint=%s bucket=%s prefix=%s objects=%d bytes=%d"
          % (env["OSS_ENDPOINT"], env["OSS_BUCKET"], prefix,
             len(objects), total))
    for entry in objects:
        print("  %-56s %10d %s" % (entry["key"], entry["size"], entry["sha256"]))
    if args.plan_out:
        import json
        Path(args.plan_out).write_text(json.dumps({
            "format": "FREAX-OSS-PLAN-1",
            "endpoint": env["OSS_ENDPOINT"],
            "bucket": env["OSS_BUCKET"],
            "prefix": prefix,
            "objects": [{"key": e["key"], "path": str(e["path"]),
                         "size": e["size"], "sha256": e["sha256"]}
                        for e in objects]}, indent=2, sort_keys=True) + "\n")
    if not args.apply:
        print("oss_sync: dry-run, nothing uploaded (use --apply to publish)")
        return 0
    for entry in objects:
        try:
            status = put(env, entry)
        except OssError as error:
            print("oss_sync: error: %s" % error, file=sys.stderr)
            return 1
        print("oss_sync: PUT %s HTTP %d" % (entry["key"], status))
    print("oss_sync: uploaded objects=%d bytes=%d" % (len(objects), total))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
