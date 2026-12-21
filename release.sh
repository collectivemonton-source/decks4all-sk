#!/usr/bin/env bash
# Run check before editing release notes, tag after pushing them, verify after upload.
set -euo pipefail
die() { echo "Release stopped: $*" >&2; exit 1; }
trap 'die "line $LINENO failed: $BASH_COMMAND"' ERR
cd "$(dirname "$0")"
repo=kimschultzdev/decks4all
url=https://github.com/$repo.git
mode=${1:-check}
v=${2:-}
[[ $mode == check || $mode == tag || $mode == verify || $mode == guard ]] ||
    die "Usage: ./release.sh check | {tag|guard|verify} VERSION"
if [[ $mode != check ]]; then
    [[ $v =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || die "Expected a version such as 1.5.7"
fi

clean() {
    git status
    local changes
    changes=$(git status --porcelain --untracked-files=all)
    [[ -z $changes ]] || die "Commit or stash changes and untracked files first"
    [[ $(git branch --show-current) == main ]] || die "Switch to main"
    [[ $(git remote get-url origin) == "$url" && $(git remote get-url --push origin) == "$url" ]] ||
        die "Expected origin $url"
    git fetch --no-tags origin refs/heads/main:refs/remotes/origin/main
    [[ $(git rev-parse HEAD) == "$sha" && $(git rev-parse origin/main) == "$sha" ]] ||
        die "Local or remote main changed. Sync and rerun the checks"
}

guard() {
    clean
    [[ $(git rev-parse "refs/tags/$v") == "$sha" ]] || die "Local tag differs from main"
    local refs
    refs=$(git ls-remote origin refs/heads/main "refs/tags/$v")
    for ref in heads/main "tags/$v"; do
        grep -Fxq "$sha"$'\t'"refs/$ref" <<<"$refs" || die "Remote $ref missing or changed"
    done
    echo "Tag $v and main match $sha"
}

sha=$(git rev-parse HEAD)
if [[ $mode == guard ]]; then guard; exit; fi
tmp=$(mktemp -d /tmp/decks4all.XXXXXXXX)
echo "Working directory: $tmp"
if [[ $mode == verify ]]; then
    guard
    git clone --depth 1 --branch "$v" "$url" "$tmp/tag"
    [[ $(git -C "$tmp/tag" rev-parse HEAD) == "$sha" ]] || die "Tag moved"
    name=decks4all-$v
    gh release download "$v" -R "$repo" -p "$name-source.tar.gz" -p "$name-source.zip" -D "$tmp"
    for ext in tar.gz zip; do
        mkdir "$tmp/$ext"
        archive=$tmp/$name-source.$ext
        if [[ $ext == zip ]]; then unzip -q "$archive" -d "$tmp/$ext"
        else tar xzf "$archive" -C "$tmp/$ext"; fi
        src=$tmp/$ext/$name
        diff -r -x .git "$tmp/tag" "$src" || die "$ext differs from the tag"
        make -C "$src" host
        mv "$src/build" "$tmp/build-$ext"
        diff -r -x .git "$tmp/tag" "$src" || die "$ext changed during build"
    done
    guard
    echo "Both published archives build and match the tag"
    exit
fi

clean
git clone --branch main "$url" "$tmp/main"
[[ $(git -C "$tmp/main" rev-parse HEAD) == "$sha" ]] || die "Main moved during clone"
make -C "$tmp/main" host
make -C "$tmp/main" test
clean
if [[ $mode == tag ]]; then
    grep -Fxq "VERSION = $v" Makefile && grep -Fxq "#define OD2_VERSION \"$v\"" src/od2.h &&
        grep -Fxq "## $v" docs/CHANGELOG.md || die "Version or changelog missing for $v"
    existing=$(git ls-remote origin "refs/tags/$v")
    [[ -z $existing ]] || die "Tag already published. Never move a release tag"
    git tag "$v" "$sha"
    git push origin "refs/tags/$v"
    guard
    git -C "$tmp/main" fetch origin tag "$v"
    [[ $(git -C "$tmp/main" rev-parse "refs/tags/$v") == "$sha" ]] || die "Fetched tag moved"
fi
echo "Tested checkout: $tmp/main"
