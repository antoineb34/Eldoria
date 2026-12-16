#!/usr/bin/env bash
set -euo pipefail
repo=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../../.." && pwd -P)
cd -- "$repo"
if [[ $# -lt 1 || $# -gt 2 || ( $1 != host && $1 != offline ) ]]; then
    printf 'Usage: ELDORIA_REVIEW_FIXTURES=PATH %s {host|offline} [build-directory]\n' "${0##*/}" >&2
    exit 2
fi
exec "$repo/tools/dev-heavy.sh" qualify "${2:-build}" "$1"
