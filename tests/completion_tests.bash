#!/usr/bin/env bash
set -euo pipefail

source "$1"
test_root=$(mktemp -d)
trap 'rm -rf "$test_root"' EXIT
export XDG_CONFIG_HOME="$test_root/config home"
mkdir -p "$XDG_CONFIG_HOME/radicc" "$test_root/Folder Space"
printf 'name: First\nstation: JORF\nid: first-id\n' > "$XDG_CONFIG_HOME/radicc/first.conf"
printf 'name: Second\nstation: JORF\nid: "second id"\n' > "$XDG_CONFIG_HOME/radicc/second.conf"
printf 'id: ignored-toml\n' > "$XDG_CONFIG_HOME/radicc/ignored.toml"

complete_for() {
  COMP_WORDS=("$@")
  COMP_CWORD=$(( ${#COMP_WORDS[@]} - 1 ))
  _radicc_completion
}

has_reply() {
  local candidate
  for candidate in "${COMPREPLY[@]}"; do
    [[ $candidate == "$1" ]] && return 0
  done
  return 1
}

complete_for radicc sch
has_reply schedule
! has_reply fetch

complete_for radicc rec --
has_reply --id
has_reply --output
! has_reply --station-id

complete_for radicc list --
has_reply --json
! has_reply --id

complete_for radicc schedule --
has_reply --station-id
! has_reply --id

complete_for radicc rec -i first
has_reply first-id
! has_reply ignored-toml

complete_for radicc fetch --id second
has_reply 'second id'

complete_for radicc rec -2
has_reply -2
! has_reply -2d
! has_reply -2w

complete_for radicc schedule -7
has_reply -7
! has_reply -7d

complete_for radicc rec -o "$test_root/Folder S"
has_reply "$test_root/Folder Space"

printf 'Bash completion passed\n'
