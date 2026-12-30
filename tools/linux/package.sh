#!/bin/sh
# Builds the Linux release package from the last commit, into dist/ (needs Docker):
#   tools/linux/package.sh [SOURCE-URL]
# SOURCE-URL is where this release's source is published; default: the commit in the Kingpin repository.
# libkpnp is fetched at the release tag CI builds the engine with (KPNP_REF in .github/workflows/build.yml).
set -eu
cd "$(dirname "$0")/../.."
commit=$(git rev-parse HEAD)
kpnp_ref=$(sed -n 's/^ *KPNP_REF: *//p' .github/workflows/build.yml)
[ -n "$kpnp_ref" ] || { echo "package: no KPNP_REF in .github/workflows/build.yml" >&2; exit 1; }
git diff --quiet HEAD || echo "package: uncommitted changes are not in the package" >&2
git archive HEAD | docker build --file tools/linux/Dockerfile --output dist \
	--build-context kpnp="https://github.com/kp-community/kp-network-protocol.git#$kpnp_ref" \
	--build-arg COMMIT="$commit" --build-arg KPNP_REF="$kpnp_ref" \
	--build-arg SOURCE_URL="${1:-https://github.com/kp-community/Kingpin/tree/$commit}" \
	--build-arg SOURCE_DATE_EPOCH="$(git log -1 --format=%ct)" -
