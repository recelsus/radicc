# Bash completion for the radicc CLI. Programme IDs are read as text from .conf
# files; the files are never sourced or executed.

_radicc_complete_ids() {
  local current_word=$1 config_root config_file line value quote
  if [[ -n ${XDG_CONFIG_HOME:-} ]]; then
    config_root=$XDG_CONFIG_HOME/radicc
  elif [[ -n ${HOME:-} ]]; then
    config_root=$HOME/.config/radicc
  else
    return
  fi

  for config_file in "$config_root"/*.conf; do
    [[ -f $config_file ]] || continue
    while IFS= read -r line || [[ -n $line ]]; do
      [[ $line =~ ^[[:space:]]*id[[:space:]]*:[[:space:]]*(.*)$ ]] || continue
      value=${BASH_REMATCH[1]}
      value=${value#"${value%%[![:space:]]*}"}
      value=${value%"${value##*[![:space:]]}"}
      if (( ${#value} >= 2 )); then
        quote=${value:0:1}
        if [[ ( $quote == '"' || $quote == "'" ) && ${value: -1} == "$quote" ]]; then
          value=${value:1:${#value}-2}
        fi
      fi
      [[ -n $value && $value == "$current_word"* ]] && COMPREPLY+=("$value")
    done < "$config_file"
  done
  return 0
}

_radicc_completion() {
  local current_word previous_word command option_words offset candidate
  COMPREPLY=()
  current_word=${COMP_WORDS[COMP_CWORD]}
  previous_word=${COMP_WORDS[COMP_CWORD-1]}

  if (( COMP_CWORD == 1 )); then
    COMPREPLY=( $(compgen -W 'rec fetch list schedule -h --help -v --version' -- "$current_word") )
    return
  fi

  command=${COMP_WORDS[1]}
  case $previous_word in
    -i|--id)
      if [[ $command == rec || $command == fetch ]]; then
        _radicc_complete_ids "$current_word"
      fi
      return
      ;;
    -o|--output)
      if [[ $command == rec || $command == fetch ]]; then
        while IFS= read -r candidate; do
          COMPREPLY+=("$candidate")
        done < <(compgen -d -- "$current_word")
        compopt -o filenames 2>/dev/null || true
      fi
      return
      ;;
    -t|--target|-u|--url|-f|--filename|--date-offset|--station-id|--date)
      return
      ;;
  esac

  [[ $current_word == -* || -z $current_word ]] || return
  case $command in
    rec|fetch)
      option_words='-t --target -i --id -u --url -o --output -f --filename --date-offset --json -h --help'
      ;;
    list)
      option_words='--json -h --help'
      ;;
    schedule)
      option_words='--station-id --date --json -h --help'
      ;;
    *)
      return
      ;;
  esac

  if [[ $current_word == -[0-9]* ]]; then
    if [[ $command == rec || $command == fetch ]]; then
      for ((offset = 1; offset <= 30; ++offset)); do
        option_words+=" -$offset"
      done
    elif [[ $command == schedule ]]; then
      for ((offset = 1; offset <= 30; ++offset)); do
        option_words+=" -$offset"
      done
    fi
  fi
  COMPREPLY=( $(compgen -W "$option_words" -- "$current_word") )
}

complete -F _radicc_completion radicc
