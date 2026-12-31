# Freax OSS publishing (tools/oss_sync.py)

`tools/oss_sync.py` publishes Freax release artifacts (repository pool, SBOM,
ISO/IMG) to the project OSS bucket. It is **dry-run by default** and refuses to
run at all when credentials are missing.

## Credentials

Credentials live in `~/.config/freax/oss.env`, as `KEY=VALUE` lines. Required keys:

| key | meaning |
|---|---|
| `OSS_ACCESS_KEY_ID` | AccessKey id |
| `OSS_ACCESS_KEY_SECRET` | AccessKey secret |
| `OSS_ENDPOINT` | e.g. `https://oss-cn-hangzhou.aliyuncs.com` |
| `OSS_BUCKET` | target bucket |

`oss.env` is never committed, never printed, and no secret is embedded in the
tool. `OSS_ENV_FILE` overrides the default path.

## Status of this run (Freax 0.1.6, agent D)

**No upload was performed.** The workdir has no `oss.env`
(`find . -name oss.env` returns nothing), so `tools/oss_sync.py` exits with
status 2 and the message:

```
oss_sync: error: missing oss.env: no credentials, refusing to publish
oss_sync: no upload performed
```

Consequently the OSS pipeline is *implemented and self-checked for its refusal
path only*; the signed PUT path is exercised by no evidence in this run. It
must be treated as unproven until a maintainer runs it with real credentials in
a controlled environment.

## Usage

```sh
# dry run (default): list object keys, sizes and sha256
python3 tools/oss_sync.py --env oss.env build/repo-m8-real artifacts/0.1.6

# write the plan as JSON for review
python3 tools/oss_sync.py --env oss.env --plan-out evidence/oss-plan.json \
        build/repo-m8-real

# real upload (maintainer only, never in CI without credentials)
python3 tools/oss_sync.py --env oss.env --apply build/repo-m8-real
```

Every object key is prefixed with `freax/` (`--prefix` may only narrow inside
that prefix). A key that escapes the prefix, contains `..`, `//`, a trailing
`/`, or non-ASCII bytes aborts the whole run before any request is made, so a
mis-specified source directory cannot publish outside `freax/`.

Objects map to `freax/<directory>/<relative path>` (or
`freax/<directory>/<KEY suffix>` when `PATH=KEY` is used). The upload uses the
standard OSS V1 header signature (HMAC-SHA1 over verb, `Content-MD5`,
`Content-Type`, `Date` and the canonicalized resource), implemented with the
Python standard library only - no extra dependencies and no third-party SDK.

## Guardrails

- dry run is the default; `--apply` is explicit
- missing/incomplete `oss.env` -> exit 2, nothing sent
- keys outside `freax/` -> abort
- no credentials in code, logs, patch or evidence files
- no network access in this run
