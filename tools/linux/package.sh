#!/bin/sh
# Builds the Linux release package from the last commit, into dist/ (needs Docker):
#   tools/linux/package.sh [SOURCE-URL]
# SOURCE-URL is where this release's source is published; default: the commit in the Kingpin repository.
set -eu
cd "$(dirname "$0")/../.."
commit=$(git rev-parse HEAD)
git diff --quiet HEAD || echo "package: uncommitted changes are not in the package" >&2
git archive HEAD | docker build --file tools/linux/Dockerfile --output dist \
	--build-arg COMMIT="$commit" \
	--build-arg SOURCE_URL="${1:-https://github.com/kp-community/Kingpin/tree/$commit}" \
	--build-arg SOURCE_DATE_EPOCH="$(git log -1 --format=%ct)" -
