#!/bin/bash
# SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
# SPDX-FileCopyrightText: 2026 Manoj Bhat
# Hand a signed dist/ to GitHub: pushes it as the branch "outbox" on top of main; the release-draft job checks it and prepares a draft. Run tools/sign-release.sh first.
set -euo pipefail
cd "$(dirname "$0")/.."; git fetch -q origin main:refs/remotes/origin/main; [ "$(git rev-parse HEAD)" = "$(git rev-parse refs/remotes/origin/main)" ] || { echo "main first"; exit 1; }
T=$(mktemp -d); R=$PWD; trap 'cd "$R"; git worktree remove -f "$T/w"; rm -rf "$T"' EXIT; git worktree add -q --detach "$T/w" HEAD; mkdir "$T/w/outbox"; cp dist/* "$T/w/outbox/"
cd "$T/w"; git add -f outbox; git -c user.name="Manoj Bhat" -c user.email=nanumanojbhat@users.noreply.github.com commit -qm "Release files"; git push -qf origin HEAD:refs/heads/outbox; echo "pushed"
