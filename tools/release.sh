#!/usr/bin/env bash
# tools/release.sh X.Y.Z: tag and push a release to the private true copy, then its audited export
# to the public AntTools with the same tag. Only if the committed tree passes AntTools' own audit
# and the tests that need no GPU pass; nothing uncommitted; VERSION says X.Y.Z; CHANGELOG.md has
# its section. (Twice a release went out past a failed self-check.)
#   PUBLIC=0 tools/release.sh X.Y.Z    the private copy only
# The public push stops once and shows its diff (publish/push.py): read it, then run this again with
# the ANT_PUSH_READ=CODE it prints.
set -euo pipefail
cd "$(dirname "$0")/.."
v=${1:?usage: tools/release.sh X.Y.Z}
pub_url=git@github.com:AntAir267/AntTools.git
pub=work/public/AntTools
[ -z "$(git status --porcelain)" ] || { echo "uncommitted changes: commit first" >&2; exit 1; }
[ "$(cat VERSION)" = "$v" ] || { echo "VERSION says $(cat VERSION), not $v" >&2; exit 1; }
grep -q "^## v$v " CHANGELOG.md || { echo "CHANGELOG.md has no v$v section" >&2; exit 1; }
python3 -I publish/export.py --profile plain --dry || { echo "the self-check failed: no release" >&2; exit 1; }
python3 -I -m unittest discover tests -q || { echo "the publish tests failed: no release" >&2; exit 1; }
git rev-parse -q --verify "refs/tags/v$v" >/dev/null || git tag -a "v$v" -m "v$v"
git push -q origin HEAD "v$v"      # (main, or a release branch of its own)
git ls-remote origin "refs/tags/v$v^{}" | grep -q "$(git rev-parse HEAD)" || { echo "private push not confirmed" >&2; exit 1; }
echo "private: v$v at $(git rev-parse --short HEAD)"
[ "${PUBLIC:-1}" = 1 ] || exit 0

# the public copy: the export of this tag, one commit per release
[ -d "$pub/.git" ] || git clone -q "$pub_url" "$pub"
git -C "$pub" pull -q --ff-only 2>/dev/null || true
python3 -I publish/export.py --profile plain --rev "v$v" --out "$pub"
git -C "$pub" add -A
if git -C "$pub" diff --cached --quiet; then echo "public: nothing changed since the last release"; else
    git -C "$pub" commit -qm "AntTools v$v" -m "$(awk -v h="## v$v " 'index($0,h)==1{on=1;next} on&&/^## v/{exit} on' CHANGELOG.md)"
fi
git -C "$pub" rev-parse -q --verify "refs/tags/v$v" >/dev/null || git -C "$pub" tag -a "v$v" -m "v$v"
git -C "$pub" push -q origin HEAD:main "v$v"
git -C "$pub" ls-remote origin "refs/tags/v$v^{}" | grep -q "$(git -C "$pub" rev-parse HEAD)" \
    || { echo "public push not confirmed" >&2; exit 1; }
echo "public: v$v at $(git -C "$pub" rev-parse --short HEAD)"
