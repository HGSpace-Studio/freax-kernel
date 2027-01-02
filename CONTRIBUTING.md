# Contributing

Use a focused branch and pull request for each change. Keep the patch small enough to review, and explain behavior changes with a concrete reason or example.

## Before you start

1. Read [the build guide](Documentation/build-and-test.md) and the relevant subsystem notes.
2. Check the current source and ABI definitions before changing interfaces.
3. Use `develop` as the GitFlow integration branch when it exists. This repository currently has only `main`, so branch from an up-to-date `main` until maintainers create `develop`.
4. Name work branches `feature/<topic>`, `fix/<topic>`, or `docs/<topic>` and open a pull request against the active integration branch.

## Local checks

Run `make check` for the repository's static gate. Build the target you changed with Make. Run a test script only after confirming it exists and understanding whether it boots the guest kernel; `make test` currently invokes QEMU integration checks. Never describe a test as passing if it was skipped or if no test ran.

For C/C++ changes, preserve freestanding kernel assumptions, explicit integer widths, and the project's warning policy. Avoid changing the public syscall or boot ABI without updating the versioned ABI documentation and snapshots.

## Commits and pull requests

Use Conventional Commit subjects:

- `fix(net): cap receive data to available TCP buffer space`
- `docs: describe Make and xmake entry points`
- `build: add an xmake wrapper for supported targets`

Keep unrelated documentation, code, and workflow changes in separate commits. Pull requests should state the problem, summarize the changes, list commands actually run, and call out commands intentionally not run. Link an issue when the change addresses one.

Do not commit private keys, generated disk images, QEMU logs, local build output, or credentials. Preserve third-party license and provenance notices.
