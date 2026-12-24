# Contributing
1. Open an issue before large changes. Security problems go [here](SECURITY.md) instead.
2. Build with `tests/engine/build_native.sh`, then run `build/linux/unit` and `tests/engine/test_daemon.py`. GitHub runs the rest on your pull request: Windows, Android, real swarms, memory checks.
3. The version number lives in many files. Change it only with `python3 tools/bump_version.py 2.1.4`. Download links name the newest published release instead: after publishing, run `python3 tools/bump_version.py --published windows 2.1.4` and the same with `android`.
4. No keystores, passwords, personal paths or account IDs in commits.
5. Documentation claims must be measured or sourced.

By contributing you agree your work is offered under every licence listed in LICENSE (the recipient picks one).
